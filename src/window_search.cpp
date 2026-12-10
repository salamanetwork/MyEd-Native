#include "window.hpp"

#include <algorithm>
#include <QDirIterator>
#include <QElapsedTimer>
#include <functional>
#include <memory>
#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QPushButton>
#include <QTreeWidget>
#include <QLabel>
#include <QRegularExpression>
#include <QTextCursor>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QSaveFile>
#include <QStatusBar>
#include <QTextDocument>
#include <QTimer>
#include <QVBoxLayout>

void Window::quickOpen() {
        auto root = activeRoot;
        if (root.isEmpty() && current() && !current()->path.isEmpty()) root = QFileInfo(current()->path).absolutePath();
        if (root.isEmpty() || QDir(root).isRoot()) {
            statusBar()->showMessage(tr("Choose a workspace folder for Quick Open."), 5000);
            return;
        }
        QDialog dialog(this);
        dialog.setWindowTitle(tr("Quick Open"));
        dialog.resize(720, 440);
        auto *layout = new QVBoxLayout(&dialog);
        auto *query = new QLineEdit(&dialog);
        auto *results = new QListWidget(&dialog);
        query->setPlaceholderText(tr("Filter workspace files by name or path"));
        layout->addWidget(query);
        layout->addWidget(results);
        const QDir directory(root);
        QDirIterator entries(root, QDir::Files | QDir::Readable | QDir::NoSymLinks, QDirIterator::Subdirectories);
        QStringList files;
        QTimer populate(&dialog);
        populate.setInterval(0);
        const auto addResult = [results, &directory](const QString &relative) {
            auto *item = new QListWidgetItem(relative, results);
            item->setData(Qt::UserRole, directory.filePath(relative));
        };
        connect(&populate, &QTimer::timeout, &dialog, [&] {
            for (int i = 0; i < 180 && entries.hasNext() && files.size() < 15000; ++i) {
                const auto relative = directory.relativeFilePath(entries.next());
                files.append(relative);
                if (results->count() < 400 && relative.contains(query->text().trimmed(), Qt::CaseInsensitive))
                    addResult(relative);
            }
            if (results->currentRow() < 0 && results->count()) results->setCurrentRow(0);
            if (!entries.hasNext() || files.size() >= 15000) populate.stop();
        });
        connect(query, &QLineEdit::textChanged, &dialog, [&] {
            results->clear();
            for (const auto &relative : files) {
                if (results->count() >= 400) break;
                if (relative.contains(query->text().trimmed(), Qt::CaseInsensitive)) addResult(relative);
            }
            if (results->count()) results->setCurrentRow(0);
        });
        connect(query, &QLineEdit::returnPressed, &dialog, [&] { if (results->currentItem()) dialog.accept(); });
        connect(results, &QListWidget::itemActivated, &dialog, [&] { dialog.accept(); });
        populate.start();
        query->setFocus();
        if (dialog.exec() == QDialog::Accepted && results->currentItem())
            openFile(results->currentItem()->data(Qt::UserRole).toString());
    }

void Window::showFind() {
        if (!searchDock) {
            searchDock = new QDialog(this, Qt::Tool);
            searchDock->setWindowTitle(tr("Find in document"));
            auto *layout = new QFormLayout(searchDock);
            queryEdit = new QLineEdit(searchDock);
            caseCheck = new QCheckBox(tr("Match case"), searchDock);
            wordCheck = new QCheckBox(tr("Whole words"), searchDock);
            regexCheck = new QCheckBox(tr("Regular expression"), searchDock);
            searchFeedback = new QLabel(searchDock);
            layout->addRow(tr("Find"), queryEdit);
            layout->addRow(caseCheck);
            layout->addRow(wordCheck);
            layout->addRow(regexCheck);
            auto *buttons = new QDialogButtonBox(searchDock);
            auto *prev = buttons->addButton(tr("Previous"), QDialogButtonBox::ActionRole);
            auto *next = buttons->addButton(tr("Next"), QDialogButtonBox::ActionRole);
            buttons->addButton(QDialogButtonBox::Close);
            layout->addRow(buttons);
            layout->addRow(searchFeedback);
            connect(buttons, &QDialogButtonBox::rejected, searchDock, &QDialog::hide);
            connect(queryEdit, &QLineEdit::returnPressed, this, [this] { findNext(); });
            connect(next, &QPushButton::clicked, this, [this] { findNext(); });
            connect(prev, &QPushButton::clicked, this, [this] { findNext(true); });
        }
        if (const auto *doc = current(); doc && doc->source->textCursor().hasSelection()) {
            const auto selected = doc->source->textCursor().selectedText();
            if (!selected.contains(QChar::ParagraphSeparator)) queryEdit->setText(selected);
        }
        searchDock->show();
        searchDock->raise();
        searchDock->activateWindow();
        queryEdit->setFocus();
        queryEdit->selectAll();
    }

