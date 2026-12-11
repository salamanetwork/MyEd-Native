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
#include <QShortcut>
#include <QFileDialog>
#include <QInputDialog>
#include <QUrlQuery>
#include <QClipboard>
#include <QTextBlockFormat>
#include <QVBoxLayout>

void Window::quickOpen(bool palette) {
        auto root = activeRoot;
        if (root.isEmpty() && current() && !current()->path.isEmpty()) root = QFileInfo(current()->path).absolutePath();
        if (!palette && (root.isEmpty() || QDir(root).isRoot())) {
            statusBar()->showMessage(tr("Choose a workspace folder for Quick Open."), 5000);
            return;
        }
        QDialog dialog(this);
        dialog.setWindowTitle(palette ? tr("Command Palette") : tr("Quick Open"));
        dialog.resize(720, 440);
        auto *layout = new QVBoxLayout(&dialog);
        auto *query = new QLineEdit(&dialog);
        auto *results = new QListWidget(&dialog);
        query->setPlaceholderText(palette ? tr("Type a file name, or > for commands") : tr("Filter workspace files by name or path"));
        layout->addWidget(query);
        layout->addWidget(results);
        const QDir directory(root);
        std::unique_ptr<QDirIterator> entries;
        if (!root.isEmpty() && !directory.isRoot())
            entries = std::make_unique<QDirIterator>(root, QDir::Files | QDir::Readable | QDir::NoSymLinks,
                                                     QDirIterator::Subdirectories);
        QStringList files;
        if (current() && !current()->path.isEmpty())
            files.append(directory.relativeFilePath(current()->path));
        const QList<QPair<QString, std::function<void()>>> commands{
            {tr("Split Editor Side by Side"), [this] { if (current()) current()->splitCode(Qt::Horizontal); }},
            {tr("Split Editor Above and Below"), [this] { if (current()) current()->splitCode(Qt::Vertical); }},
            {tr("Open Another File in Split"), [this] { splitWithFile(); }},
            {tr("Close Editor Split"), [this] { if (current()) current()->closeCodeSplit(); }},
            {tr("Compare with Last Saved"), [this] { compareDocument("saved"); }},
            {tr("Compare with Git HEAD"), [this] { compareDocument("head"); }},
            {tr("Compare with Another File"), [this] { compareDocument("file"); }},
            {tr("Find in Workspace"), [this] { showProjectSearch(); }},
            {tr("Find in Document"), [this] { showFind(); }},
            {tr("New File"), [this] { newWorkspaceFile(); }},
            {tr("Web Search"), [this] { webSearch(); }},
            {tr("Preferences"), [this] { preferences(); }},
        };
        const auto commandMode = [&] { return palette && query->text().trimmed().startsWith('>'); };
        const auto addResult = [results, &directory](const QString &relative) {
            auto *item = new QListWidgetItem(relative, results);
            item->setData(Qt::UserRole, directory.filePath(relative));
        };
        const auto refresh = [&] {
            results->clear();
            const auto filter = query->text().trimmed();
            if (commandMode()) {
                for (qsizetype i = 0; i < commands.size(); ++i) {
                    if (!commands.at(i).first.contains(filter.mid(1).trimmed(), Qt::CaseInsensitive)) continue;
                    auto *item = new QListWidgetItem(commands.at(i).first, results);
                    item->setData(Qt::UserRole + 1, int(i));
                }
            } else for (const auto &relative : files) {
                if (results->count() >= 400) break;
                if (relative.contains(filter, Qt::CaseInsensitive)) addResult(relative);
            }
            if (results->count()) results->setCurrentRow(0);
        };
        QTimer populate;
        connect(&populate, &QTimer::timeout, &dialog, [&] {
            QElapsedTimer time;
            time.start();
            while (entries->hasNext() && files.size() < 15000 && time.elapsed() < 8) {
                const auto relative = directory.relativeFilePath(entries->next());
                if (!files.isEmpty() && relative == files.first()) continue;
                files.append(relative);
                if (!commandMode() && results->count() < 400 &&
                    relative.contains(query->text().trimmed(), Qt::CaseInsensitive)) addResult(relative);
            }
            if (results->currentRow() < 0 && results->count()) results->setCurrentRow(0);
            if (!entries->hasNext() || files.size() >= 15000) populate.stop();
        });
        connect(query, &QLineEdit::textChanged, &dialog, refresh);
        auto *down = new QShortcut(QKeySequence(Qt::Key_Down), query);
        down->setContext(Qt::WidgetShortcut);
        connect(down, &QShortcut::activated, &dialog, [results] {
            if (results->currentRow() + 1 < results->count()) results->setCurrentRow(results->currentRow() + 1);
        });
        auto *up = new QShortcut(QKeySequence(Qt::Key_Up), query);
        up->setContext(Qt::WidgetShortcut);
        connect(up, &QShortcut::activated, &dialog, [results] {
            if (results->currentRow() > 0) results->setCurrentRow(results->currentRow() - 1);
        });
        connect(query, &QLineEdit::returnPressed, &dialog, [&] { if (results->currentItem()) dialog.accept(); });
        connect(results, &QListWidget::itemActivated, &dialog, [&] { dialog.accept(); });
        refresh();
        if (entries) populate.start(0);
        query->setFocus();
        const auto accepted = dialog.exec() == QDialog::Accepted;
        populate.stop();
        if (!accepted || !results->currentItem()) return;
        const auto command = results->currentItem()->data(Qt::UserRole + 1);
        if (command.isValid()) commands.at(command.toInt()).second();
        else openFile(results->currentItem()->data(Qt::UserRole).toString());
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

void Window::newWorkspaceFile() {
    const auto path = QFileDialog::getSaveFileName(this, tr("New Workspace File"), activeRoot);
    if (path.isEmpty()) return;
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
        problem(tr("Could not create the file: %1").arg(file.errorString()));
        return;
    }
    file.close();
    openFile(path);
}

