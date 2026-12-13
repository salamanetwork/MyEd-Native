#include "window.hpp"
#include "advanced_search.hpp"
#include "project_operations.hpp"
#include <QDialog>
#include <QDialogButtonBox>
#include <QVBoxLayout>
#include <QFormLayout>
#include <QComboBox>
#include <QCheckBox>
#include <QPushButton>
#include <QInputDialog>
#include <QMessageBox>
#include <QThreadPool>
#include <QStatusBar>
#include <QTextDocument>
#include <QSpinBox>
#include <QFileDialog>
#include <QSaveFile>
#include <QJsonArray>

void Window::showAdvancedSearch() {
    QDialog dialog(this); dialog.setWindowTitle(tr("Workspace Search / Preview Replacements")); dialog.resize(1100, 750);
    QVBoxLayout layout(&dialog); QFormLayout form; layout.addLayout(&form);
    QPlainTextEdit find, replace; find.setMaximumHeight(80); replace.setMaximumHeight(65); form.addRow(tr("Find — multiple lines supported"), &find); form.addRow(tr("Replacement — regex groups: $1 or \\1"), &replace);
    QCheckBox regex(tr("Regular expression")), matchCase(tr("Match case")), whole(tr("Whole word")), dotAll(tr("Regex dot matches newlines")), skip(tr("Exclude strings and comments (lexical)"));
    form.addRow(&regex); form.addRow(&matchCase); form.addRow(&whole); form.addRow(&dotAll); form.addRow(&skip);
    QComboBox scope; scope.addItems({tr("Project / Folder"), tr("Open Files"), tr("Modified Files — dirty editors and Git HEAD diff"), tr("Current Scope — innermost block"), tr("File Names — glob or regex")}); form.addRow(tr("Scope"), &scope);
    QComboBox language; language.addItem(tr("All Languages"), ""); QSet<QString> languages;
    for (const auto &p : languageServerPresets().keys()) languages.insert(p); for (const auto &s : additionalBuiltInSyntax()) languages.insert(s.name); for (const auto &s : syntaxDefinitions()) languages.insert(s.name);
    QStringList sorted = languages.values(); sorted.sort(); for (const auto &s : sorted) language.addItem(s, s); form.addRow(tr("Language"), &language);
    QLineEdit patterns("*"); form.addRow(tr("File patterns, separated by ;"), &patterns);
    QLineEdit folder; form.addRow(tr("Folder prefix, relative to project"), &folder);
    QSpinBox maximumSize; maximumSize.setRange(1, 2048); maximumSize.setValue(2048); maximumSize.setSuffix(" KiB"); form.addRow(tr("Maximum file size"), &maximumSize);
    QCheckBox ignoreMarks(tr("Ignore Arabic diacritics")), normalizeArabic(tr("Normalize Arabic Alef / Ya")), groupFolders(tr("Group results by folder")); form.addRow(&ignoreMarks); form.addRow(&normalizeArabic); form.addRow(&groupFolders);
    QComboBox saved; saved.setEditable(false); QComboBox history; history.addItems(QSettings().value("advancedSearch/history").toStringList());
    form.addRow(tr("Saved searches"), &saved); form.addRow(tr("Recent queries"), &history);
    QTreeWidget rows; rows.setHeaderLabels({tr("File / line"), tr("Current match"), tr("Replacement")}); rows.setUniformRowHeights(true); layout.addWidget(&rows); QLabel status; layout.addWidget(&status);
    QDialogButtonBox buttons(QDialogButtonBox::Close); auto *search = buttons.addButton(tr("Search / Preview"), QDialogButtonBox::ActionRole); auto *stop = buttons.addButton(tr("Stop"), QDialogButtonBox::ActionRole); auto *apply = buttons.addButton(tr("Apply Checked"), QDialogButtonBox::ActionRole); auto *save = buttons.addButton(tr("Save Search…"), QDialogButtonBox::ActionRole); auto *load = buttons.addButton(tr("Load Saved"), QDialogButtonBox::ActionRole); auto *remove = buttons.addButton(tr("Delete Saved"), QDialogButtonBox::ActionRole); auto *pin = buttons.addButton(tr("Pin Results"), QDialogButtonBox::ActionRole); auto *exportResults = buttons.addButton(tr("Export CSV / JSON…"), QDialogButtonBox::ActionRole); auto *clear = buttons.addButton(tr("Clear History"), QDialogButtonBox::ActionRole); layout.addWidget(&buttons); apply->setEnabled(false);
    connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    const auto reloadSaved = [&] { saved.clear(); saved.addItems(QSettings().value("advancedSearch/saved").toMap().keys()); }; reloadSaved();
    connect(save, &QPushButton::clicked, &dialog, [&] { bool ok; const auto name = QInputDialog::getText(&dialog, tr("Save Search"), tr("Name"), QLineEdit::Normal, {}, &ok).trimmed(); if (!ok || name.isEmpty() || name.size() > 100) return; auto presets = QSettings().value("advancedSearch/saved").toMap(); if (presets.size() >= 100 && !presets.contains(name)) { status.setText(tr("Saved-search limit reached.")); return; } presets.insert(name, QVariantMap{{"find", find.toPlainText().left(4096)}, {"replace", replace.toPlainText().left(4096)}, {"regex", regex.isChecked()}, {"case", matchCase.isChecked()}, {"whole", whole.isChecked()}, {"dotAll", dotAll.isChecked()}, {"skip", skip.isChecked()}, {"patterns", patterns.text()}, {"scope", scope.currentIndex()}, {"language", language.currentData()}, {"folder", folder.text()}, {"maximumKiB", maximumSize.value()}, {"ignoreMarks", ignoreMarks.isChecked()}, {"normalizeArabic", normalizeArabic.isChecked()}, {"groupFolders", groupFolders.isChecked()}}); QSettings().setValue("advancedSearch/saved", presets); reloadSaved(); saved.setCurrentText(name); });
    connect(load, &QPushButton::clicked, &dialog, [&] { const auto p = QSettings().value("advancedSearch/saved").toMap().value(saved.currentText()).toMap(); if (p.isEmpty()) return; find.setPlainText(p.value("find").toString()); replace.setPlainText(p.value("replace").toString()); regex.setChecked(p.value("regex").toBool()); matchCase.setChecked(p.value("case").toBool()); whole.setChecked(p.value("whole").toBool()); dotAll.setChecked(p.value("dotAll").toBool()); skip.setChecked(p.value("skip").toBool()); patterns.setText(p.value("patterns", "*").toString()); scope.setCurrentIndex(qBound(0, p.value("scope").toInt(), 4)); language.setCurrentIndex(qMax(0, language.findData(p.value("language")))); folder.setText(p.value("folder").toString()); maximumSize.setValue(p.value("maximumKiB", 2048).toInt()); ignoreMarks.setChecked(p.value("ignoreMarks").toBool()); normalizeArabic.setChecked(p.value("normalizeArabic").toBool()); groupFolders.setChecked(p.value("groupFolders").toBool()); });
    connect(remove, &QPushButton::clicked, &dialog, [&] { auto p = QSettings().value("advancedSearch/saved").toMap(); p.remove(saved.currentText()); QSettings().setValue("advancedSearch/saved", p); reloadSaved(); });
    connect(&history, &QComboBox::textActivated, &dialog, [&](const QString &s) { find.setPlainText(s); }); connect(clear, &QPushButton::clicked, &dialog, [&] { QSettings().remove("advancedSearch/history"); history.clear(); });
    std::shared_ptr<AdvancedSearch::State> state; QList<AdvancedSearch::File> results; QHash<QString,QPointer<Document>> openDocs; QList<QTreeWidgetItem *> fileRows; QHash<QString,QTreeWidgetItem *> folderRows; QTimer poll; poll.setInterval(50);
    const auto invalidate = [&] { if (state) state->cancel->store(true); poll.stop(); state.reset(); apply->setEnabled(false); results.clear(); fileRows.clear(); folderRows.clear(); rows.clear(); };
    connect(&find, &QPlainTextEdit::textChanged, &dialog, invalidate); connect(&replace, &QPlainTextEdit::textChanged, &dialog, invalidate);
    for (auto *check : {&regex, &matchCase, &whole, &dotAll, &skip, &ignoreMarks, &normalizeArabic, &groupFolders}) connect(check, &QCheckBox::toggled, &dialog, invalidate);
    connect(&scope, &QComboBox::currentIndexChanged, &dialog, invalidate); connect(&language, &QComboBox::currentIndexChanged, &dialog, invalidate); connect(&patterns, &QLineEdit::textChanged, &dialog, invalidate);
    connect(&folder, &QLineEdit::textChanged, &dialog, invalidate); connect(&maximumSize, &QSpinBox::valueChanged, &dialog, invalidate);
    connect(pin, &QPushButton::clicked, &dialog, [&] { pinSearchResults(&rows); });
    connect(exportResults, &QPushButton::clicked, &dialog, [&] {
        const auto path = QFileDialog::getSaveFileName(&dialog, tr("Export Results"), "search-results.json", "JSON (*.json);;CSV (*.csv)"); if (path.isEmpty()) return;
        QJsonArray entries; QString csv = "file,line,column,match,replacement\r\n";
        for (const auto &file : results) for (const auto &m : file.matches) { entries.append(QJsonObject{{"file", file.path}, {"line", m.line + 1}, {"column", m.column + 1}, {"match", m.before}, {"replacement", m.after}}); csv += SearchUtilities::csvCell(file.path) + ',' + QString::number(m.line + 1) + ',' + QString::number(m.column + 1) + ',' + SearchUtilities::csvCell(m.before) + ',' + SearchUtilities::csvCell(m.after) + "\r\n"; }
        const auto bytes = path.endsWith(".csv", Qt::CaseInsensitive) ? csv.toUtf8() : QJsonDocument(entries).toJson(); QSaveFile output(path); if (!output.open(QIODevice::WriteOnly) || output.write(bytes) != bytes.size() || !output.commit()) status.setText(output.errorString());
    });
    connect(stop, &QPushButton::clicked, &dialog, [&] { if (state) state->cancel->store(true); });
    connect(search, &QPushButton::clicked, &dialog, [&] {
        invalidate(); openDocs.clear(); if (find.toPlainText().isEmpty()) return;
        if (find.toPlainText().size() > 4096 || replace.toPlainText().size() > 4096) { status.setText(tr("Find and replacement are limited to 4096 characters each.")); return; }
        AdvancedSearch::Options options; options.root = activeRoot; options.needle = find.toPlainText(); options.replacement = replace.toPlainText(); options.patterns = patterns.text().isEmpty() ? "*" : patterns.text(); options.namesOnly = scope.currentIndex() == 4; options.scope = options.namesOnly ? 0 : scope.currentIndex(); options.maximumBytes = maximumSize.value() * 1024; options.folderFilter = QDir::fromNativeSeparators(folder.text().trimmed()); options.ignoreMarks = ignoreMarks.isChecked(); options.normalizeArabic = normalizeArabic.isChecked(); options.regex = regex.isChecked(); options.matchCase = matchCase.isChecked(); options.whole = whole.isChecked(); options.dotAll = dotAll.isChecked(); options.skipNonCode = skip.isChecked(); options.language = language.currentData().toString(); options.excluded = sharedProjectExclusions(); options.honorGit = QSettings().value("project/respectGitignore", true).toBool();
        if (options.scope == 0 && (activeRoot.isEmpty() || QDir(activeRoot).isRoot())) { status.setText(tr("Open a project or folder, or select Open Files.")); return; }
        if (!AdvancedSearch::expression(options).isValid()) { status.setText(AdvancedSearch::expression(options).errorString()); return; }
        for (const auto &definition : additionalBuiltInSyntax()) for (const auto &ext : definition.extensions) options.languages.insert(ext, definition.name);
        for (const auto &definition : syntaxDefinitions()) for (const auto &ext : definition.extensions) options.languages.insert(ext, definition.name);
        const QMap<QString,QString> basics{{"c","C/C++"},{"h","C/C++"},{"cpp","C/C++"},{"hpp","C/C++"},{"py","Python"},{"php","PHP"},{"pl","Perl"},{"pm","Perl"},{"md","Markdown"},{"json","JSON"},{"xml","XML"}};
        for (auto i = basics.cbegin(); i != basics.cend(); ++i) if (!options.languages.contains(i.key())) options.languages.insert(i.key(), i.value());
        qsizetype bytes = 0;
        for (int i = 0; i < tabs.count(); ++i) {
            auto *doc = static_cast<Document *>(tabs.widget(i)); if (options.scope == 3 && doc != current()) continue;
            if (doc->source->document()->characterCount() * 2 > options.maximumBytes) continue;
            const auto text = doc->source->toPlainText(); bytes += text.size() * 2; if (bytes > 32 * 1024 * 1024) { status.setText(tr("Open-buffer snapshots exceed 32 MiB.")); return; }
            const auto path = doc->path.isEmpty() ? QString("Untitled-%1").arg(i + 1) : doc->path; AdvancedSearch::Source source{text, doc->language};
            if (options.scope == 3) { const int line = doc->source->textCursor().blockNumber(); const auto ranges = doc->source->structure(); bool found = false; for (const auto &r : ranges) if (!r.comment && r.first <= line && line <= r.last) { source.first = doc->source->document()->findBlockByNumber(r.first).position(); const auto end = doc->source->document()->findBlockByNumber(r.last); source.last = end.position() + end.length() - 1; found = true; } if (!found) { status.setText(tr("No lexical block surrounds the cursor.")); return; } }
            options.buffers.insert(path, source); openDocs.insert(path, doc); if (doc->isDirty()) options.modified.insert(path);
        }
        auto recent = QSettings().value("advancedSearch/history").toStringList(); recent.removeAll(options.needle); recent.prepend(options.needle); while (recent.size() > 30) recent.removeLast(); QSettings().setValue("advancedSearch/history", recent); history.clear(); history.addItems(recent);
        state = std::make_shared<AdvancedSearch::State>(); const auto captured = state; QThreadPool::globalInstance()->start([captured, options] { AdvancedSearch::run(options, captured); }); poll.start(); status.setText(tr("Searching in the background…"));
    });
    connect(&poll, &QTimer::timeout, &dialog, [&] {
        if (!state) return; QList<AdvancedSearch::File> incoming; { const std::lock_guard<std::mutex> guard(state->mutex); incoming.swap(state->pending); }
        for (const auto &file : incoming) {
            const int index = results.size(); results.append(file); auto *parent = new QTreeWidgetItem({QDir(activeRoot).relativeFilePath(file.path) + QString(" (%1)").arg(file.matches.size())});
            if (groupFolders.isChecked()) { const auto directory = QFileInfo(file.path).absolutePath(); auto *group = folderRows.value(directory); if (!group) { group = new QTreeWidgetItem(&rows, {directory}); folderRows.insert(directory, group); } group->addChild(parent); }
            else rows.addTopLevelItem(parent); fileRows.append(parent); parent->setFlags(parent->flags() | Qt::ItemIsAutoTristate); parent->setCheckState(0, Qt::Unchecked);
            for (int j = 0; j < file.matches.size(); ++j) { const auto &m = file.matches[j]; auto *row = new QTreeWidgetItem(parent, {QString("%1:%2").arg(m.line + 1).arg(m.column + 1), m.before.left(300), m.after.left(300)}); row->setCheckState(0, Qt::Unchecked); row->setData(0, Qt::UserRole, index); row->setData(1, Qt::UserRole, j); row->setData(0, Qt::UserRole + 3, file.path); row->setData(0, Qt::UserRole + 4, m.line); row->setData(0, Qt::UserRole + 5, m.column); row->setToolTip(1, m.before.left(4000)); row->setToolTip(2, m.after.left(4000)); }
        }
        status.setText(tr("%1 matches · %2 files examined%3").arg(state->found.load()).arg(state->examined.load()).arg(state->done ? (state->cancel->load() ? tr(" · stopped") : tr(" · finished")) : tr(" · searching")));
        if (state->done) { poll.stop(); apply->setEnabled(!results.isEmpty() && scope.currentIndex() != 4); if (!state->error.isEmpty()) status.setText(state->error); if (state->limited) status.setText(status.text() + tr(" · search limit reached")); }
    });
    connect(&rows, &QTreeWidget::itemActivated, &dialog, [&](QTreeWidgetItem *row) { if (!row->data(0, Qt::UserRole).isValid()) return; const int i = row->data(0, Qt::UserRole).toInt(), j = row->data(1, Qt::UserRole).toInt(); const auto &file = results[i]; const auto &match = file.matches[j]; if (openDocs.value(file.path)) tabs.setCurrentWidget(openDocs.value(file.path)); else openFile(file.path); if (current()) navigatePosition(match.line, match.column); });
    connect(apply, &QPushButton::clicked, &dialog, [&] {
        struct EditorChange { QPointer<Document> doc; QString before, after; }; QList<EditorChange> edits; QList<ProjectOperations::Write> writes; int matches = 0;
        for (int i = 0; i < results.size(); ++i) { const auto &file = results[i]; auto updated = file.text; auto *parent = fileRows.value(i); if (!parent) continue; bool selected = false;
            for (int j = file.matches.size() - 1; j >= 0; --j) if (parent->child(j)->checkState(0) == Qt::Checked) { const auto &m = file.matches[j]; updated.replace(m.start, m.length, m.after); selected = true; ++matches; }
            if (!selected) continue;
            if (file.open) { const auto doc = openDocs.value(file.path); if (!doc || doc->source->isReadOnly() || doc->source->toPlainText() != file.text) { status.setText(tr("An editor changed. Preview again.")); return; } edits.append({doc, file.text, updated}); }
            else { for (int k = 0; k < tabs.count(); ++k) if (static_cast<Document *>(tabs.widget(k))->path == QFileInfo(file.path).canonicalFilePath()) { status.setText(tr("A target was opened after preview. Preview again.")); return; } auto bytes = updated.toUtf8(); if (file.original.startsWith("\xef\xbb\xbf")) bytes.prepend("\xef\xbb\xbf"); writes.append({file.path, file.original, bytes, true}); }
        }
        if (!matches || QMessageBox::question(&dialog, tr("Apply Previewed Replacements"), tr("Apply %1 checked replacements? Open editors remain unsaved; closed files are written to disk.").arg(matches)) != QMessageBox::Yes) return;
        for (const auto &e : edits) if (!e.doc || e.doc->source->isReadOnly() || e.doc->source->toPlainText() != e.before) { status.setText(tr("Source changed. Preview again.")); return; }
        QString error; if (!ProjectOperations::applyWrites(writes, error)) { status.setText(error); return; }
        for (const auto &e : edits) { auto cursor = e.doc->source->textCursor(); cursor.beginEditBlock(); cursor.select(QTextCursor::Document); cursor.insertText(e.after); cursor.endEditBlock(); }
        invalidate(); status.setText(tr("Applied %1 replacements. Search again to refresh results.").arg(matches));
    });
    dialog.exec(); if (state) state->cancel->store(true);
}