void Window::findNext(bool backwards) {
        auto *doc = current();
        if (!doc || !queryEdit || queryEdit->text().isEmpty()) return;
        const auto term = queryEdit->text();
        const auto original = doc->source->textCursor();
        QTextDocument::FindFlags flags;
        if (backwards) flags |= QTextDocument::FindBackward;
        if (caseCheck->isChecked()) flags |= QTextDocument::FindCaseSensitively;
        if (wordCheck->isChecked()) flags |= QTextDocument::FindWholeWords;
        if (doc->source->isHidden()) setMode(true, false);
        QRegularExpression regex(term, caseCheck->isChecked() ? QRegularExpression::NoPatternOption
                                                             : QRegularExpression::CaseInsensitiveOption);
        if (regexCheck->isChecked() && !regex.isValid()) {
            searchFeedback->setText(regex.errorString());
            return;
        }
        auto *document = doc->source->document();
        auto find = [&](const QTextCursor &cursor) {
            return regexCheck->isChecked() ? document->find(regex, cursor, flags) : document->find(term, cursor, flags);
        };
        auto hit = find(original);
        bool wrapped = false;
        if (hit.isNull()) {
            QTextCursor edge(document);
            edge.movePosition(backwards ? QTextCursor::End : QTextCursor::Start);
            hit = find(edge);
            wrapped = true;
        }
        if (hit.isNull()) { searchFeedback->setText(tr("No matches")); return; }
        doc->source->setTextCursor(hit);
        doc->source->ensureCursorVisible();
        searchFeedback->setText(wrapped ? tr("Wrapped to line %1").arg(hit.blockNumber() + 1)
                                         : tr("Line %1").arg(hit.blockNumber() + 1));
    }