void Window::webSearch() {
    auto query = current() ? current()->focusedEditor()->textCursor().selectedText() : QString();
    query.replace(QChar::ParagraphSeparator, ' ');
    bool accepted = false;
    query = QInputDialog::getText(this, tr("Web Search"), tr("Query to send to DuckDuckGo"),
                                QLineEdit::Normal, query, &accepted).trimmed();
    if (!accepted || query.isEmpty()) return;
    QUrl url("https://duckduckgo.com/");
    QUrlQuery parameters;
    parameters.addQueryItem("q", query);
    url.setQuery(parameters);
    QDesktopServices::openUrl(url);
}

void Window::compareDocument(const QString &base) {
    auto *doc = current() ? current()->focusedDocument() : nullptr;
    if (!doc || (doc->path.isEmpty() && base != "file")) {
        problem(tr("Save the current document first."));
        return;
    }

    QByteArray bytes;
    QString title;
    if (base == "head") {
        const auto git = QStandardPaths::findExecutable("git");
        if (git.isEmpty()) { problem(tr("Git executable was not found.")); return; }
        const QFileInfo file(doc->path);
        QProcess process;
        process.setWorkingDirectory(file.absolutePath());
        process.start(git, {"show", "HEAD:./" + file.fileName()});
        if (!process.waitForFinished(2000) || process.exitCode() != 0 ||
            process.exitStatus() != QProcess::NormalExit) {
            problem(tr("Could not read this file from Git HEAD. Check that it is tracked and committed."));
            return;
        }
        bytes = process.readAllStandardOutput();
        title = tr("Git HEAD");
    } else {
        const auto path = base == "saved" ? doc->path
            : QFileDialog::getOpenFileName(this, tr("Choose a file to compare"), activeRoot);
        if (path.isEmpty()) return;
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly) || file.size() > 4 * 1024 * 1024) {
            problem(tr("Could not open the comparison file or it exceeds 4 MiB."));
            return;
        }
        bytes = file.readAll();
        title = base == "saved" ? tr("Last saved") : QFileInfo(path).fileName();
    }
    QStringDecoder decode(QStringDecoder::Utf8, QStringConverter::Flag::Stateless);
    QString previous = decode(bytes);
    if (bytes.size() > 4 * 1024 * 1024 || decode.hasError() || previous.contains(QChar::Null)) {
        problem(tr("Comparison needs a UTF-8 text file up to 4 MiB."));
        return;
    }
    previous.replace("\r\n", "\n");
    const auto currentText = doc->source->toPlainText();
    if (previous == currentText) { statusBar()->showMessage(tr("No differences."), 4000); return; }
    const auto before = previous.split('\n'), after = currentText.split('\n');
    const int n = int(before.size()), m = int(after.size());
    if (qint64(n + 1) * (m + 1) > 4'000'000 ||
        currentText.size() > 4 * 1024 * 1024) {
        problem(tr("These documents exceed the comparison size limit."));
        return;
    }

    const int stride = m + 1;
    QList<int> lengths((n + 1) * stride, 0);
    for (int i = n - 1; i >= 0; --i)
        for (int j = m - 1; j >= 0; --j)
            lengths[i * stride + j] = before[i] == after[j] ? 1 + lengths[(i + 1) * stride + j + 1]
                : qMax(lengths[(i + 1) * stride + j], lengths[i * stride + j + 1]);

    QDialog dialog(this);
    dialog.setWindowTitle(tr("Compare %1").arg(QFileInfo(doc->path).fileName()));
    dialog.resize(1024, 650);
    auto *layout = new QVBoxLayout(&dialog);
    auto *split = new QSplitter(&dialog);
    auto makeSide = [&](const QString &label) {
        auto *side = new QWidget(split);
        auto *column = new QVBoxLayout(side);
        column->addWidget(new QLabel(label, side));
        auto *view = new QPlainTextEdit(side);
        view->setReadOnly(true);
        view->setFont(codeFont());
        view->setLineWrapMode(QPlainTextEdit::NoWrap);
        column->addWidget(view);
        split->addWidget(side);
        return view;
    };
    auto *left = makeSide(title), *right = makeSide(tr("Current editor"));
    layout->addWidget(split);
    QTextCursor oldCursor(left->document()), newCursor(right->document());
    QList<int> locations;
    qsizetype row = 0;
    const bool dark = palette().base().color().lightness() < 128;
    const auto line = [&](const QString &a, const QString &b, bool changed) {
        if (row) { oldCursor.insertBlock(); newCursor.insertBlock(); }
        QTextBlockFormat oldFormat, newFormat;
        if (changed) {
            oldFormat.setBackground(QColor(dark ? "#49272c" : "#ffe2e4"));
            newFormat.setBackground(QColor(dark ? "#204432" : "#ddf5e4"));
            if (!row || locations.isEmpty() || locations.last() != row - 1)
                locations.append(int(row));
        }
        oldCursor.setBlockFormat(oldFormat);
        newCursor.setBlockFormat(newFormat);
        oldCursor.insertText(a);
        newCursor.insertText(b);
        ++row;
    };
    for (int i = 0, j = 0; i < n || j < m;) {
        if (i < n && j < m && before[i] == after[j]) { line(before[i++], after[j++], false); continue; }
        QStringList removed, added;
        while (i < n || j < m) {
            if (i < n && j < m && before[i] == after[j]) break;
            if (i == n || (j < m && lengths[i * stride + j + 1] > lengths[(i + 1) * stride + j]))
                added.append(after[j++]);
            else removed.append(before[i++]);
        }
        for (qsizetype k = 0; k < qMax(removed.size(), added.size()); ++k)
            line(removed.value(k), added.value(k), true);
    }
    auto *a = left->verticalScrollBar(), *b = right->verticalScrollBar();
    connect(a, &QScrollBar::valueChanged, b, &QScrollBar::setValue);
    connect(b, &QScrollBar::valueChanged, a, &QScrollBar::setValue);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    auto *back = buttons->addButton(tr("Previous Change"), QDialogButtonBox::ActionRole);
    auto *next = buttons->addButton(tr("Next Change"), QDialogButtonBox::ActionRole);
    auto *copy = buttons->addButton(tr("Copy Diff"), QDialogButtonBox::ActionRole);
    connect(copy, &QPushButton::clicked, &dialog, [=] {
        const auto lines = [](const QString &text, QChar prefix) {
            QString out;
            if (text.isEmpty()) return out;
            auto parts = text.split('\n');
            if (text.endsWith('\n')) parts.removeLast();
            for (const auto &part : parts) out += prefix + part + '\n';
            if (!text.endsWith('\n')) out += "\\ No newline at end of file\n";
            return out;
        };
        const int oldCount = previous.isEmpty() ? 0 : int(before.size()) - int(previous.endsWith('\n'));
        const int newCount = currentText.isEmpty() ? 0 : int(after.size()) - int(currentText.endsWith('\n'));
        const auto patch = QString("--- a/document\n+++ b/document\n@@ -%1,%2 +%3,%4 @@\n")
            .arg(oldCount ? 1 : 0).arg(oldCount).arg(newCount ? 1 : 0).arg(newCount)
            + lines(previous, '-') + lines(currentText, '+');
        QApplication::clipboard()->setText(patch);
    });
    layout->addWidget(buttons);
    int selected = -1;
    const auto jump = [&](int step) {
        if (locations.isEmpty()) return;
        selected = qBound(0, selected + step, int(locations.size()) - 1);
        for (auto *view : {left, right}) {
            view->setTextCursor(QTextCursor(view->document()->findBlockByNumber(locations.at(selected))));
            view->centerCursor();
        }
    };
    connect(back, &QPushButton::clicked, &dialog, [&] { jump(-1); });
    connect(next, &QPushButton::clicked, &dialog, [&] { jump(1); });
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    dialog.exec();
}