void Window::pinSearchResults(QTreeWidget *source) {
    if (!source->topLevelItemCount()) return;
    if (!searchResultTabs) {
        searchResultTabs = new QTabWidget; searchResultTabs->setTabsClosable(true);
        auto *panel = dock(tr("Pinned Search Results"), searchResultTabs, Qt::BottomDockWidgetArea); panel->setObjectName("PinnedSearchResults");
        connect(searchResultTabs, &QTabWidget::tabCloseRequested, this, [this](int i) { auto *page = searchResultTabs->widget(i); searchResultTabs->removeTab(i); delete page; });
    }
    if (searchResultTabs->count() >= 10) { problem(tr("Close a pinned result set first (limit 10).")); return; }
    auto *tree = new QTreeWidget; tree->setHeaderLabels({tr("File / line"), tr("Matched text"), tr("Replacement preview")});
    for (int i = 0; i < source->topLevelItemCount(); ++i) tree->addTopLevelItem(source->topLevelItem(i)->clone());
    searchResultTabs->setCurrentIndex(searchResultTabs->addTab(tree, QTime::currentTime().toString("HH:mm:ss")));
    connect(tree, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *row) { const auto path = row->data(0, Qt::UserRole + 3).toString(); if (path.isEmpty()) return; openFile(path); if (current() && current()->path == QFileInfo(path).canonicalFilePath()) navigatePosition(row->data(0, Qt::UserRole + 4).toInt(), row->data(0, Qt::UserRole + 5).toInt()); });
    if (auto *panel = qobject_cast<QDockWidget *>(searchResultTabs->parentWidget())) { panel->show(); panel->raise(); }
}
