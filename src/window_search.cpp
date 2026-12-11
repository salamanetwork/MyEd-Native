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
    auto *resultPane = new QSplitter(&dialog);
    resultPane->addWidget(results);
    auto *context = new QPlainTextEdit(resultPane);
    context->setReadOnly(true);
    context->setFont(codeFont());
    resultPane->addWidget(context);
    resultPane->setSizes({450, 260});
    layout->addWidget(resultPane);
    auto *feedback = new QLabel(&dialog);
    auto *footer = new QHBoxLayout;
    auto *cancelScan = new QPushButton(tr("Cancel search"), &dialog);
    cancelScan->hide();
    footer->addWidget(feedback, 1);
    footer->addWidget(cancelScan);
    layout->addLayout(footer);
        const QList<QPair<QString, std::function<void()>>> commands{
            {tr("Split Editor Side by Side"), [this] { if (current()) current()->splitCode(Qt::Horizontal); }},
            {tr("Split Editor Above and Below"), [this] { if (current()) current()->splitCode(Qt::Vertical); }},
            {tr("Open Another File in Split"), [this] { splitWithFile(); }},
            {tr("Close Editor Split"), [this] { if (current()) current()->closeCodeSplit(); }},
            {tr("Compare with Last Saved"), [this] { compareDocument("saved"); }},
            {tr("Compare with Git HEAD"), [this] { compareDocument("head"); }},
            {tr("Compare with Git Commit"), [this] { compareDocument("commit"); }},
            {tr("Compare with Another File"), [this] { compareDocument("file"); }},
            {tr("Find and Replace in Workspace"), [this] { showProjectSearch(); }},
            {tr("Rename Symbol"), [this] { requestRename(); }},
            {tr("Find in Document"), [this] { showFind(); }},
            {tr("New File"), [this] { newWorkspaceFile(); }},
            {tr("Web Search"), [this] { webSearch(); }},
            {tr("Git Project Status"), [this] { showGit(); }},
            {tr("Run Project"), [this] { runProjectTask(false); }},
            {tr("Build Project"), [this] { runProjectTask(true); }},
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
    connect(results, &QListWidget::currentItemChanged, &dialog, [&](QListWidgetItem *item) {
        context->clear();
        if (!item) return;
        const auto path = item->data(Qt::UserRole).toString();
        if (path.isEmpty()) return;
        QString text;
        bool isOpen = false;
        for (int i = 0; i < tabs.count(); ++i) {
            const auto *doc = static_cast<Document *>(tabs.widget(i));
            if (doc->path != path) continue;
            text = doc->source->toPlainText();
            isOpen = true;
            break;
        }
        if (!isOpen) {
            QFile file(path);
            if (!file.open(QIODevice::ReadOnly) || file.size() > 1024 * 1024) return;
            QStringDecoder decoder(QStringDecoder::Utf8, QStringConverter::Flag::Stateless);
            text = decoder(file.readAll());
            if (decoder.hasError() || text.contains(QChar::Null)) return;
        }
        const auto lines = text.split('\n');
        const int line = qMax(0, item->data(Qt::UserRole + 2).toInt());
        QStringList preview;
        for (int i = qMax(0, line - 4); i < qMin(int(lines.size()), line + 5); ++i)
            preview.append(QStringLiteral("%1  %2").arg(i + 1).arg(lines.at(i).left(500)));
        context->setPlainText(preview.join('\n'));
    });
    const auto selectFirst = [&] {
        if (results->currentRow() < 0 && results->count()) results->setCurrentRow(0);
    };
    const auto refresh = [&] {
        scan.stop();
        iterator.reset();
        results->clear();
        feedback->clear();
        cancelScan->hide();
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
        cancelScan->show();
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
            cancelScan->hide();
            feedback->setText(more || contentResults >= contentLimit ? tr("Result limit reached.") : QString());
        }
    });
    connect(cancelScan, &QPushButton::clicked, &dialog, [&] {
        scan.stop();
        debounce.stop();
        iterator.reset();
        cancelScan->hide();
        feedback->setText(tr("Search canceled. Partial results are shown."));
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
    auto *regex = new QCheckBox(tr("Regular expression"), &dialog);
    auto *whole = new QCheckBox(tr("Whole word"), &dialog);
    auto *include = new QLineEdit("*", &dialog);
    auto *exclude = new QLineEdit(".git;.venv;build;node_modules", &dialog);
    form->addRow(tr("File patterns (separated by ;)"), include);
    form->addRow(tr("Excluded folders"), exclude);
    form->addRow(matchCase);
    form->addRow(regex);
    form->addRow(whole);
    layout->addLayout(form);
    auto *rows = new QTreeWidget(&dialog);
    rows->setHeaderLabels({tr("File and line"), tr("Current text"), tr("After replacement")});
    rows->setUniformRowHeights(true);
    layout->addWidget(rows);
    auto *message = new QLabel(&dialog);
    layout->addWidget(message);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    auto *preview = buttons->addButton(tr("Preview"), QDialogButtonBox::ActionRole);
    auto *apply = buttons->addButton(tr("Replace Checked Matches"), QDialogButtonBox::ActionRole);
    apply->setEnabled(false);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    struct Match { int start, length; QTreeWidgetItem *item; };
    struct Change { QString path; QByteArray original; QString decoded; QList<Match> matches; };
    QList<Change> changes;
    QTimer scan;
    std::unique_ptr<QDirIterator> files;
    QString needle, replacement;
    QRegularExpression expression;
    int totalMatches = 0;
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
    connect(regex, &QCheckBox::toggled, &dialog, reset);
    connect(whole, &QCheckBox::toggled, &dialog, reset);
    connect(include, &QLineEdit::textChanged, &dialog, reset);
    connect(exclude, &QLineEdit::textChanged, &dialog, reset);
    connect(preview, &QPushButton::clicked, &dialog, [&] {
        reset();
        needle = find->text();
        replacement = replace->text();
        if (needle.isEmpty()) return;
        auto pattern = regex->isChecked() ? needle : QRegularExpression::escape(needle);
        if (whole->isChecked()) pattern = QStringLiteral("(?<![\\p{L}\\p{N}_])(?:%1)(?![\\p{L}\\p{N}_])").arg(pattern);
        expression = QRegularExpression(pattern, matchCase->isChecked() ? QRegularExpression::NoPatternOption
                                                                       : QRegularExpression::CaseInsensitiveOption);
        if (!expression.isValid()) { message->setText(expression.errorString()); return; }
        totalMatches = 0;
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
               changes.size() < 300 && totalMatches < 3000 && bytesInPreview < 24 * 1024 * 1024) {
            const QString path = files->next();
            ++examined;
            const auto relative = root.relativeFilePath(path);
            auto folders = relative.split('/');
            folders.removeLast();
            const auto ignored = exclude->text().split(';', Qt::SkipEmptyParts);
            if (std::any_of(folders.cbegin(), folders.cend(), [&](const QString &folder) { return QDir::match(ignored, folder); }))
                continue;
            const auto patterns = include->text().split(';', Qt::SkipEmptyParts);
            if (!patterns.isEmpty() && !QDir::match(patterns, QFileInfo(path).fileName())) continue;
            QFile file(path);
            if (file.size() > 1024 * 1024 || !file.open(QIODevice::ReadOnly)) continue;
            const auto original = file.readAll();
            QStringDecoder decode(QStringDecoder::Utf8);
            const QString decoded = decode(original);
            if (decode.hasError() || decoded.contains(QChar::Null)) continue;
            auto matches = expression.globalMatch(decoded);
            if (!matches.hasNext()) continue;
            Change change{path, original, decoded, {}};
            auto *item = new QTreeWidgetItem(rows, {relative});
            item->setFlags(item->flags() | Qt::ItemIsAutoTristate);
            item->setCheckState(0, Qt::Unchecked);
            qsizetype lineStart = 0;
            qsizetype lineEnd = decoded.indexOf('\n');
            int line = 0;
            while (matches.hasNext() && totalMatches < 3000) {
                const auto match = matches.next();
                if (!match.capturedLength()) continue;
                const auto start = match.capturedStart();
                while (lineEnd >= 0 && lineEnd < start) {
                    lineStart = lineEnd + 1;
                    lineEnd = decoded.indexOf('\n', lineStart);
                    ++line;
                }
                const auto column = start - lineStart;
                auto *entry = new QTreeWidgetItem(item, {
                    QStringLiteral("%1:%2").arg(line + 1).arg(column + 1),
                    match.captured().left(240), replacement.left(240)});
                entry->setCheckState(0, Qt::Unchecked);
                entry->setData(0, Qt::UserRole, path);
                entry->setData(1, Qt::UserRole, line);
                entry->setData(2, Qt::UserRole, int(column));
                change.matches.append(Match{int(start), int(match.capturedLength()), entry});
                ++totalMatches;
            }
            if (change.matches.isEmpty()) { delete item; continue; }
            bytesInPreview += original.size() + decoded.size() * 2;
            changes.append(std::move(change));
        }
        const bool more = files->hasNext();
        if (more && examined < 15000 && changes.size() < 300 && totalMatches < 3000 && bytesInPreview < 24 * 1024 * 1024) return;
        scan.stop();
        files.reset();
        apply->setEnabled(!changes.isEmpty());
        message->setText(tr("%1 matches in %2 files. Check individual matches or their parent file.").arg(totalMatches).arg(changes.size()) +
            (more ? tr(" Search limit reached.") : QString()));
    });
    connect(rows, &QTreeWidget::itemActivated, &dialog, [&](QTreeWidgetItem *row) {
        const auto path = row->data(0, Qt::UserRole).toString();
        if (path.isEmpty()) return;
        const int line = row->data(1, Qt::UserRole).toInt();
        openFile(path);
        if (current() && current()->path == QFileInfo(path).canonicalFilePath()) navigatePosition(line, row->data(2, Qt::UserRole).toInt());
    });
    connect(apply, &QPushButton::clicked, &dialog, [&] {
        const auto checked = [](const Match &match) { return match.item->checkState(0) == Qt::Checked; };
        int selected = 0;
        for (const auto &change : changes) selected += int(std::count_if(change.matches.cbegin(), change.matches.cend(), checked));
        if (!selected) return;
        if (QMessageBox::question(&dialog, tr("Apply replacements"),
            tr("Replace %1 checked matches? Open files and files changed since preview will be skipped.").arg(selected))
            != QMessageBox::Yes) return;
        int replaced = 0, skipped = 0;
        for (const auto &change : changes) {
            if (!std::any_of(change.matches.cbegin(), change.matches.cend(), checked)) continue;
            const auto canonical = QFileInfo(change.path).canonicalFilePath();
            bool open = false;
            for (int i = 0; i < tabs.count(); ++i)
                open |= static_cast<Document *>(tabs.widget(i))->path == canonical;
            QFile original(change.path);
            if (open || canonical.isEmpty() || QFileInfo(change.path).isSymLink() ||
                !original.open(QIODevice::ReadOnly) || original.size() != change.original.size() ||
                original.readAll() != change.original) { ++skipped; continue; }
            original.close();
            auto updated = change.decoded;
            for (auto match = change.matches.crbegin(); match != change.matches.crend(); ++match)
                if (checked(*match)) updated.replace(match->start, match->length, replacement);
            auto encoded = updated.toUtf8();
            if (change.original.startsWith("\xef\xbb\xbf")) encoded.prepend("\xef\xbb\xbf");
            QSaveFile target(change.path);
            if (!target.open(QIODevice::WriteOnly) || target.write(encoded) != encoded.size() ||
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
    if (base == "head" || base == "commit") {
        const auto git = QStandardPaths::findExecutable("git");
        if (git.isEmpty()) { problem(tr("Git executable was not found.")); return; }
        const QFileInfo file(doc->path);
        QString revision = "HEAD";
        if (base == "commit") {
            bool accepted = false;
            revision = QInputDialog::getText(this, tr("Compare with Git Commit"),
                tr("Commit hash, branch, or tag"), QLineEdit::Normal, {}, &accepted).trimmed();
            if (!accepted || revision.isEmpty()) return;

            QProcess resolve;
            resolve.setWorkingDirectory(file.absolutePath());
            resolve.start(git, {"rev-parse", "--verify", "--end-of-options", revision + "^{commit}"});
            if (!resolve.waitForFinished(2000) || resolve.exitCode() != 0 ||
                resolve.exitStatus() != QProcess::NormalExit) {
                problem(tr("Git could not resolve that revision to a commit."));
                return;
            }
            revision = QString::fromLatin1(resolve.readAllStandardOutput().trimmed());
        }
        QProcess process;
        process.setWorkingDirectory(file.absolutePath());
        process.start(git, {"show", revision + ":./" + file.fileName(), "--"});
        if (!process.waitForFinished(2000) || process.exitCode() != 0 ||
            process.exitStatus() != QProcess::NormalExit) {
            problem(tr("Could not read this file at the selected Git revision."));
            return;
        }
        bytes = process.readAllStandardOutput();
        title = revision == "HEAD" ? tr("Git HEAD") : tr("Git commit %1").arg(revision.left(12));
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
    showComparison(doc, previous, title, false);
}

void Window::showComparison(Document *doc, const QString &previous, const QString &title, bool review) {
    const auto currentText = doc->source->toPlainText();
    if (!review && previous == currentText) { statusBar()->showMessage(tr("No differences."), 4000); return; }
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
    dialog.setWindowTitle(review ? tr("Review Unsaved Changes")
                                 : tr("Compare %1").arg(QFileInfo(doc->path).fileName()));
    dialog.resize(1024, 650);
    auto *layout = new QVBoxLayout(&dialog);
    if (review && doc->hasFormatChanges()) {
        auto *format = new QLabel(doc->formatChanges(), &dialog);
        layout->addWidget(format);
    }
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
    if (previous.endsWith('\n') != currentText.endsWith('\n')) {
        layout->insertWidget(0, new QLabel(currentText.endsWith('\n')
            ? tr("Final newline added") : tr("Final newline removed"), &dialog));
    }
    struct DiffRow { QString oldText, newText; int oldLine = 0, newLine = 0, hunk = -1; };
    struct Hunk { int first, count; QStringList saved; };
    QList<DiffRow> rows;
    QList<Hunk> hunks;
    QHash<QString, int> removals, additions;
    for (int i = 0, j = 0; i < n || j < m;) {
        if (i < n && j < m && before[i] == after[j]) {
            rows.append(DiffRow{before[i], after[j], i + 1, j + 1});
            ++i;
            ++j;
            continue;
        }
        const int firstOld = i, first = j;
        QStringList removed, added;
        while (i < n || j < m) {
            if (i < n && j < m && before[i] == after[j]) break;
            if (i == n || (j < m && lengths[i * stride + j + 1] > lengths[(i + 1) * stride + j])) {
                ++additions[after[j]];
                added.append(after[j++]);
            } else {
                ++removals[before[i]];
                removed.append(before[i++]);
            }
        }
        const int hunk = int(hunks.size());
        hunks.append(Hunk{first, j - first, removed});
        for (qsizetype k = 0; k < qMax(removed.size(), added.size()); ++k)
            rows.append(DiffRow{removed.value(k), added.value(k),
                k < removed.size() ? firstOld + int(k) + 1 : 0,
                k < added.size() ? first + int(k) + 1 : 0, hunk});
    }

    auto *options = new QHBoxLayout;
    auto *unified = new QCheckBox(tr("Unified view"), &dialog);
    auto *hideContext = new QCheckBox(tr("Hide unchanged lines"), &dialog);
    auto *hideWhitespace = new QCheckBox(tr("Hide whitespace-only changes"), &dialog);
    options->addWidget(unified);
    options->addWidget(hideContext);
    options->addWidget(hideWhitespace);
    options->addStretch();
    layout->insertLayout(review && doc->hasFormatChanges() ? 1 : 0, options);
    QList<int> locations;
    QList<int> visibleHunks;
    const bool dark = palette().base().color().lightness() < 128;
    const auto spaces = [](QString text) {
        text.replace(' ', QChar(0x00b7));
        text.replace('\t', QChar(0x2192));
        return text;
    };
    const auto withoutWhitespace = [](QString text) {
        return text.remove(QRegularExpression(QStringLiteral("\\s+")));
    };
    const auto moved = [&](const QString &line) {
        return !line.trimmed().isEmpty() && removals.value(line) == 1 && additions.value(line) == 1;
    };
    const auto draw = [&](QTextCursor &cursor, int &count, const QString &text, int number, bool changed,
                          bool added, qsizetype start, qsizetype end, bool isMoved) {
        if (count++) cursor.insertBlock();
        QTextBlockFormat block;
        if (changed && number) block.setBackground(QColor(added ? (dark ? "#204432" : "#ddf5e4")
                                                                : (dark ? "#49272c" : "#ffe2e4")));
        cursor.setBlockFormat(block);
        cursor.setCharFormat(QTextCharFormat());
        if (!number) return;
        cursor.insertText(QStringLiteral("%1 %2  ").arg(changed ? (added ? "+" : "−") : " ").arg(number, 5));
        if (changed && start < end) {
            cursor.insertText(text.left(start));
            QTextCharFormat highlight;
            highlight.setBackground(QColor(added ? (dark ? "#347453" : "#9ce5b1")
                                                 : (dark ? "#8b424e" : "#ffacb5")));
            cursor.insertText(spaces(text.mid(start, end - start)), highlight);
            cursor.insertText(text.mid(end), QTextCharFormat());
        } else cursor.insertText(text);
        if (isMoved) cursor.insertText(tr("   [Moved]"));
    };
    const auto render = [&] {
        left->clear();
        right->clear();
        left->parentWidget()->setVisible(!unified->isChecked());
        locations.clear();
        visibleHunks.clear();
        int leftCount = 0, rightCount = 0;
        QTextCursor oldCursor(left->document()), newCursor(right->document());
        for (const auto &row : rows) {
            if (hideWhitespace->isChecked() && row.hunk >= 0 && row.oldLine && row.newLine &&
                withoutWhitespace(row.oldText) == withoutWhitespace(row.newText)) continue;
            const bool changed = row.hunk >= 0;
            if (!changed && hideContext->isChecked()) continue;
            if (changed && (visibleHunks.isEmpty() || visibleHunks.last() != row.hunk)) {
                visibleHunks.append(row.hunk);
                locations.append(rightCount);
            }
            qsizetype commonStart = 0, commonEnd = 0;
            const auto overlap = qMin(row.oldText.size(), row.newText.size());
            while (commonStart < overlap && row.oldText.at(commonStart) == row.newText.at(commonStart)) ++commonStart;
            while (commonEnd < overlap - commonStart &&
                   row.oldText.at(row.oldText.size() - 1 - commonEnd) ==
                   row.newText.at(row.newText.size() - 1 - commonEnd)) ++commonEnd;
            if (unified->isChecked() && changed && row.oldLine)
                draw(newCursor, rightCount, row.oldText, row.oldLine, true, false,
                     commonStart, row.oldText.size() - commonEnd, moved(row.oldText));
            if (!unified->isChecked())
                draw(oldCursor, leftCount, row.oldText, row.oldLine, changed, false,
                     commonStart, row.oldText.size() - commonEnd, changed && moved(row.oldText));
            if (!unified->isChecked() || row.newLine)
                draw(newCursor, rightCount, row.newText, row.newLine, changed, true,
                     commonStart, row.newText.size() - commonEnd, changed && moved(row.newText));
        }
    };
    render();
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
    auto *restore = buttons->addButton(tr("Restore Selected Change"), QDialogButtonBox::ActionRole);
    restore->setEnabled(false);
    restore->setVisible(!review);
    const auto refresh = [&] {
        selected = -1;
        restore->setEnabled(false);
        render();
    };
    for (auto *option : {unified, hideContext, hideWhitespace})
        connect(option, &QCheckBox::toggled, &dialog, refresh);
    connect(restore, &QPushButton::clicked, &dialog, [&] {
        if (selected < 0 || selected >= visibleHunks.size() || doc->source->isReadOnly() ||
            doc->source->toPlainText() != currentText) return;
        if (QMessageBox::question(&dialog, tr("Restore change"), tr("Replace this change in the editor using the comparison version?"))
            != QMessageBox::Yes) return;
        const auto &hunk = hunks.at(visibleHunks.at(selected));
        auto merged = after;
        merged.remove(hunk.first, hunk.count);
        for (qsizetype i = 0; i < hunk.saved.size(); ++i) merged.insert(hunk.first + i, hunk.saved.at(i));
        auto cursor = doc->source->textCursor();
        cursor.beginEditBlock();
        cursor.select(QTextCursor::Document);
        cursor.insertText(merged.join('\n'));
        cursor.endEditBlock();
        dialog.accept();
    });
    const auto jump = [&](int step) {
        if (locations.isEmpty()) return;
        selected = qBound(0, selected + step, int(locations.size()) - 1);
        restore->setEnabled(!doc->source->isReadOnly());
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
