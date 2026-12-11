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
#include <QEventLoop>
#include <QSet>
#include <QHBoxLayout>
#include <QMenuBar>
#include <QFileDialog>
#include <QInputDialog>
#include <QUrlQuery>
#include <QClipboard>
#include <QTextBlockFormat>
#include <QVBoxLayout>

namespace {
class SearchPopup : public QDialog {
public:
    explicit SearchPopup(QWidget *parent) : QDialog(parent, Qt::Popup) {}
    QEventLoop loop;
protected:
    void hideEvent(QHideEvent *event) override {
        loop.quit();
        QDialog::hideEvent(event);
    }
};

bool fuzzyMatch(const QString &candidate, const QString &query) {
    qsizetype position = 0;
    for (const auto character : candidate) {
        if (position == query.size()) return true;
        if (character.toCaseFolded() == query.at(position).toCaseFolded()) ++position;
    }
    return position == query.size();
}
}

void Window::quickOpen(bool palette, const QString &initial, bool searchContents) {
    if (quickPopup) { quickPopup->reject(); return; }
    auto root = activeRoot;
    if (root.isEmpty() && current() && !current()->path.isEmpty()) root = QFileInfo(current()->path).absolutePath();
    const QDir directory(root);
    const bool scanDisk = !root.isEmpty() && !directory.isRoot();
    SearchPopup dialog(this);
    quickPopup = &dialog;
    dialog.setWindowTitle(palette ? tr("Command Palette") : tr("Quick Search"));
    dialog.resize(720, 400);
    const auto global = mapToGlobal(QPoint(qMax(0, (width() - 720) / 2), menuBar()->height() + 8));
    dialog.move(global);
    auto *layout = new QVBoxLayout(&dialog);
    auto *header = new QHBoxLayout;
    auto *query = new QLineEdit(&dialog);
    query->setPlaceholderText(searchContents ? tr("Find files and text in workspace, or > for commands")
                                             : tr("Find files, or > for commands"));
    header->addWidget(query);
    auto *close = new QPushButton(tr("Close"), &dialog);
    connect(close, &QPushButton::clicked, &dialog, &QDialog::reject);
    header->addWidget(close);
    layout->addLayout(header);
    auto *results = new QListWidget(&dialog);
    layout->addWidget(results);
    auto *feedback = new QLabel(&dialog);
    layout->addWidget(feedback);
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
    QTimer scan;
    QTimer debounce;
    debounce.setSingleShot(true);
    std::unique_ptr<QDirIterator> iterator;
    QString filter;
    QSet<QString> visited;
    int examined = 0;
    int contentResults = 0;
    constexpr int fileLimit = 15000;
    constexpr int resultLimit = 400;
    constexpr int contentLimit = 220;

    const auto addFile = [&](const QString &path, const QString &name, int line, const QString &snippet) {
        auto *entry = new QListWidgetItem(line < 0 ? name
            : QStringLiteral("%1:%2  %3").arg(name).arg(line + 1).arg(snippet.trimmed().left(170)), results);
        entry->setData(Qt::UserRole, path);
        entry->setData(Qt::UserRole + 2, line);
    };
    const auto addMatches = [&](const QString &path, const QString &text) {
        const auto name = root.isEmpty() ? QFileInfo(path).fileName() : directory.relativeFilePath(path);
        if (results->count() < resultLimit && fuzzyMatch(name, filter)) addFile(path, name, -1, {});
        if (!searchContents || filter.isEmpty() || contentResults >= contentLimit) return;
        qsizetype offset = 0;
        int line = 0;
        for (int found = 0; offset < text.size() && found < 4 && results->count() < resultLimit &&
             contentResults < contentLimit; ++line) {
            const auto newline = text.indexOf('\n', offset);
            const auto end = newline < 0 ? text.size() : newline;
            const auto view = QStringView(text).mid(offset, end - offset);
            if (view.contains(filter, Qt::CaseInsensitive)) {
                addFile(path, name, line, view.left(240).toString());
                ++found;
                ++contentResults;
            }
            offset = end + 1;
        }
    };
    const auto selectFirst = [&] {
        if (results->currentRow() < 0 && results->count()) results->setCurrentRow(0);
    };
    const auto refresh = [&] {
        scan.stop();
        iterator.reset();
        results->clear();
        feedback->clear();
        filter = query->text().trimmed();
        if (filter.startsWith('>') || (palette && filter.isEmpty())) {
            const auto commandFilter = filter.mid(1).trimmed();
            for (qsizetype i = 0; i < commands.size(); ++i) {
                if (!fuzzyMatch(commands.at(i).first, commandFilter)) continue;
                auto *item = new QListWidgetItem(commands.at(i).first, results);
                item->setData(Qt::UserRole + 1, int(i));
            }
            selectFirst();
            return;
        }
        examined = 0;
        contentResults = 0;
        visited.clear();
        for (int i = 0; i < tabs.count(); ++i) {
            auto *doc = static_cast<Document *>(tabs.widget(i));
            if (doc->path.isEmpty()) {
                if (searchContents && !filter.isEmpty() && doc->source->toPlainText().contains(filter, Qt::CaseInsensitive)) {
                    addFile({}, tabs.tabText(i), -1, {});
                    results->item(results->count() - 1)->setData(Qt::UserRole + 3, i);
                }
                continue;
            }
            visited.insert(doc->path);
            addMatches(doc->path, searchContents && !filter.isEmpty() ? doc->source->toPlainText() : QString());
        }
        selectFirst();
        if (!scanDisk) return;
        iterator = std::make_unique<QDirIterator>(root, QDir::Files | QDir::Readable | QDir::NoSymLinks,
                                                  QDirIterator::Subdirectories);
        feedback->setText(tr("Searching workspace…"));
        scan.start(0);
    };
    connect(&scan, &QTimer::timeout, &dialog, [&] {
        QElapsedTimer elapsed;
        elapsed.start();
        while (iterator->hasNext() && elapsed.elapsed() < 10 && examined < fileLimit && results->count() < resultLimit) {
            const auto path = iterator->next();
            ++examined;
            if (visited.contains(path)) continue;
            QString text;
            if (searchContents && !filter.isEmpty() && contentResults < contentLimit) {
                QFile file(path);
                if (file.size() <= 1024 * 1024 && file.open(QIODevice::ReadOnly)) {
                    QStringDecoder decoder(QStringDecoder::Utf8, QStringConverter::Flag::Stateless);
                    const QString decoded = decoder(file.read(1024 * 1024));
                    if (!decoder.hasError() && !decoded.contains(QChar::Null)) text = decoded;
                }
            }
            addMatches(path, text);
        }
        selectFirst();
        const bool more = iterator->hasNext();
        if (!more || examined >= fileLimit || results->count() >= resultLimit) {
            scan.stop();
            feedback->setText(more || contentResults >= contentLimit ? tr("Result limit reached.") : QString());
        }
    });
    connect(&debounce, &QTimer::timeout, &dialog, refresh);
    connect(query, &QLineEdit::textChanged, &dialog, [&] {
        scan.stop();
        results->clear();
        debounce.start(80);
    });
    const auto shortcut = [&dialog](const QKeySequence &key, auto action) {
        auto *binding = new QShortcut(key, &dialog);
        binding->setContext(Qt::WidgetWithChildrenShortcut);
        QObject::connect(binding, &QShortcut::activated, &dialog, action);
    };
    shortcut(QKeySequence("Ctrl+Shift+B"), [&] { dialog.reject(); });
    shortcut(QKeySequence("Ctrl+Shift+P"), [&] { dialog.reject(); });
    shortcut(QKeySequence(Qt::Key_Down), [&] {
        if (results->currentRow() + 1 < results->count()) results->setCurrentRow(results->currentRow() + 1);
    });
    shortcut(QKeySequence(Qt::Key_Up), [&] {
        if (results->currentRow() > 0) results->setCurrentRow(results->currentRow() - 1);
    });
    connect(query, &QLineEdit::returnPressed, &dialog, [&] { if (results->currentItem()) dialog.accept(); });
    connect(results, &QListWidget::itemActivated, &dialog, [&] { dialog.accept(); });
    query->setText(initial);
    debounce.stop();
    refresh();
    dialog.show();
    query->setFocus();
    if (dialog.isVisible()) dialog.loop.exec();
    quickPopup.clear();
    scan.stop();
    debounce.stop();
    if (dialog.result() != QDialog::Accepted || !results->currentItem()) return;
    const auto *item = results->currentItem();
    const auto command = item->data(Qt::UserRole + 1);
    if (command.isValid()) { commands.at(command.toInt()).second(); return; }
    const auto tab = item->data(Qt::UserRole + 3);
    if (tab.isValid()) { tabs.setCurrentIndex(tab.toInt()); return; }
    const auto path = item->data(Qt::UserRole).toString();
    const int line = item->data(Qt::UserRole + 2).toInt();
    openFile(path);
    if (line >= 0 && current() && current()->path == QFileInfo(path).canonicalFilePath())
        navigatePosition(line, 0);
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