void Window::showProjectSearch() {
    if (activeRoot.isEmpty() || QDir(activeRoot).isRoot()) {
        statusBar()->showMessage(tr("Open a workspace or project folder first."), 5000);
        return;
    }
    const QDir root(activeRoot);
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Find / Replace in Workspace"));
    dialog.resize(900, 550);
    auto *layout = new QVBoxLayout(&dialog);
    auto *form = new QFormLayout;
    auto *find = new QLineEdit(&dialog);
    auto *replace = new QLineEdit(&dialog);
    find->setMaxLength(4096);
    replace->setMaxLength(4096);
    auto *matchCase = new QCheckBox(tr("Match case"), &dialog);
    form->addRow(tr("Find text"), find);
    form->addRow(tr("Replace with"), replace);
    form->addRow(matchCase);
    layout->addLayout(form);
    auto *rows = new QTreeWidget(&dialog);
    rows->setHeaderLabels({tr("File and line"), tr("Current text"), tr("After replacement")});
    rows->setUniformRowHeights(true);
    layout->addWidget(rows);
    auto *message = new QLabel(&dialog);
    layout->addWidget(message);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    auto *preview = buttons->addButton(tr("Preview"), QDialogButtonBox::ActionRole);
    auto *apply = buttons->addButton(tr("Replace Checked Files"), QDialogButtonBox::ActionRole);
    apply->setEnabled(false);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    struct Change { QString path; QByteArray original, updated; QTreeWidgetItem *item; };
    QList<Change> changes;
    QTimer scan;
    std::unique_ptr<QDirIterator> files;
    QString needle, replacement;
    Qt::CaseSensitivity sensitivity = Qt::CaseInsensitive;
    qsizetype bytesInPreview = 0;
    int examined = 0;

    const auto reset = [&] {
        scan.stop();
        files.reset();
        changes.clear();
        rows->clear();
        message->clear();
        apply->setEnabled(false);
    };
    connect(find, &QLineEdit::textChanged, &dialog, reset);
    connect(replace, &QLineEdit::textChanged, &dialog, reset);
    connect(matchCase, &QCheckBox::toggled, &dialog, reset);
    connect(preview, &QPushButton::clicked, &dialog, [&] {
        reset();
        needle = find->text();
        replacement = replace->text();
        if (needle.isEmpty()) return;
        sensitivity = matchCase->isChecked() ? Qt::CaseSensitive : Qt::CaseInsensitive;
        files = std::make_unique<QDirIterator>(root.absolutePath(),
            QDir::Files | QDir::Readable | QDir::NoSymLinks, QDirIterator::Subdirectories);
        examined = 0;
        bytesInPreview = 0;
        message->setText(tr("Scanning workspace…"));
        scan.start(0);
    });
    connect(&scan, &QTimer::timeout, &dialog, [&] {
        QElapsedTimer time;
        time.start();
        while (files->hasNext() && time.elapsed() < 12 && examined < 15000 &&
               changes.size() < 300 && bytesInPreview < 24 * 1024 * 1024) {
            const QString path = files->next();
            ++examined;
            QFile file(path);
            if (file.size() > 1024 * 1024 || !file.open(QIODevice::ReadOnly)) continue;
            const auto original = file.readAll();
            QStringDecoder decode(QStringDecoder::Utf8);
            const QString decoded = decode(original);
            if (decode.hasError() || decoded.contains(QChar::Null) || !decoded.contains(needle, sensitivity)) continue;
            if (replacement.size() > needle.size() &&
                decoded.size() + qint64(decoded.count(needle, sensitivity)) * (replacement.size() - needle.size())
                    > 4 * 1024 * 1024) continue;
            auto updated = decoded;
            updated.replace(needle, replacement, sensitivity);
            auto encoded = updated.toUtf8();
            if (original.startsWith("\xef\xbb\xbf")) encoded.prepend("\xef\xbb\xbf");
            auto *item = new QTreeWidgetItem(rows, {root.relativeFilePath(path)});
            item->setCheckState(0, Qt::Unchecked);
            for (qsizetype start = 0, line = 1, shown = 0; start < decoded.size() && shown < 20; ++line) {
                const auto newline = decoded.indexOf('\n', start);
                const auto end = newline < 0 ? decoded.size() : newline;
                const auto originalLine = decoded.mid(start, end - start);
                if (originalLine.contains(needle, sensitivity)) {
                    auto changedLine = originalLine;
                    changedLine.replace(needle, replacement, sensitivity);
                    auto *entry = new QTreeWidgetItem(item, {QString::number(line), originalLine.left(300), changedLine.left(300)});
                    entry->setData(0, Qt::UserRole, path);
                    entry->setData(1, Qt::UserRole, line - 1);
                    ++shown;
                }
                start = end + 1;
            }
            bytesInPreview += original.size() + encoded.size();
            changes.append(Change{path, original, encoded, item});
        }
        const bool more = files->hasNext();
        if (more && examined < 15000 && changes.size() < 300 && bytesInPreview < 24 * 1024 * 1024) return;
        scan.stop();
        files.reset();
        apply->setEnabled(!changes.isEmpty());
        message->setText(tr("%1 matching files. Expand a file to preview up to 20 lines.").arg(changes.size()) +
            (more ? tr(" Search limit reached.") : QString()));
    });
    connect(rows, &QTreeWidget::itemActivated, &dialog, [&](QTreeWidgetItem *row) {
        const auto path = row->data(0, Qt::UserRole).toString();
        if (path.isEmpty()) return;
        const int line = row->data(1, Qt::UserRole).toInt();
        openFile(path);
        if (current() && current()->path == QFileInfo(path).canonicalFilePath()) navigatePosition(line, 0);
    });
    connect(apply, &QPushButton::clicked, &dialog, [&] {
        const auto selected = std::count_if(changes.cbegin(), changes.cend(), [](const Change &change) {
            return change.item->checkState(0) == Qt::Checked;
        });
        if (!selected) return;
        if (QMessageBox::question(&dialog, tr("Apply replacements"),
            tr("Replace matching text in %1 checked files? Open files and files changed since preview will be skipped.").arg(selected))
            != QMessageBox::Yes) return;
        int replaced = 0, skipped = 0;
        for (const auto &change : changes) {
            if (change.item->checkState(0) != Qt::Checked) continue;
            const auto canonical = QFileInfo(change.path).canonicalFilePath();
            bool open = false;
            for (int i = 0; i < tabs.count(); ++i)
                open |= static_cast<Document *>(tabs.widget(i))->path == canonical;
            QFile original(change.path);
            if (open || canonical.isEmpty() || QFileInfo(change.path).isSymLink() ||
                !original.open(QIODevice::ReadOnly) || original.size() != change.original.size() ||
                original.readAll() != change.original) { ++skipped; continue; }
            original.close();
            QSaveFile target(change.path);
            if (!target.open(QIODevice::WriteOnly) || target.write(change.updated) != change.updated.size() ||
                !target.commit()) { ++skipped; continue; }
            ++replaced;
        }
        reset();
        message->setText(tr("%1 updated, %2 skipped. Preview again before making more replacements.").arg(replaced).arg(skipped));
    });
    dialog.exec();
}
