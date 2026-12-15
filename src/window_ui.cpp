#include "window.hpp"
#include "stability.hpp"
#include "index_process.hpp"
#include "panel_title_bar.hpp"
#include "toolbar_icons.hpp"
#include <QActionGroup>
#include <QKeySequenceEdit>
#include <QCursor>
#include <QScreen>
#include <QStylePainter>
#include <QPainter>
#include <QStyleOptionToolButton>
#include <QDrag>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QMouseEvent>

#include <QToolButton>
#include <QHBoxLayout>
#include <QStyleHints>
#include <QStyle>
#include <QToolBar>
#include <functional>
#include <memory>
#include <QDialog>
#include <QDialogButtonBox>
#include <QTreeWidget>
#include <QDesktopServices>
#include <QRegularExpression>
#include <QAction>
#include <QSignalBlocker>
#include <QSettings>
#include <QTextCursor>
#include <QUrl>
#include <QDir>
#include <QDockWidget>
#include <QFileDialog>
#include <QFileInfo>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QKeySequence>
#include <QMenuBar>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTabWidget>
#include <QTabBar>
#include <QTextBrowser>
#include <QTimer>
#include <QTreeView>
#include <QVBoxLayout>

QIcon myEdFileIcon(const QString &path) {
    const auto ext = QFileInfo(path).fileName()==".gitignore"?QString("git"):QFileInfo(path).suffix().toLower();
    if (ext.isEmpty()) return {};
    const auto language = Document::detect(path);
    if (language == "Text" && ext != "txt") return {};
    static QHash<QString, QIcon> icons;
    if (const auto found = icons.constFind(ext); found != icons.cend()) return found.value();

    const auto label = ext == "edw" ? QStringLiteral("WS") : ext == "edx" ? QStringLiteral("PR") : ext.toUpper().left(4);
    const auto color = language=="Git Ignore"?QColor("#c34f35"):language == "C/C++" ? QColor("#355b9b")
        : language == "PHP" || language == "Perl" ? QColor("#69479b")
        : language == "Python" ? QColor("#9d6023")
        : ext == "edw" || ext == "edx" ? QColor("#21746a") : QColor("#54627a");
    QIcon icon;
    for (int size : {16, 24, 32, 48, 64}) {
        QPixmap pixmap(size, size);
        pixmap.fill(Qt::transparent);
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(color);
        painter.drawRoundedRect(QRectF(1, 1, size - 2, size - 2), size / 6.0, size / 6.0);
        auto font = painter.font();
        font.setBold(true);
        font.setPixelSize(qMax(6, size * (label.size() > 3 ? 32 : 43) / 100));
        painter.setFont(font);
        painter.setPen(Qt::white);
        painter.drawText(pixmap.rect(), Qt::AlignCenter, label);
        painter.end();
        icon.addPixmap(pixmap);
    }
    icons.insert(ext, icon);
    return icon;
}

QVariant MyEdFileSystemModel::data(const QModelIndex &index, int role) const {
    if (index.isValid() && index.column() == 0 && role == Qt::DecorationRole && !isDir(index)) {
        const auto icon = myEdFileIcon(filePath(index));
        if (!icon.isNull()) return QVariant::fromValue(icon);
    }
    return QFileSystemModel::data(index, role);
}

Window::Window() : outline(this) {
        connect(&indexTimer, &QTimer::timeout, this, [this] { scanWorkspace(); });
        auto *loadTimer=new QTimer(this);loadTimer->setInterval(1000);connect(loadTimer,&QTimer::timeout,this,[this]{if(!indexService||indexService->finished)return;const bool enabled=QSettings().value("index/autoPauseHighCpu",false).toBool();if(!enabled){indexService->loadPause(false);return;}const auto cpu=Stability::systemCpuPercent();indexService->loadPause(Stability::adaptiveIndexPause(cpu,indexService->loadPaused,QSettings().value("index/cpuPauseThreshold",90).toInt()));});loadTimer->start();
        defaultFont = qApp->font();
        defaultPalette = qApp->palette();
        resize(1130, 760);
        setWindowTitle(QStringLiteral("MyEd Native"));
        editorWorkspace = new QSplitter(Qt::Horizontal, this);
        editorWorkspace->setChildrenCollapsible(false);
        editorWorkspace->addWidget(&tabs);
        editorWorkspace->setStretchFactor(0, 1);
        setCentralWidget(editorWorkspace);
        tabs.setTabsClosable(true);
        tabs.setMovable(true);
        tabs.tabBar()->installEventFilter(this);
        tabs.tabBar()->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(tabs.tabBar(), &QWidget::customContextMenuRequested, this, [this](const QPoint &point) {
            const int index = tabs.tabBar()->tabAt(point);
            if (index < 0) return;
            const QPointer<Document> target = static_cast<Document *>(tabs.widget(index));
            QMenu menu(this);
            auto *pin = menu.addAction(tr("Pin Tab"));
            pin->setCheckable(true);
            pin->setChecked(target->property("myedPinnedTab").toBool());
            connect(pin, &QAction::triggered, &menu, [this, target](bool on) {
                if (!target) return;
                target->setProperty("myedPinnedTab", on);
                label(target);
            });
            const auto move = [&](const QString &name, int delta) {
                menu.addAction(name, &menu, [this, target, delta] {
                    const int position = tabs.indexOf(target);
                    if (position < 0) return;
                    tabs.tabBar()->moveTab(position, qBound(0, position + delta, tabs.count() - 1));
                });
            };
            move(tr("Move Tab Left"), -1);
            move(tr("Move Tab Right"), 1);
            menu.addAction(tr("Close Tab"), &menu, [this, target] { closeTab(tabs.indexOf(target)); });
            const auto closeSide = [&](const QString &name, int side) {
                menu.addAction(name, &menu, [this, target, side] {
                    const int position = tabs.indexOf(target);
                    if (position < 0) return;
                    QList<Document *> selected;
                    for (int i = tabs.count() - 1; i >= 0; --i) {
                        auto *doc = static_cast<Document *>(tabs.widget(i));
                        if (doc->property("myedPinnedTab").toBool()) continue;
                        if ((side < 0 && i < position) || (side > 0 && i > position) || side == 0)
                            selected.append(doc);
                    }
                    if (!confirmDocuments(selected)) return;
                    for (auto *doc : selected) closeTab(tabs.indexOf(doc), false);
                });
            };
            closeSide(tr("Close Tabs to Left"), -1);
            closeSide(tr("Close Tabs to Right"), 1);
            closeSide(tr("Close All Unpinned Tabs"), 0);
            menu.exec(tabs.tabBar()->mapToGlobal(point));
        });
        connect(&tabs, &QTabWidget::tabCloseRequested, this, [this](int index) { closeTab(index); });
        connect(&tabs, &QTabWidget::currentChanged, this, [this] {
            scheduleLanguageServer();
            if (pinnedSplit && current() && current() != pinnedSplit && !current()->splitTarget())
                current()->splitCode(Qt::Horizontal, pinnedSplit);

            if(current()) showProperties(current()->path, "File");
            syncConsole();
            updateTitle();
            updateEditorStatus();
            refreshOutline();
            refreshMarkdownContents();
            indexWorkspace();
        });
        tree.setModel(&model);
        model.setReadOnly(true);
        model.setFilter(QDir::AllEntries | QDir::NoDotAndDotDot);
        for (int i = 2; i < model.columnCount(); ++i) tree.hideColumn(i);
        setupExplorerActions();
        connect(&tree, &QTreeView::doubleClicked, this, [this](const QModelIndex &index) {
            if (!model.isDir(index)) openFile(model.filePath(index));
        });
        auto *filePanel = new QWidget(this);
        auto *fileLayout = new QVBoxLayout(filePanel); fileLayout->setContentsMargins(0,0,0,0);
        folderContextLabel = new QLabel(filePanel); folderContextLabel->setWordWrap(true); folderContextLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
        fileLayout->addWidget(folderContextLabel); fileLayout->addWidget(&tree);
        auto *folders = dock(tr("File Explorer"), filePanel, Qt::RightDockWidgetArea);
        folders->setObjectName("Files");
        folderDock = folders;
        auto *projectsDock = dock(tr("Project Explorer"), &projectHierarchy, Qt::RightDockWidgetArea);
        projectsDock->setObjectName("Projects");
        symbols.setHeaderLabels({tr("Name"), tr("Kind")});
        auto *workspaceDock = dock(tr("Workspace Explorer"), &workspaceHierarchy, Qt::RightDockWidgetArea);
        workspaceDock->setObjectName("WorkspaceExplorer");
        setupHierarchy();
        connect(&workspaceView, &QListWidget::itemActivated, this, [this](QListWidgetItem *entry) {
            const auto folder = entry->data(Qt::UserRole + 2).toString();
            if (!folder.isEmpty()) { standaloneFolder = folder; updateContext(); return; }
            const auto project = entry->data(Qt::UserRole + 1);
            if (project.isValid()) { standaloneFolder.clear(); projectsView.setCurrentRow(project.toInt()); updateContext(); }
            else if (!entry->data(Qt::UserRole).toString().isEmpty()) openFile(entry->data(Qt::UserRole).toString());
        });
        auto *taskExplorer = new QWidget(this);
        auto *taskLayout = new QVBoxLayout(taskExplorer);
        taskLayout->setContentsMargins(4, 4, 4, 4);
        auto *addTask = new QPushButton(tr("Add Task…"), taskExplorer);
        auto *runTask = new QPushButton(tr("Run Selected Task"), taskExplorer);
        taskLayout->addWidget(&taskView);
        taskLayout->addWidget(addTask);
        taskLayout->addWidget(runTask);
        auto *taskDock = dock(tr("Task Explorer"), taskExplorer, Qt::BottomDockWidgetArea);
        taskDock->setObjectName("TaskExplorer");
        connect(addTask, &QPushButton::clicked, this, [this] { addNamedTask(); });
        connect(runTask, &QPushButton::clicked, this, [this] { runNamedTask(taskView.currentItem()); });
        connect(&taskView, &QListWidget::itemActivated, this, &Window::runNamedTask);
        auto *symbolsPanel = new QWidget(this);
        auto *symbolsLayout = new QVBoxLayout(symbolsPanel);
        symbolsLayout->setContentsMargins(0, 0, 0, 0);
        symbolsLayout->addWidget(&symbols);
        symbolsLayout->addWidget(&symbolFilter);
        symbolFilter.setPlaceholderText(tr("Filter symbols…"));
        connect(&symbolFilter, &QLineEdit::textChanged, this, [this] { filterSymbols(); });
        auto *symbolsDock = dock(tr("Code Explorer"), symbolsPanel, Qt::LeftDockWidgetArea);
        symbolsDock->setObjectName("CodeExplorer");
        connect(&symbols, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *item) { navigateSymbol(item); });
        outline.symbols = [this](const QJsonArray &result) {
            if (!current()) return;
            current()->symbolRevision = current()->source->document()->revision();
            current()->cachedSymbols = result;
            renderSymbols(result);
        };
        problems.setHeaderLabels({tr("Severity"), tr("Line"), tr("Message")});
        auto *problemsDock = dock(tr("Problems"), &problems, Qt::BottomDockWidgetArea);
        problemsDock->setObjectName("Problems");
        problemsDock->hide();
        connect(&problems, &QTreeWidget::itemActivated, this,
                [this](QTreeWidgetItem *item) { navigateSymbol(item); });
        outline.diagnostics = [this](const QJsonArray &entries) { currentDiagnostics = entries; showDiagnostics(entries); };
        outline.applyEdit = [this](const QJsonObject &edit, std::function<void(bool)> reply) { reply(previewRename({{"result", edit}})); };
        outline.rename = [this](const QJsonObject &response) { previewRename(response); };
        outline.definition = [this](const QJsonValue &result) { displayDefinition(result); };
        outline.completions = [this](quint64 id, const QJsonValue &result) {
            if (id != completionId || !completionEditor || completionGeneration != completionEditor->completionGeneration || !current() ||
                completionEditor != current()->source || completionEditor->textCursor().position() != completionPosition) return;
            const auto items = result.isArray() ? result.toArray() : result.toObject().value("items").toArray();
            QStringList values;
            completionEditor->completionItems.clear();
            static const QRegularExpression identifier(R"(^[\p{L}_][\p{L}\p{N}_]*$)");
            const auto prefix = completionEditor->completionPrefix();
            const int resultLimit = completionLimit(current()->language);
            for (const auto &candidate : items) {
                if (values.size() >= resultLimit) break;
                const auto item = candidate.toObject();
                if (item.value("insertTextFormat").toInt() == 2) continue;
                auto insertion = item.value("textEdit").toObject().value("newText").toString();
                if (insertion.isEmpty()) insertion = item.value("insertText").toString();
                if (insertion.isEmpty()) insertion = item.value("label").toString().trimmed();
                if (insertion.startsWith(prefix, Qt::CaseInsensitive) && identifier.match(insertion).hasMatch() && !completionEditor->completionItems.contains(insertion)) {
                    values.append(insertion);
                    completionEditor->completionItems.insert(insertion, item);
                }
            }
            completionEditor->presentCompletions(values);
        };
        outline.hover = [this](quint64 id, const QJsonValue &contents) {
            if (id == hoverId && hoverEditor && current() && current()->source == hoverEditor)
                hoverEditor->displayHover(hoverPosition, lspText(contents));
        };
        outline.status = [this](const QString &message) { statusBar()->showMessage(message, 8000); };

        connect(&projectsView, &QListWidget::currentRowChanged, this, [this] { standaloneFolder.clear(); updateContext(); });
        terminalDock = dock(tr("Terminal"), &terminal, Qt::BottomDockWidgetArea);
        auto *consoleDock = dock(tr("Task Console"), &console, Qt::BottomDockWidgetArea);
        consoleDock->setObjectName("TaskConsole");
        consoleDock->hide();
        terminalDock->setObjectName("Terminal");
        setCorner(Qt::BottomLeftCorner, Qt::BottomDockWidgetArea);
        setCorner(Qt::BottomRightCorner, Qt::BottomDockWidgetArea);
        splitDockWidget(projectsDock, folders, Qt::Vertical);
        splitDockWidget(problemsDock, terminalDock, Qt::Horizontal);
        problemsDock->show();
        terminalDock->show();
        resizeDocks({symbolsDock, projectsDock}, {220, 220}, Qt::Horizontal);
        resizeDocks({problemsDock, terminalDock}, {220, 760}, Qt::Horizontal);
        resizeDocks({problemsDock}, {220}, Qt::Vertical);

        parametersDock = dock(tr("Parameters"), &parameterHelp, Qt::LeftDockWidgetArea);
        parametersDock->setObjectName("Parameters");
        tabifyDockWidget(symbolsDock, parametersDock);
        parameterHelp.setWordWrap(true);
        parameterHelp.setTextFormat(Qt::PlainText);
        parameterHelp.setAlignment(Qt::AlignTop | Qt::AlignLeading);
        parametersDock->hide();
        outline.signature = [this](quint64 sequence, const QJsonObject &result) {
            if (sequence != signatureId || !signatureEditor || !current() ||
                current()->source != signatureEditor || signatureEditor->textCursor().position() != signaturePosition) return;
            const auto signatures = result.value("signatures").toArray();
            const auto index = result.value("activeSignature").toInt();
            if (index < 0 || index >= signatures.size()) { signatureEditor->hideSignature(); return; }
            const auto signature = signatures.at(index).toObject();
            const auto label = signature.value("label").toString();
            const auto arguments = signature.value("parameters").toArray();
            const auto active = signature.value("activeParameter").toInt(result.value("activeParameter").toInt());
            auto highlighted = label.toHtmlEscaped();
            QString parameterDocs;
            if (active >= 0 && active < arguments.size()) {
                const auto parameter = arguments.at(active).toObject();
                const auto name = parameter.value("label");
                const auto span = name.toArray();
                const auto text = name.toString();
                const int searchStart = qMax(0, int(label.indexOf('(')) + 1);
                const auto start = span.size() == 2 ? span.at(0).toInt(-1) : label.indexOf(text, searchStart);
                const auto end = span.size() == 2 ? span.at(1).toInt(-1) : start + text.size();
                if (start >= 0 && end > start && end <= label.size())
                    highlighted = label.left(start).toHtmlEscaped() + "<b><u>"
                        + label.mid(start, end - start).toHtmlEscaped() + "</u></b>" + label.mid(end).toHtmlEscaped();
                parameterDocs = lspText(parameter.value("documentation"));
            }
            const auto docs = lspText(signature.value("documentation"));
            QString html = "<code>" + highlighted + "</code>";
            for (const auto &part : {parameterDocs, docs})
                if (!part.isEmpty()) html += "<br><br>" + part.left(650).toHtmlEscaped().replace('\n', "<br>");
            signatureEditor->showSignature(html);
            parameterHelp.setText(label + "\n\n" + parameterDocs + "\n" + docs);
        };

        auto *file = menuBar()->addMenu(tr("&File"));
        file->addAction(tr("&New"), QKeySequence::New, this, [this] { addDocument({}, {}); });
        file->addAction(tr("&Open File…"), QKeySequence::Open, this, [this] {
            const auto name = QFileDialog::getOpenFileName(this, tr("Open File"));
            if (!name.isEmpty()) openFile(name);
        });
        file->addAction(tr("&Save"), QKeySequence::Save, this, [this] { if (current()) save(current()->focusedDocument()); });
        file->addAction(tr("Save &As…"), QKeySequence::SaveAs, this, [this] { if (current()) save(current()->focusedDocument(), true); });
        file->addAction(tr("Close Tab"), QKeySequence::Close, this, [this] { closeTab(tabs.currentIndex()); });

        auto *edit = menuBar()->addMenu(tr("&Edit"));
        auto *indentation = edit->addMenu(tr("Indentation"));
        indentation->addAction(tr("Leading tabs to spaces"), this, [this] {
            if (auto *doc = current(); doc && !doc->source->isReadOnly()) doc->source->convertIndentation(true);
        });
        indentation->addAction(tr("Leading spaces to tabs"), this, [this] {
            if (auto *doc = current(); doc && !doc->source->isReadOnly()) doc->source->convertIndentation(false);
        });
        edit->addAction(tr("Undo"), QKeySequence::Undo, this, [this] { if (current()) current()->replay(false); });
        edit->addAction(tr("Redo"), QKeySequence::Redo, this, [this] { if (current()) current()->replay(true); });
        edit->addAction(tr("Find…"), QKeySequence::Find, this, [this] { showFind(); });
        edit->addAction(tr("Find next"), QKeySequence::FindNext, this, [this] { findNext(); });
        edit->addAction(tr("Find previous"), QKeySequence::FindPrevious, this, [this] { findNext(true); });
        edit->addAction(tr("Preferences…"), this, [this] { preferences(); });
        auto *work = menuBar()->addMenu(tr("&Workspace"));
        work->addAction(tr("Open Folder…"), this, [this] {
            const auto path = QFileDialog::getExistingDirectory(this, tr("Open Folder"));
            if (!path.isEmpty()) openFolderContext(path);
        });
        work->addAction(tr("Reindex Project in Background"), this, [this] {
            indexRoot.clear();
            if (indexCancel) indexCancel->store(true);
            indexWorkspace();
        });
        work->addAction(tr("Cancel Project Indexing"), this, [this] { cancelProjectIndex(); });
        closeFolderAction = work->addAction(tr("Close Folder"), this, [this] { closeFolder(); });
        work->addSeparator();
        work->addAction(tr("Create Workspace…"), this, [this] { saveWorkspace(true); });
        work->addAction(tr("Save Workspace"), this, [this] { saveWorkspace(); });
        work->addAction(tr("Edit Workspace Definition"), this, [this] { if (!workspace.isEmpty()) openFile(workspace); });
        work->addAction(tr("Create Project…"), this, [this] { createProject(); });
        work->addAction(tr("Save Project…"), this, [this] { saveProject(); });
        work->addAction(tr("Open Workspace…"), this, [this] {
            const auto path = QFileDialog::getOpenFileName(this, tr("Open Workspace"), {}, tr("MyEd Workspace (*.edw)"));
            if (!path.isEmpty()) loadWorkspace(path);
        });
        work->addAction(tr("Open Project or Workspace in New Window…"), this, [this] {
            const auto path = QFileDialog::getOpenFileName(this, tr("Open in New Window"), activeRoot,
                tr("MyEd projects and workspaces (*.edx *.edw)"));
            if (path.isEmpty()) return;
            auto next = std::make_unique<Window>();
            next->setAttribute(Qt::WA_DeleteOnClose);
            if (QFileInfo(path).suffix().compare("edw", Qt::CaseInsensitive) == 0) {
                if (!next->loadWorkspace(path, false)) { problem(tr("Could not open the workspace.")); return; }
            } else {
                const auto project = readProject(path);
                if (project.root.isEmpty()) { problem(tr("Could not open the project.")); return; }
                next->setProjects({project}, 0);
            }
            next->show();
            next.release();
        });
        closeWorkspaceAction = work->addAction(tr("Close Workspace"), this, [this] { closeWorkspace(); });
        work->addAction(tr("Open Project…"), this, [this] {
            const auto path = QFileDialog::getOpenFileName(this, tr("Open Project"), {}, tr("MyEd Project (*.edx)"));
            if (path.isEmpty()) return;
            auto project = readProject(path);
            if (project.root.isEmpty()) { problem(tr("Invalid project: %1").arg(path)); return; }
            for (int i = 0; i < projects.size(); ++i) {
                if (projects[i].file == project.file) { projectsView.setCurrentRow(i); return; }
            }
            auto next = projects;
            next.append(project);
            setProjects(next, int(next.size()) - 1);
        });
        closeProjectAction = work->addAction(tr("Close Project"), this, [this] { closeProject(); });
        updateContext();

        auto *view = menuBar()->addMenu(tr("&View"));
        view->addAction(folders->toggleViewAction());
        view->addAction(projectsDock->toggleViewAction());
        view->addAction(symbolsDock->toggleViewAction());
        view->addAction(problemsDock->toggleViewAction());
        view->addAction(terminalDock->toggleViewAction());
        auto *layouts = view->addMenu(tr("Layouts"));
        layouts->addAction(tr("Create or save layout…"), this, [this] { saveLayout(); });
        layouts->addAction(tr("Open saved layout…"), this, [this] { openLayout(); });
        layouts->addAction(tr("Restore default layout"), this, [this] { restoreState(defaultLayout, 1); });
        auto *ui = view->addMenu(tr("Interface zoom"));
        ui->addAction(tr("Zoom in"), QKeySequence("Ctrl+Alt++"), this, [this] { zoomUi(1); });
        ui->addAction(tr("Zoom out"), QKeySequence("Ctrl+Alt+-"), this, [this] { zoomUi(-1); });
        ui->addAction(tr("Reset"), QKeySequence("Ctrl+Alt+0"), this, [this] { zoomUi(0); });
        view->addAction(tr("Source"), this, [this] { setMode(true, false); });
        view->addAction(tr("Document Preview"), this, [this] { setMode(false, true); });
        view->addAction(tr("Source + Preview"), this, [this] { setMode(true, true); });
        view->addSeparator();
        auto *direction = view->addMenu(tr("Text direction"));
        direction->addAction(tr("Automatic"), this, [this] { if (current()) current()->source->setDirection(Qt::LayoutDirectionAuto); });
        direction->addAction(tr("Left to right"), this, [this] { if (current()) current()->source->setDirection(Qt::LeftToRight); });
        direction->addAction(tr("Right to left"), this, [this] { if (current()) current()->source->setDirection(Qt::RightToLeft); });
        view->addAction(tr("Increase editor text"), QKeySequence::ZoomIn, this, [this] { if (current()) current()->source->adjustZoom(1); });
        view->addAction(tr("Decrease editor text"), QKeySequence::ZoomOut, this, [this] { if (current()) current()->source->adjustZoom(-1); });
        auto *development = menuBar()->addMenu(tr("&Development"));
        development->addAction(tr("Start language server"), this, [this] { startLanguageServer();  });
        development->addAction(tr("Configure language server command…"), this, [this] { configureServer(); });
        development->addAction(tr("Go to Definition"), QKeySequence("F12"), this, [this] { requestDefinition(); });
        development->addAction(tr("Go to Declaration"), QKeySequence("Ctrl+F12"), this, [this] { requestDefinition(true); });
        development->addAction(tr("Show Problems"), this, [problemsDock] { problemsDock->setVisible(!problemsDock->isVisible()); });
        development->addAction(tr("Stop language server"), this, [this] {
            outline.stop();
            symbols.clear();
            problems.clear();
        });
        auto *gitMenu = menuBar()->addMenu(tr("&Git"));
        gitMenu->addAction(tr("Project Status…"), this, [this] { showGit(); });
        auto *tasks = work->addMenu(tr("Project Tasks"));
        tasks->addAction(tr("Run"), this, [this] { runProjectTask(false); });
        tasks->addAction(tr("Build"), this, [this] { runProjectTask(true); });
        tasks->addAction(tr("Configure Run…"), this, [this] { runProjectTask(false, true); });
        tasks->addAction(tr("Configure Build…"), this, [this] { runProjectTask(true, true); });
        auto *tools = menuBar()->addMenu(tr("&Terminal"));
#ifdef Q_OS_WIN
        tools->addAction(tr("Open in Windows Terminal"), this, [this] {
            const auto executable = QStandardPaths::findExecutable("wt.exe");
            const auto directory = activeRoot.isEmpty() ? QDir::homePath() : activeRoot;
            if (executable.isEmpty() || !QProcess::startDetached(executable, {"new-tab", "--startingDirectory", directory}, directory))
                problem(tr("Windows Terminal could not be started."));
        });
#endif
        tools->addAction(tr("Open Terminal"), QKeySequence("Ctrl+`"), this, [this] { showTerminal(); });
        tools->addAction(tr("Open Task Console"), this, [this, consoleDock] {
            consoleDock->show();
            console.focusInput();
        });
        tools->addAction(tr("Stop Task Command"), this, [this] { console.stop(); });
        tools->addAction(tr("Close Terminal"), this, [this] { terminal.closeAll(); terminalDock->hide(); });
        development->addAction(tr("Rename Symbol…"), QKeySequence(Qt::Key_F2), this, [this] { requestRename(); });
        development->addAction(tr("Find References"), QKeySequence("Shift+F12"), this, [this] { findReferences(); });
        outline.references = [this](const QJsonArray &locations) { showReferences(locations); };
        addEditorMenus(file, edit, view, development, tools);
        addEditingTools(file, edit, view);
        addLayoutTools(file, view);
        addTextOperations(edit);
        auto *help = menuBar()->addMenu(tr("&Help"));
        help->addAction(tr("Project website"), this, [] {
            QDesktopServices::openUrl(QUrl("https://www.salamanetwork.com"));
        });
        help->addAction(tr("Report an issue"), this, [] {
            QDesktopServices::openUrl(QUrl("https://github.com/salamanetwork/MyEd-Native/issues"));
        });
        help->addAction(tr("What's New…"), this, [this] {
            QMessageBox::information(this, tr("What's New in %1").arg(qApp->applicationVersion()),
                tr("Search and preview replacements across the workspace.\n"
                   "Open a project shell in Windows Terminal from the Terminal menu.\n"
                   "The source is organized into editor, language services, workspace, and window modules."));
        });
        help->addSeparator();
        help->addAction(tr("Diagnostics…"), this, [this] {
            QMessageBox::information(this, tr("Diagnostics"),
                tr("MyEd Native %1\nQt %2\nPlatform: %3\nLanguage server: %4\nWorkspace: %5")
                    .arg(qApp->applicationVersion(), QString::fromLatin1(qVersion()), qApp->platformName(),
                        outline.running() ? tr("Running") : tr("Stopped"), activeRoot));
        });
        help->addAction(tr("About MyEd…"), this, [this] { showAbout(); });
        auto *dockMenu = view->addMenu(tr("Panels"));
        auto *panelStrip = new QWidget(this);
        auto *stripLayout = new QHBoxLayout(panelStrip);
        stripLayout->setContentsMargins(0, 0, 0, 0);
        const QList<QDockWidget *> dockPanels{folders, projectsDock, symbolsDock, problemsDock,
                                              terminalDock, consoleDock, parametersDock, workspaceDock, taskDock};
        for (int i = 0; i < dockPanels.size(); ++i) {
            auto *panel = dockPanels.at(i);
            auto *toggle = panel->toggleViewAction();
            toggle->setShortcut(QKeySequence(QString("Alt+Shift+%1").arg(i + 1)));
            dockMenu->addAction(toggle);
            dockMenu->addAction(tr("Collapse %1").arg(panel->windowTitle()), panel, &QWidget::hide);
        }
        auto *restoreMenu = new QToolButton(panelStrip);
        restoreMenu->setText(tr("Show Menu Bar"));
        connect(restoreMenu, &QToolButton::clicked, menuBarToggle, &QAction::trigger);
        connect(menuBarToggle, &QAction::toggled, restoreMenu, [restoreMenu](bool visible) { restoreMenu->setVisible(!visible); });
        restoreMenu->hide();
        stripLayout->addWidget(restoreMenu);
        statusBar()->addWidget(panelStrip);
        statusBar()->addPermanentWidget(&editorStatus);
        addDocument({}, {});
        console.openDiagnostic = [this](const QString &file, int line, int column) {
            const auto path = QFileInfo(QDir(console.directory).absoluteFilePath(file)).canonicalFilePath();
            if (path.isEmpty()) return;
            openFile(path);
            if (current() && current()->path == path) navigatePosition(line - 1, qMax(0, column - 1));
        };
        auto *panels = addToolBar(tr("Editor Toolbar"));
        panels->setObjectName("PanelShortcuts");
        panels->setMovable(true);
        panels->setToolButtonStyle(Qt::ToolButtonIconOnly);
        view->addAction(panels->toggleViewAction());
        auto *toolbarMenu = view->addMenu(tr("Toolbar Appearance"));
        auto *labels = toolbarMenu->addAction(tr("Show icon names"));
        labels->setCheckable(true);
        labels->setChecked(QSettings().value("toolbar/labels", false).toBool());
        connect(labels, &QAction::toggled, panels, [panels](bool enabled) {
            QSettings().setValue("toolbar/labels", enabled);
            panels->setToolButtonStyle(enabled ? Qt::ToolButtonTextBesideIcon : Qt::ToolButtonIconOnly);
        });
        panels->setToolButtonStyle(labels->isChecked() ? Qt::ToolButtonTextBesideIcon : Qt::ToolButtonIconOnly);
        auto *sizes = new QActionGroup(toolbarMenu);
        const int iconSize = QSettings().value("toolbar/iconSize", 18).toInt();
        panels->setIconSize(QSize(iconSize, iconSize));
        for (const auto &[label, size] : QList<QPair<QString, int>>{{tr("Compact"), 18}, {tr("Large"), 24}, {tr("X-Large"), 32}}) {
            auto *action = toolbarMenu->addAction(label);
            sizes->addAction(action);
            action->setCheckable(true);
            action->setChecked(size == iconSize);
            connect(action, &QAction::triggered, panels, [panels, size] {
                panels->setIconSize(QSize(size, size));
                QSettings().setValue("toolbar/iconSize", size);
            });
        }
        const auto addTool = [panels, this](ToolGlyph glyph, const QString &label, auto action) {
            auto *tool = panels->addAction(toolbarIcon(glyph, palette().color(QPalette::WindowText)), label, this, action);
            connect(qApp, &QApplication::paletteChanged, tool, [tool, glyph](const QPalette &colors) {
                tool->setIcon(toolbarIcon(glyph, colors.color(QPalette::WindowText)));
            });
            tool->setToolTip(label);
        };
        addTool(ToolGlyph::New, tr("New file"), [this] { newWorkspaceFile(); });
        addTool(ToolGlyph::Open, tr("Open file"), [this] {
            const auto path = QFileDialog::getOpenFileName(this, tr("Open File"), activeRoot);
            if (!path.isEmpty()) openFile(path);
        });
        addTool(ToolGlyph::Save, tr("Save"), [this] {
            if (current()) save(current()->focusedDocument());
        });
        panels->addSeparator();
        addTool(ToolGlyph::Undo, tr("Undo"), [this] { if (current()) current()->replay(false); });
        addTool(ToolGlyph::Redo, tr("Redo"), [this] { if (current()) current()->replay(true); });
        addTool(ToolGlyph::Search, tr("Search workspace"), [this] { quickOpen(false, {}, true); });
        addTool(ToolGlyph::Compare, tr("Compare with last saved"), [this] { compareDocument("saved"); });
        panels->addSeparator();
        addTool(ToolGlyph::Settings, tr("Preferences"), [this] { preferences(); });
        addTool(ToolGlyph::Tree, tr("Code Explorer"), [this, symbolsDock] {
            symbolsDock->setVisible(!symbolsDock->isVisible());
            if (symbolsDock->isVisible()) symbolsDock->raise();
            if (!outline.running()) statusBar()->showMessage(
                tr("Open a saved source file and select Development > Start language server."), 7000);
        });
        addTool(ToolGlyph::Warning, tr("Problems"), [problemsDock] {
            problemsDock->setVisible(!problemsDock->isVisible());
            if (problemsDock->isVisible()) problemsDock->raise();
        });
        addTool(ToolGlyph::Terminal, tr("Terminal"), [this] { showTerminal(); });
        auto *searchSpacer = new QWidget(panels);
        searchSpacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        panels->addWidget(searchSpacer);
        auto *search = new QLineEdit(panels);
        search->setPlaceholderText(tr("Search files and text…"));
        search->setAccessibleName(tr("Search files and text in workspace"));
        search->setMinimumWidth(500);
        search->setMaximumWidth(740);
        search->setMinimumHeight(30);
        search->setClearButtonEnabled(true);
        const auto launchSearch = [this, search] {
            quickOpen(false, search->text(), true);
        };
        connect(search, &QLineEdit::returnPressed, this, launchSearch);
        auto *searchButton = search->addAction(style()->standardIcon(QStyle::SP_FileDialogContentsView),
                                                QLineEdit::LeadingPosition);
        searchButton->setToolTip(tr("Search workspace"));
        connect(searchButton, &QAction::triggered, this, launchSearch);
        panels->addWidget(search);
        const auto resetPanels = [this, symbolsDock, problemsDock] {
            restoreState(defaultLayout, 1);
            symbolsDock->show();
            problemsDock->show();
            terminalDock->show();
        };
        auto *hoverPanels = dockMenu->addAction(tr("Preview Sidebar Panels on Hover"));
        hoverPanels->setCheckable(true);
        hoverPanels->setChecked(QSettings().value("panels/hover", true).toBool());
        connect(hoverPanels, &QAction::toggled, this, [](bool on) { QSettings().setValue("panels/hover", on); });
        dockMenu->addAction(tr("Auto Hide Delay…"), this, [this] {
            bool accepted = false;
            const int delay = QInputDialog::getInt(this, tr("Auto Hide Delay"), tr("Milliseconds before hiding"),
                QSettings().value("panels/hideDelay", 360).toInt(), 90, 3000, 30, &accepted);
            if (accepted) QSettings().setValue("panels/hideDelay", delay);
        });
        auto *lockLayout = dockMenu->addAction(tr("Lock Panel Layout"));
        lockLayout->setCheckable(true);
        const auto lockPanels = [this](bool locked) {
            for (auto *panel : findChildren<QDockWidget *>()) {
                panel->setFeatures(locked ? QDockWidget::DockWidgetClosable :
                    QDockWidget::DockWidgetClosable | QDockWidget::DockWidgetMovable | QDockWidget::DockWidgetFloatable);
            }
            QSettings().setValue("panels/layoutLocked", locked);
        };
        lockLayout->setChecked(QSettings().value("panels/layoutLocked", false).toBool());
        lockPanels(lockLayout->isChecked());
        connect(lockLayout, &QAction::toggled, this, lockPanels);
        dockMenu->addAction(tr("Reset Panels"), this, [this, dockPanels] {
            for (auto *panel : dockPanels)
                if (auto *reset = panel->findChild<QAction *>("MyEdResetPanel")) reset->trigger();
            restoreState(defaultLayout, 1);
        });
        const auto revealFile = [this] {
            if (!current() || current()->path.isEmpty()) return;
            const auto index = model.index(current()->path);
            if (!index.isValid()) return;
            tree.setCurrentIndex(index);
            tree.scrollTo(index);
        };
        dockMenu->addAction(tr("Reveal Current File in Project"), this, [folders, revealFile] {
            folders->show();
            folders->raise();
            revealFile();
        });
        auto *trackFile = dockMenu->addAction(tr("Track Current File in Project"));
        trackFile->setCheckable(true);
        trackFile->setChecked(QSettings().value("panels/trackFile", false).toBool());
        connect(trackFile, &QAction::toggled, this, [revealFile](bool on) {
            QSettings().setValue("panels/trackFile", on);
            if (on) revealFile();
        });
        connect(&tabs, &QTabWidget::currentChanged, this, [trackFile, revealFile] {
            if (trackFile->isChecked()) revealFile();
        });
        view->addAction(tr("Search Open Tabs…"), QKeySequence("Ctrl+Alt+O"), this, [this] {
            QDialog dialog(this);
            dialog.setWindowTitle(tr("Open Tabs"));
            dialog.resize(600, 380);
            auto *layout = new QVBoxLayout(&dialog);
            auto *search = new QLineEdit(&dialog);
            search->setPlaceholderText(tr("Filter open tabs…"));
            layout->addWidget(search);
            auto *files = new QListWidget(&dialog);
            for (int i = 0; i < tabs.count(); ++i) {
                auto *doc = static_cast<Document *>(tabs.widget(i));
                auto *entry = new QListWidgetItem(doc->path.isEmpty() ? tabs.tabText(i) : doc->path, files);
                entry->setData(Qt::UserRole, i);
            }
            layout->addWidget(files);
            const auto filter = [files, search] {
                QListWidgetItem *first = nullptr;
                for (int i = 0; i < files->count(); ++i) {
                    auto *entry = files->item(i);
                    entry->setHidden(!entry->text().contains(search->text(), Qt::CaseInsensitive));
                    if (!first && !entry->isHidden()) first = entry;
                }
                files->setCurrentItem(first);
            };
            connect(search, &QLineEdit::textChanged, &dialog, filter);
            const auto activate = [this, files, &dialog] {
                if (!files->currentItem()) return;
                tabs.setCurrentIndex(files->currentItem()->data(Qt::UserRole).toInt());
                dialog.accept();
            };
            connect(search, &QLineEdit::returnPressed, &dialog, activate);
            connect(files, &QListWidget::itemActivated, &dialog, activate);
            filter();
            dialog.exec();
        });
        auto *focusMode = view->addAction(tr("Focus Mode"));
        focusMode->setCheckable(true);
        auto beforeFocus = std::make_shared<QByteArray>();
        connect(focusMode, &QAction::toggled, this, [this, dockPanels, panels, panelStrip, beforeFocus](bool enabled) {
            if (enabled) {
                *beforeFocus = saveState(1);
                for (auto *panel : dockPanels) panel->hide();
                panels->hide();
                panelStrip->hide();
                for (auto *rail : findChildren<QToolBar *>())
                    if (rail->objectName().startsWith("MyEdPanelRail")) rail->hide();
            } else {
                restoreState(*beforeFocus, 1);
                panelStrip->show();
                for (auto *rail : findChildren<QToolBar *>())
                    if (rail->objectName().startsWith("MyEdPanelRail")) rail->show();
            }
            if (current()) current()->focusedEditor()->setFocus();
        });
        auto *whitespace = view->addAction(tr("Show Whitespace"));
        whitespace->setCheckable(true);
        const auto refreshWhitespace = [this, whitespace] {
            if (!current()) return;
            auto *document = current()->focusedDocument()->source->document();
            auto options = document->defaultTextOption();
            options.setFlags(options.flags().setFlag(QTextOption::ShowTabsAndSpaces, whitespace->isChecked()));
            document->setDefaultTextOption(options);
        };
        connect(whitespace, &QAction::toggled, this, refreshWhitespace);
        connect(&tabs, &QTabWidget::currentChanged, this, refreshWhitespace);
        view->addAction(tr("Show development panels"), this, resetPanels);
        refineUserExperience();
        configureShortcuts(false);
        for (auto *panel : dockPanels) panel->hide();
        folders->show();
        symbolsDock->show();
        defaultLayout = saveState(1);
        applyStyle();
        applyAppearance();
        connect(qApp->styleHints(), &QStyleHints::colorSchemeChanged, this, [this] {
            if (QSettings().value("preferences/theme", "System").toString() == "System") applyAppearance();
        });
    }

void Window::selectSyntax(const QString &language) {
        if (auto *doc = current()) {
            doc->setLanguage(language);
            applyLanguageAppearance(doc);
            if (!doc->canPreview()) setMode(true, false);
            else if (!doc->preview->isHidden()) doc->refresh();
            updateEditorStatus();
            refreshOutline();
        }
    }

void Window::importSyntax() {
        const auto path = QFileDialog::getOpenFileName(this, tr("Import Syntax Definition"), {}, tr("Syntax JSON (*.json)"));
        if (path.isEmpty()) return;
        const auto object = readSyntaxFile(path);
        SyntaxDefinition definition;
        if (!parseSyntaxDefinition(object, definition)) {
            problem(tr("Invalid syntax definition. Check schemaVersion, id, name, extensions, and comment delimiters."));
            return;
        }
        const auto directory = syntaxDirectory();
        if (!QDir().mkpath(directory.absolutePath())) { problem(tr("Cannot create the syntax directory.")); return; }
        const auto filename = directory.filePath(definition.id + ".json");
        if (QFileInfo::exists(filename) && QMessageBox::question(this, tr("Replace syntax definition"),
            tr("Replace the installed definition for %1?").arg(definition.id)) != QMessageBox::Yes) return;
        QSaveFile output(filename);
        const auto bytes = QJsonDocument(object).toJson();
        if (!output.open(QIODevice::WriteOnly) || output.write(bytes) != bytes.size() || !output.commit()) {
            problem(output.errorString());
            return;
        }
        loadSyntaxDefinitions();
        if (current() && Document::detect(current()->path) == definition.name) selectSyntax(definition.name);
    }

void Window::transformSelection(const std::function<QString(QString)> &transform) {
        if (!current() || current()->focusedEditor()->isReadOnly()) return;
        auto cursor = current()->focusedEditor()->textCursor();
        if (!cursor.hasSelection()) return;
        auto selected = cursor.selectedText();
        selected.replace(QChar::ParagraphSeparator, '\n');
        const int start = cursor.selectionStart();
        cursor.insertText(transform(selected));
        cursor.setPosition(start, QTextCursor::KeepAnchor);
        current()->focusedEditor()->setTextCursor(cursor);
    }

void Window::addEditorMenus(QMenu *file, QMenu *edit, QMenu *view, QMenu *lsp, QMenu *terminalMenu) {
    auto *split = view->addMenu(tr("Split Editor"));
    split->addAction(tr("Side by side"), this, [this] { if (current()) current()->splitCode(Qt::Horizontal); });
    split->addAction(tr("Above and below"), this, [this] { if (current()) current()->splitCode(Qt::Vertical); });
    split->addAction(tr("Open another file in split…"), this, [this] { splitWithFile(); });
    split->addAction(tr("Pin split file"), this, [this] {
        if (current() && current()->splitTarget() && current()->splitTarget() != current()) {
            pinnedSplit = current()->splitTarget();
            statusBar()->showMessage(tr("Pinned %1 in new split views.").arg(QFileInfo(pinnedSplit->path).fileName()), 4000);
        }
    });
    split->addAction(tr("Unpin split file"), this, [this] { pinnedSplit.clear(); });
    split->addAction(tr("Close split"), this, [this] { if (current()) current()->closeCodeSplit(); });
    auto *compare = file->addMenu(tr("Compare"));
    compare->addAction(tr("With last saved"), this, [this] { compareDocument("saved"); });
    compare->addAction(tr("With Git HEAD"), this, [this] { compareDocument("head"); });
    compare->addAction(tr("With Git commit…"), this, [this] { compareDocument("commit"); });
    compare->addAction(tr("With another file…"), this, [this] { compareDocument("file"); });
    file->addAction(tr("New Workspace File…"), this, [this] { newWorkspaceFile(); });
    auto *palette = new QAction(tr("Command Palette…"), this);
    connect(palette, &QAction::triggered, this, [this] { quickOpen(true); });
    palette->setShortcuts({QKeySequence("Ctrl+Shift+B"), QKeySequence("Ctrl+Shift+P")});

    auto *corner = new QWidget(&tabs);
    auto *buttons = new QHBoxLayout(corner);
    buttons->setContentsMargins(2, 0, 2, 0);
    auto *commands = new QToolButton(corner);
    commands->setIcon(toolbarIcon(ToolGlyph::Search, this->palette().color(QPalette::WindowText)));
    connect(commands, &QToolButton::clicked, palette, &QAction::trigger);
    commands->setToolTip(tr("Command Palette (Ctrl+Shift+B)"));
    commands->setToolButtonStyle(Qt::ToolButtonIconOnly);
    buttons->addWidget(commands);
    auto *splitButton = new QToolButton(corner);
    splitButton->setIcon(style()->standardIcon(QStyle::SP_FileDialogDetailedView));
    splitButton->setToolTip(tr("Split Editor"));
    splitButton->setMenu(split);
    splitButton->setPopupMode(QToolButton::InstantPopup);
    buttons->addWidget(splitButton);
    tabs.setCornerWidget(corner, Qt::TopRightCorner);


        file->addAction(tr("Save All"), QKeySequence("Ctrl+Alt+S"), this, [this] {
            for (int i = 0; i < tabs.count(); ++i) {
                auto *doc = static_cast<Document *>(tabs.widget(i));
                if (doc->isDirty() && !save(doc)) break;
            }
        });
        file->addAction(tr("Save As All…"), QKeySequence("Ctrl+Alt+Shift+S"), this, [this] {
            QDialog dialog(this);
            dialog.setWindowTitle(tr("Save As All"));
            auto *layout = new QVBoxLayout(&dialog);
            auto *files = new QListWidget(&dialog);
            for (int i = 0; i < tabs.count(); ++i) {
                auto *entry = new QListWidgetItem(tabs.tabText(i), files);
                entry->setCheckState(Qt::Checked);
            }
            layout->addWidget(files);
            auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
            layout->addWidget(buttons);
            connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
            connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
            if (dialog.exec() != QDialog::Accepted) return;
            for (int i = 0; i < files->count(); ++i)
                if (files->item(i)->checkState() == Qt::Checked &&
                    !save(static_cast<Document *>(tabs.widget(i)), true)) break;
        });
        file->addAction(tr("Reopen Closed Tab"), QKeySequence("Ctrl+Shift+T"), this, [this] {
            while (!closedTabs.isEmpty()) {
                const auto [path, position] = closedTabs.takeLast();
                if (!QFileInfo(path).isFile()) continue;
                openFile(path);
                if (current() && current()->path == path) {
                    auto cursor = current()->source->textCursor();
                    cursor.setPosition(qBound(0, position, cursor.document()->characterCount() - 1));
                    current()->source->setTextCursor(cursor);
                }
                break;
            }
        });
        file->addAction(tr("Restore Last Session"), this, [this] { restoreSession(true); });
        file->addAction(tr("Save Named Session…"), this, [this] { namedSession(true); });
        file->addAction(tr("Open Named Session…"), this, [this] { namedSession(false); });
        file->addAction(tr("Document History…"), this, [this] {
            if (current()) QMessageBox::information(this, tr("Document History"),
                current()->focusedDocument()->trail.join('\n'));
        });
        auto *pinTab = file->addAction(tr("Pin Current Tab"));
        pinTab->setCheckable(true);
        connect(file, &QMenu::aboutToShow, this, [this, pinTab] {
            const QSignalBlocker blocker(pinTab);
            pinTab->setEnabled(current());
            pinTab->setChecked(current() && current()->property("myedPinnedTab").toBool());
        });
        connect(pinTab, &QAction::toggled, this, [this](bool pinned) {
            if (!current()) return;
            current()->setProperty("myedPinnedTab", pinned);
            if (pinned) tabs.tabBar()->moveTab(tabs.currentIndex(), 0);
            label(current());
        });
        file->addAction(tr("Close Other Tabs"), this, [this] { closeTabs(true); });
        file->addAction(tr("Close All Tabs"), this, [this] { closeTabs(false); });
        file->addAction(tr("Quit"), QKeySequence::Quit, this, &QWidget::close);
        edit->addAction(tr("Find / Replace in Workspace…"), QKeySequence("Ctrl+Shift+F"),
        this, [this] { showProjectSearch(); });
    edit->addSeparator();
        edit->addAction(tr("Cut"), this, [this] { if (current()) current()->source->cut(); });
        edit->addAction(tr("Copy"), this, [this] { if (current()) current()->source->copy(); });
        edit->addAction(tr("Paste"), this, [this] { if (current()) current()->source->paste(); });
        auto *selection = new QMenu(tr("&Selection"), this);
        menuBar()->insertMenu(view->menuAction(), selection);
        selection->addAction(tr("Select All"), this, [this] { if (current()) current()->source->selectAll(); });
        selection->addAction(tr("Deselect"), this, [this] {
            if (!current()) return;
            auto cursor = current()->source->textCursor();
            cursor.clearSelection();
            current()->source->setTextCursor(cursor);
        });
        auto *capitalization = selection->addMenu(tr("Capitalization"));
        capitalization->addAction(tr("Uppercase"), this, [this] { transformSelection([](QString text) { return text.toUpper(); }); });
        capitalization->addAction(tr("Lowercase"), this, [this] { transformSelection([](QString text) { return text.toLower(); }); });
        selection->addAction(tr("Join Lines"), this, [this] {
            transformSelection([](QString text) { return text.replace(QRegularExpression(R"([ \t]*\n[ \t]*)"), " "); });
        });
        if (const auto actions = edit->actions(); !actions.isEmpty() && actions.first()->menu())
            selection->addAction(actions.first());
        auto *map = view->addAction(tr("Code Minimap"));
        map->setCheckable(true);
        map->setChecked(QSettings().value("editor/minimap", false).toBool());
        connect(map, &QAction::toggled, this, [this](bool enabled) {
            QSettings().setValue("editor/minimap", enabled);
            for (int i = 0; i < tabs.count(); ++i)
                static_cast<Document *>(tabs.widget(i))->source->setMinimapVisible(enabled);
        });
        auto *go = new QMenu(tr("&Go"), this);
        menuBar()->insertMenu(lsp->menuAction(), go);
        go->addAction(palette);
        const auto bookmarksKey = [this] {
            if (!current() || current()->focusedDocument()->path.isEmpty()) return QString();
            return QStringLiteral("bookmarks/%1")
                .arg(QString::fromLatin1(current()->focusedDocument()->path.toUtf8().toHex()));
        };
        go->addAction(tr("Toggle Bookmark"), this, [this, bookmarksKey] {
            const auto key = bookmarksKey();
            if (key.isEmpty()) return;
            const int line = current()->focusedEditor()->textCursor().blockNumber() + 1;
            QSettings settings;
            auto lines = settings.value(key).toStringList();
            if (!lines.removeOne(QString::number(line))) lines.append(QString::number(line));
            settings.setValue(key, lines);
            statusBar()->showMessage(tr("Bookmark updated at line %1.").arg(line), 3000);
        });
        go->addAction(tr("Go to Bookmark…"), this, [this, bookmarksKey] {
            const auto key = bookmarksKey();
            if (key.isEmpty()) return;
            const auto lines = QSettings().value(key).toStringList();
            if (lines.isEmpty()) { statusBar()->showMessage(tr("This file has no bookmarks."), 3000); return; }
            bool selected = false;
            const auto line = QInputDialog::getItem(this, tr("Bookmarks"), tr("Line"), lines, 0, false, &selected);
            if (selected) navigatePosition(line.toInt() - 1, 0);
        });

        go->addAction(tr("Quick Open…"), QKeySequence("Ctrl+P"), this, [this] { quickOpen(); });
        go->addAction(tr("Go to Line…"), QKeySequence("Ctrl+G"), this, [this] {
            auto *doc = current();
            if (!doc) return;
            bool accepted = false;
            const int line = QInputDialog::getInt(this, tr("Go to Line"), tr("Line number"),
                doc->source->textCursor().blockNumber() + 1, 1, doc->source->blockCount(), 1, &accepted);
            if (accepted) {
                doc->source->setTextCursor(QTextCursor(doc->source->document()->findBlockByNumber(line - 1)));
                doc->source->centerCursor();
            }
        });
        go->addAction(tr("Next Tab"), QKeySequence("Alt+Right"), this, [this] {
            if (tabs.count()) tabs.setCurrentIndex((tabs.currentIndex() + 1) % tabs.count());
        });
        go->addAction(tr("Previous Tab"), QKeySequence("Alt+Left"), this, [this] {
            if (tabs.count()) tabs.setCurrentIndex((tabs.currentIndex() + tabs.count() - 1) % tabs.count());
        });
        lsp->setTitle(tr("&LSP Client"));
        auto *autoServer = lsp->addAction(tr("Auto-start language servers"));
        autoServer->setCheckable(true);
        autoServer->setChecked(QSettings().value("lsp/autoStart", true).toBool());
        connect(autoServer, &QAction::toggled, this, [this](bool enabled) {
            QSettings().setValue("lsp/autoStart", enabled);
            if (enabled) scheduleLanguageServer();
        });
        lsp->addAction(tr("Open Language Server Log"), this, [this] {
            const auto path = OutlineClient::logPath();
            if (QFileInfo(path).isFile()) openFile(path);
            else statusBar()->showMessage(tr("No language server log has been created yet."), 4000);
        });
        lsp->addAction(tr("Restart language server"), this, [this] { outline.stop(); startLanguageServer(); });
        lsp->addAction(tr("Running Language Servers…"), this, [this] { showServerDashboard(); });
        lsp->addAction(tr("Stop All Language Servers"), this, [this] { outline.stopAll(); });
        lsp->addAction(tr("Signature Help"), QKeySequence("Ctrl+Shift+Space"), this, [this] { requestSignature(true); });
        view->addAction(tr("Full Screen"), QKeySequence("F11"), this, [this] {
            if (isFullScreen()) showNormal(); else showFullScreen();
        });
        auto *wrap = view->addAction(tr("Wrap Long Lines"));
        wrap->setCheckable(true);
        connect(view, &QMenu::aboutToShow, this, [this, wrap] {
            const QSignalBlocker blocker(wrap);
            wrap->setChecked(current() && current()->source->lineWrapMode() != QPlainTextEdit::NoWrap);
        });
        connect(wrap, &QAction::toggled, this, [this](bool enabled) {
            if (current()) current()->source->setLineWrapMode(enabled ? QPlainTextEdit::WidgetWidth : QPlainTextEdit::NoWrap);
        });
        auto *tools = menuBar()->addMenu(tr("&Tools"));
        addContentTools(file, edit, tools);
        addProjectTools(file, tools);
        addDocumentTools(file, view, tools);
        addTaskTools(tools);
        addExtensionTools(tools);
        addInsightTools(go, view, lsp, tools);
        addRecoveryTools(file, tools);
        addDebugTools(tools);
        addTestTools(tools);
        addTaskFlowTools(tools);
        addWorkspaceTools(tools);
        gitMarkerTimer.setInterval(1000); connect(&gitMarkerTimer, &QTimer::timeout, this, [this] { refreshGitMarkers(); }); gitMarkerTimer.start();
        auto *syntax = tools->addMenu(tr("Syntax Highlighting"));
        connect(syntax, &QMenu::aboutToShow, this, [this, syntax] {
            syntax->clear();
            syntax->addAction(tr("Detect from File Name"), this, [this] {
                if (current()) selectSyntax(Document::detect(current()->path));
            });
            QStringList languages{"Text", "Markdown", "JSON", "XML", "C/C++", "Python", "Perl", "PHP"};
            for (const auto &definition : additionalBuiltInSyntax()) languages.append(definition.name);
            languages.append(syntaxDefinitions().keys());
            for (const auto &language : languages) {
                auto *action = syntax->addAction(language, this, [this, language] { selectSyntax(language); });
                action->setCheckable(true);
                action->setChecked(current() && current()->language == language);
            }
            syntax->addSeparator();
            syntax->addAction(tr("Import Syntax Definition…"), this, [this] { importSyntax(); });
        });
        auto *eol = tools->addMenu(tr("End of Line"));
        for (const auto &ending : QList<QPair<QString, QByteArray>>{{"LF", "\n"}, {"CRLF", "\r\n"}, {"CR", "\r"}}) {
            eol->addAction(ending.first, this, [this, ending] {
                if (auto *doc = current(); doc && !doc->source->isReadOnly() && doc->lineEnding != ending.second) {
                    doc->lineEnding = ending.second;
                    label(doc);
                    checkpoint(doc);
                    updateEditorStatus();
                }
            });
        }
        auto *bom = tools->addAction(tr("Unicode Byte Order Mark"));
        bom->setCheckable(true);
        connect(tools, &QMenu::aboutToShow, this, [this, bom] {
            const QSignalBlocker blocker(bom);
            bom->setChecked(current() && current()->utf8Bom);
            bom->setEnabled(current() && !current()->source->isReadOnly());
        });
        connect(bom, &QAction::toggled, this, [this](bool enabled) {
            if (!current()) return;
            current()->utf8Bom = enabled;
            label(current());
            checkpoint(current());
            updateEditorStatus();
        });
        auto *settings = menuBar()->addMenu(tr("&Settings"));
        addNextBatchTools(settings,tools);
        settings->addAction(tr("Preferences…"), this, [this] { preferences(); });
        settings->addAction(tr("Keyboard Shortcuts…"), this, [this] { configureShortcuts(true); });
        menuBarToggle = settings->addAction(tr("Show Menu Bar"));
        menuBarToggle->setCheckable(true);
        menuBarToggle->setChecked(true);
        menuBarToggle->setShortcut(QKeySequence("Ctrl+M"));
        addAction(menuBarToggle);
        connect(menuBarToggle, &QAction::toggled, menuBar(), &QWidget::setVisible);
        auto *theme = settings->addMenu(tr("Color Scheme"));
        for (const auto &value : QStringList{"System", "Light", "Dark"}) {
            theme->addAction(value == "System" ? tr("Follow System") : value, this, [this, value] {
                QSettings().setValue("preferences/theme", value);
                applyAppearance();
            });
        }
        terminalMenu->addAction(tr("Show or Focus Terminal"), QKeySequence("F4"), this, [this] { showTerminal(); });
    }

void Window::problem(const QString &message) { QMessageBox::warning(this, tr("MyEd Native"), message); }

void Window::showAbout() {
        QDialog dialog(this);
        dialog.setWindowTitle(tr("About MyEd Native"));
        dialog.resize(490, 270);
        auto *layout = new QVBoxLayout(&dialog);
        auto *pages = new QTabWidget(&dialog);
        layout->addWidget(pages);
        const auto addPage = [pages](const QString &title, const QString &html) {
            auto *page = new QTextBrowser(pages);
            page->setOpenExternalLinks(true);
            page->setHtml(html);
            pages->addTab(page, title);
        };
        addPage(tr("About"), tr("<h2>MyEd Native %1</h2>"
            "<p>Open-source code and Markdown editor</p>"
            "<p>Copyright © 2026 Ahmed Salama</p>"
            "<p><a href='https://www.salamanetwork.com'>www.salamanetwork.com</a><br>"
            "<a href='https://github.com/salamanetwork/MyEd-Native'>MyEd Native on GitHub</a></p>")
            .arg(QCoreApplication::applicationVersion().toHtmlEscaped()));
        addPage(tr("Technology"), tr("<h3>Technology</h3><ul>"
            "<li>C++20 and Qt Widgets (Qt %1)</li>"
            "<li>Qt GUI PDF writer and Qt Print Support</li>"
            "<li>MyEd extension API v1 over JSON-lines and QProcess</li>"
            "<li>Windows ConPTY and libvterm 0.3.3 (MIT) for integrated shell sessions</li>"
            "<li>Debug Adapter Protocol; adapters installed separately</li>"
            "<li>Language Server Protocol for code navigation and completion</li>"
            "<li>CMake, GitHub Actions and Inno Setup</li>"
            "<li>Fira Code font, SIL Open Font License</li></ul>").arg(QString::fromLatin1(qVersion())));
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
        connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        layout->addWidget(buttons);
        dialog.exec();
    }

namespace {
class SidebarTab final : public QToolButton {
public:
    explicit SidebarTab(QWidget *parent) : QToolButton(parent) { setAcceptDrops(true); }
    QSize sizeHint() const override { return vertical ? QToolButton::sizeHint().transposed() : QToolButton::sizeHint(); }
    QSize minimumSizeHint() const override { return sizeHint(); }
    bool left = true, vertical = true;
    std::function<void()> entered, tearOff;
    std::function<void(SidebarTab *, int)> receive;
protected:
    void mousePressEvent(QMouseEvent *event) override {
        if (event->button() == Qt::LeftButton) dragOrigin = event->position().toPoint();
        QToolButton::mousePressEvent(event);
    }
    void mouseMoveEvent(QMouseEvent *event) override {
        if (!(event->buttons() & Qt::LeftButton) ||
            (event->position().toPoint() - dragOrigin).manhattanLength() < QApplication::startDragDistance()) {
            QToolButton::mouseMoveEvent(event);
            return;
        }
        setDown(false);
        auto *drag = new QDrag(this);
        auto *mime = new QMimeData;
        mime->setData("application/x-myed-sidebar-tab", {});
        drag->setMimeData(mime);
        const auto action = drag->exec(Qt::MoveAction);
        if (action == Qt::IgnoreAction && tearOff && !window()->frameGeometry().contains(QCursor::pos())) tearOff();
        drag->deleteLater();
    }
    void dragEnterEvent(QDragEnterEvent *event) override {
        if (canMove(event->source(), event->mimeData())) event->acceptProposedAction();
    }
    void dropEvent(QDropEvent *event) override {
        if (!canMove(event->source(), event->mimeData())) return;
        auto *source = static_cast<SidebarTab *>(event->source());
        auto *layout = static_cast<QBoxLayout *>(parentWidget()->layout());
        const int target = layout->indexOf(this);
        if (receive) receive(source, target);
        event->acceptProposedAction();
    }
    void enterEvent(QEnterEvent *event) override {
        QToolButton::enterEvent(event);
        if (entered) entered();
    }
    void paintEvent(QPaintEvent *event) override {
        if (!vertical) { QToolButton::paintEvent(event); return; }
        QStyleOptionToolButton option;
        initStyleOption(&option);
        option.rect = QRect(0, 0, height(), width());
        QStylePainter painter(this);
        painter.translate(left ? 0 : width(), left ? height() : 0);
        painter.rotate(left ? -90 : 90);
        painter.drawComplexControl(QStyle::CC_ToolButton, option);
    }
private:
    QPoint dragOrigin;
    bool canMove(QObject *source, const QMimeData *mime) const {
        auto *tab = dynamic_cast<SidebarTab *>(source);
        return tab && tab != this && tab->window() == window() &&
               mime->hasFormat("application/x-myed-sidebar-tab");
    }

};
}

QDockWidget *Window::dock(const QString &title, QWidget *content, Qt::DockWidgetArea area) {
    auto *panel = new QDockWidget(title, this);
    panel->setWidget(content);
    addDockWidget(area, panel);

    const auto button = [](QWidget *parent, const QString &text, const QString &tip) {
        auto *tool = new QToolButton(parent);
        tool->setText(text);
        tool->setToolTip(tip);
        tool->setAccessibleName(tip);
        tool->setAutoRaise(true);
        return tool;
    };
    QWidget *bar = new PanelTitleBar(panel);
    auto *row = new QHBoxLayout(bar);
    row->setContentsMargins(6, 0, 2, 0);
    row->addWidget(new QLabel(title, bar), 1);
    auto *pin = button(bar, QStringLiteral("−"), tr("Auto Hide"));
    pin->setObjectName("MyEdPanelPin");
    auto *floating = button(bar, QStringLiteral("↗"), tr("Toggle Floating"));
    floating->setObjectName("MyEdPanelFloat");
    auto *dismiss = button(bar, QStringLiteral("×"), tr("Close Panel"));
    dismiss->setObjectName("MyEdPanelClose");
    row->addWidget(pin);
    row->addWidget(floating);
    row->addWidget(dismiss);
    panel->setTitleBarWidget(bar);

    panel->setAllowedAreas(Qt::AllDockWidgetAreas);
    struct PanelState {
        Qt::DockWidgetArea area;
        bool automatic = false;
        QPointer<QDockWidget> previous;
    };
    auto state = std::make_shared<PanelState>(PanelState{area});
    auto *tab = new SidebarTab(this);
    tab->setText(title);
    tab->setToolTip(tr("Show %1").arg(title));
    tab->setAccessibleName(title);
    tab->setObjectName("MyEdPanelTab");
    tab->setCheckable(true);
    tab->setAutoRaise(true);

    const auto railFor = [this](Qt::DockWidgetArea edge) {
        const auto name = QStringLiteral("MyEdPanelRail%1").arg(int(edge));
        if (auto *existing = findChild<QToolBar *>(name)) return existing;
        auto *rail = new QToolBar(this);
        rail->setObjectName(name);
        rail->setMovable(false);
        rail->setFloatable(false);
        const auto toolArea = edge == Qt::LeftDockWidgetArea ? Qt::LeftToolBarArea
            : edge == Qt::RightDockWidgetArea ? Qt::RightToolBarArea
            : edge == Qt::TopDockWidgetArea ? Qt::TopToolBarArea : Qt::BottomToolBarArea;
        rail->setAllowedAreas(toolArea);
        auto *buttons = new QWidget(rail);
        buttons->setObjectName("MyEdPanelRailButtons");
        const bool vertical = edge == Qt::LeftDockWidgetArea || edge == Qt::RightDockWidgetArea;
        auto *layout = new QBoxLayout(vertical ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight, buttons);
        layout->setContentsMargins(1, 2, 1, 2);
        layout->setSpacing(1);
        rail->addWidget(buttons);
        addToolBar(toolArea, rail);
        return rail;
    };
    const auto moveTab = [tab, railFor](Qt::DockWidgetArea edge) {
        auto *buttons = railFor(edge)->findChild<QWidget *>("MyEdPanelRailButtons");
        buttons->layout()->addWidget(tab);
        tab->left = edge == Qt::LeftDockWidgetArea;
        tab->vertical = tab->left || edge == Qt::RightDockWidgetArea;
        tab->updateGeometry();
        tab->show();
        tab->update();
    };
    moveTab(area);
    connect(panel, &QObject::destroyed, tab, [tab] {
        // The rail is owned by the toolbar, not by this dock. Clear its
        // callbacks before deferring deletion so hover cannot use a dead dock.
        tab->entered = {};
        tab->tearOff = {};
        tab->receive = {};
        tab->hide();
        tab->deleteLater();
    });

    const auto peers = [this, panel, state] {
        QList<QDockWidget *> visible;
        for (auto *other : findChildren<QDockWidget *>(QString(), Qt::FindDirectChildrenOnly))
            if (other != panel && !other->isFloating() && other->isVisible() &&
                dockWidgetArea(other) == state->area) visible.append(other);
        return visible;
    };
    const auto showPanel = [this, panel, peers, state](bool temporary) {
        if (isMinimized()) return;
        if (panel->isFloating()) { if (!temporary) { panel->show(); panel->raise(); } return; }
        if (panel->parentWidget() == editorWorkspace) { panel->show(); return; }
        const auto others = peers();
        const bool vertical = state->area == Qt::LeftDockWidgetArea || state->area == Qt::RightDockWidgetArea;
        const auto sizeKey = QStringLiteral("panels/dockSize/%1").arg(int(state->area));
        QSettings settings;
        const int size = others.isEmpty() ? settings.value(sizeKey, vertical ? 280 : 240).toInt()
            : vertical ? others.first()->width() : others.first()->height();
        if (!others.isEmpty()) {
            settings.setValue(sizeKey, size);
            if (temporary && !state->previous) state->previous = others.first();
        }
        for (auto *other : others) other->hide();
        panel->show();
        const int limit = qMax(145, (vertical ? width() : height()) / 2);
        resizeDocks({panel}, {qBound(145, size, limit)}, vertical ? Qt::Horizontal : Qt::Vertical);
    };

    auto *timer = new QTimer(panel);
    timer->setInterval(90);
    auto leaveTicks = std::make_shared<int>(0);
    const auto stopPreview = [panel, state, timer] {
        if (!timer->isActive()) return;
        timer->stop();
        auto previous = state->previous;
        state->previous.clear();
        if (!panel->isVisible()) return;
        panel->hide();
        if (previous && !previous->isFloating()) previous->show();
    };
    connect(timer, &QTimer::timeout, panel, [this, panel, tab, state, timer, leaveTicks, stopPreview] {
        if (isMinimized() || !isVisible() || !panel->isVisible()) {
            state->previous.clear();
            timer->stop();
            return;
        }
        if (tab->underMouse() || panel->rect().contains(panel->mapFromGlobal(QCursor::pos()))) *leaveTicks = 0;
        else if (++*leaveTicks * 90 >= qBound(90, QSettings().value("panels/hideDelay", 360).toInt(), 3000)) stopPreview();
    });
    tab->entered = [panel, state, showPanel, timer, leaveTicks] {
        if (!QSettings().value("panels/hover", true).toBool() || panel->isFloating() || panel->isVisible() ||
            panel->property("myedEmbedded").toBool()) return;
        state->previous.clear();
        showPanel(true);
        if (panel->isVisible()) { *leaveTicks = 0; timer->start(); }
    };
    connect(tab, &QToolButton::clicked, panel, [panel, tab, state, timer, showPanel, content] {
        if (timer->isActive() && state->automatic) return;
        if (timer->isActive()) {
            timer->stop();
            state->previous.clear();
        }
        if (panel->isVisible()) {
            panel->hide();
        } else {
            showPanel(false);
            content->setFocus();
        }
        tab->setChecked(panel->isVisible());
    });
    const auto updatePin = [panel, pin, state] {
        pin->setText(state->automatic ? QStringLiteral("⊙") : QStringLiteral("−"));
        pin->setToolTip(state->automatic ? tr("Pin Panel") : tr("Auto Hide"));
        pin->setAccessibleName(pin->toolTip());
        panel->setProperty("myedAutoHide", state->automatic);
    };
    const auto movePanel = [this, panel, state, moveTab](Qt::DockWidgetArea edge) {
        state->area = edge;
        if (panel->property("myedEmbedded").toBool()) {
            panel->hide();
            panel->setParent(this);
            panel->setProperty("myedEmbedded", false);
        }
        panel->setFloating(false);
        addDockWidget(edge, panel);
        moveTab(edge);
    };
    connect(panel, &QDockWidget::dockLocationChanged, panel, [state, moveTab](Qt::DockWidgetArea edge) {
        if (edge == Qt::NoDockWidgetArea) return;
        state->area = edge;
        moveTab(edge);
    });
    connect(pin, &QToolButton::clicked, panel, [panel, state, timer, updatePin, showPanel, stopPreview] {
        if (state->automatic) {
            state->automatic = false;
            state->previous.clear();
            timer->stop();
            showPanel(false);
        } else {
            state->automatic = true;
            if (panel->isFloating()) panel->setFloating(false);
            stopPreview();
            panel->hide();
        }
        updatePin();
    });
    auto *resetPanel = new QAction(panel);
    resetPanel->setObjectName("MyEdResetPanel");
    connect(resetPanel, &QAction::triggered, panel, [panel, state, area, movePanel, updatePin, stopPreview] {
        stopPreview();
        state->automatic = false;
        movePanel(area);
        updatePin();
        panel->hide();
    });
    auto *edges = new QMenu(tab);
    for (const auto &[label, edge] : QList<QPair<QString, Qt::DockWidgetArea>>{
        {tr("Dock Left"), Qt::LeftDockWidgetArea}, {tr("Dock Right"), Qt::RightDockWidgetArea},
        {tr("Dock Top"), Qt::TopDockWidgetArea}, {tr("Dock Bottom"), Qt::BottomDockWidgetArea}}) {
        edges->addAction(label, panel, [movePanel, showPanel, stopPreview, edge] {
            stopPreview(); movePanel(edge); showPanel(false);
        });
    }
    for (const auto &[label, orientation] : QList<QPair<QString, Qt::Orientation>>{
        {tr("Split Beside Editor"), Qt::Horizontal}, {tr("Split Below Editor"), Qt::Vertical}}) {
        edges->addAction(label, panel, [this, panel, state, timer, updatePin, orientation] {
            timer->stop();
            state->previous.clear();
            state->automatic = false;
            panel->setFloating(false);
            removeDockWidget(panel);
            panel->setParent(editorWorkspace, Qt::Widget);
            panel->setProperty("myedEmbedded", true);
            editorWorkspace->setOrientation(orientation);
            editorWorkspace->addWidget(panel);
            editorWorkspace->setStretchFactor(editorWorkspace->indexOf(panel), 0);
            if (editorWorkspace->count() == 2) {
                const int extent = orientation == Qt::Horizontal ? editorWorkspace->width() : editorWorkspace->height();
                editorWorkspace->setSizes({qMax(1, extent * 2 / 3), qMax(1, extent / 3)});
            }
            updatePin();
            panel->show();
        });
    }
    tab->setProperty("myedDockArea", int(area));
    connect(panel, &QDockWidget::dockLocationChanged, tab, [tab](Qt::DockWidgetArea edge) {
        if (edge != Qt::NoDockWidgetArea) tab->setProperty("myedDockArea", int(edge));
    });
    auto *relocate = new QAction(tab);
    relocate->setObjectName("MyEdRelocatePanel");
    connect(relocate, &QAction::triggered, panel, [tab, movePanel, stopPreview, showPanel] {
        stopPreview();
        movePanel(Qt::DockWidgetArea(tab->property("myedRequestedDockArea").toInt()));
        showPanel(false);
    });
    tab->receive = [tab](SidebarTab *source, int index) {
        if (source->parentWidget() != tab->parentWidget()) {
            source->setProperty("myedRequestedDockArea", tab->property("myedDockArea"));
            if (auto *relocate = source->findChild<QAction *>("MyEdRelocatePanel")) relocate->trigger();
        }
        if (source->parentWidget() != tab->parentWidget()) return;
        auto *layout = static_cast<QBoxLayout *>(tab->parentWidget()->layout());
        layout->removeWidget(source);
        layout->insertWidget(index, source);
    };
    tab->tearOff = [panel, state, timer, updatePin, movePanel] {
        if (QSettings().value("panels/layoutLocked", false).toBool()) return;
        timer->stop();
        state->previous.clear();
        state->automatic = false;
        updatePin();
        if (panel->property("myedEmbedded").toBool()) movePanel(state->area);
        panel->setFloating(true);
        panel->move(QCursor::pos() - QPoint(35, 12));
        panel->show();
        panel->raise();
    };
    for (auto *target : {static_cast<QWidget *>(tab), bar}) {
        target->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(target, &QWidget::customContextMenuRequested, edges,
            [target, edges](const QPoint &point) { edges->popup(target->mapToGlobal(point)); });
    }
    connect(floating, &QToolButton::clicked, panel, [panel, state, timer, updatePin, showPanel, movePanel] {
        if (QSettings().value("panels/layoutLocked", false).toBool()) return;
        const bool wasFloating = panel->isFloating();
        timer->stop();
        state->previous.clear();
        state->automatic = false;
        updatePin();
        if (panel->property("myedEmbedded").toBool()) movePanel(state->area);
        panel->setFloating(!wasFloating);
        showPanel(false);
    });
    connect(dismiss, &QToolButton::clicked, panel, [panel, stopPreview] { stopPreview(); panel->hide(); });
    connect(panel, &QDockWidget::visibilityChanged, panel, [tab, peers, panel](bool visible) {
        tab->setChecked(visible);
        if (!visible || panel->isFloating() || panel->property("myedEmbedded").toBool()) return;
        for (auto *other : peers()) other->hide();
    });
    const auto keepOnScreen = [this, panel] {
        if (!panel->isFloating() || !screen()) return;
        const auto frame = panel->frameGeometry();
        for (const auto *display : QGuiApplication::screens())
            if (display->availableGeometry().intersected(frame).size().width() >= 80 &&
                display->availableGeometry().intersected(frame).size().height() >= 40) return;
        panel->move(screen()->availableGeometry().topLeft() + QPoint(40, 40));
    };
    connect(panel, &QDockWidget::topLevelChanged, panel, [panel, keepOnScreen] {
        QTimer::singleShot(0, panel, keepOnScreen);
    });
    connect(qApp, &QGuiApplication::screenRemoved, panel, [panel, keepOnScreen] {
        QTimer::singleShot(0, panel, keepOnScreen);
    });
    if(catalogReady){registerCommand(panel->toggleViewAction(),"View / Panels / "+title,"View");configureShortcuts(false);}
    return panel;
}

void Window::configureShortcuts(bool interactive) {
    struct Command { QString key; QAction *action; };
    QList<Command> commands;
    std::function<void(const QList<QAction *> &, const QString &)> collect =
        [&](const QList<QAction *> &actions, const QString &prefix) {
            for (auto *action : actions) {
                if (action->isSeparator() || action->text().isEmpty()) continue;
                QString text = action->text();
                text.remove('&');
                const auto key = prefix.isEmpty() ? text : prefix + " / " + text;
                if (auto *menu = action->menu()) collect(menu->actions(), key);
                else commands.append(Command{key, action});
            }
        };
    if(catalogReady){for(const auto &entry:commandCatalog)if(entry.action)commands.append({entry.legacyKey,entry.action});}
    else collect(menuBar()->actions(), {});
    QSettings settings;
    auto overrides = settings.value("keyboard/shortcuts").toMap();
    const auto sequence = [](const QVariant &value) {
        return QKeySequence::fromString(value.toString(), QKeySequence::PortableText);
    };
    for (const auto &command : commands) {
        auto *action = command.action;
        if(!action->property("myedRecentTracked").toBool()){action->setProperty("myedRecentTracked",true);connect(action,&QAction::triggered,this,[this,key=command.key]{QString label=key;for(const auto &entry:commandCatalog)if(entry.legacyKey==key){label=entry.category+" / "+entry.title;break;}auto list=QSettings().value("commands/recent").toStringList();list.removeAll(key);list.removeAll(label);list.prepend(label);QSettings().setValue("commands/recent",list.mid(0,30));});}
        if (!action->property("myedDefaultShortcuts").isValid()) {
            QStringList defaults;
            for (const auto &key : action->shortcuts()) defaults.append(key.toString(QKeySequence::PortableText));
            action->setProperty("myedDefaultShortcuts", defaults);
        }
        if (overrides.contains(command.key)) action->setShortcut(sequence(overrides.value(command.key)));
    }
    if (!interactive) return;

    QDialog dialog(this);
    dialog.setWindowTitle(tr("Keyboard Shortcuts"));
    dialog.resize(690, 490);
    auto *layout = new QVBoxLayout(&dialog);
    auto *filter = new QLineEdit(&dialog);
    filter->setPlaceholderText(tr("Filter commands or shortcuts…"));
    layout->addWidget(filter);
    auto *rows = new QTreeWidget(&dialog);
    rows->setHeaderLabels({tr("Command"), tr("Shortcut"),tr("Conflicts")});
    rows->setRootIsDecorated(false);
    rows->setColumnWidth(0, 470);
    layout->addWidget(rows);
    auto *editor = new QKeySequenceEdit(&dialog);
    editor->setMaximumSequenceLength(2);
    editor->setToolTip(tr("One or two steps, for example Ctrl+K, Ctrl+C. Prefix conflicts are rejected."));
    layout->addWidget(editor);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    auto *assign = buttons->addButton(tr("Assign"), QDialogButtonBox::ActionRole);
    auto *clear = buttons->addButton(tr("Remove"), QDialogButtonBox::ActionRole);
    auto *reset = buttons->addButton(tr("Reset Selected"), QDialogButtonBox::ResetRole);
    auto *resetAll = buttons->addButton(tr("Reset All"), QDialogButtonBox::ResetRole);
    auto *importKeys = buttons->addButton(tr("Import…"), QDialogButtonBox::ActionRole);
    auto *exportKeys = buttons->addButton(tr("Export…"), QDialogButtonBox::ActionRole);
    layout->addWidget(buttons);
    const auto keysFor = [&](const Command &command) {
        if (overrides.contains(command.key)) return QStringList{overrides.value(command.key).toString()};
        return command.action->property("myedDefaultShortcuts").toStringList();
    };
    for (int i = 0; i < commands.size(); ++i) {
        const auto &command = commands.at(i);
        auto *row = new QTreeWidgetItem(rows, {command.key, keysFor(command).join(", ")});
        row->setData(0, Qt::UserRole, i);
    }
    const auto refresh = [&] {
        for (int i = 0; i < rows->topLevelItemCount(); ++i) {
            auto *row = rows->topLevelItem(i);
            row->setText(1, keysFor(commands.at(i)).join(", "));
            QStringList conflicts;for(int j=0;j<commands.size();++j)if(i!=j)for(const auto &a:keysFor(commands.at(i)))for(const auto &b:keysFor(commands.at(j))){const auto x=sequence(a),y=sequence(b);if(!x.isEmpty()&&!y.isEmpty()&&(x.matches(y)!=QKeySequence::NoMatch||y.matches(x)!=QKeySequence::NoMatch))conflicts.append(commands.at(j).key);}conflicts.removeDuplicates();row->setText(2,conflicts.join("; "));

            row->setHidden(!row->text(0).contains(filter->text(), Qt::CaseInsensitive) &&
                !row->text(1).contains(filter->text(), Qt::CaseInsensitive));
        }
    };
    connect(filter, &QLineEdit::textChanged, &dialog, refresh);
    connect(rows, &QTreeWidget::currentItemChanged, &dialog, [&](QTreeWidgetItem *row) {
        const auto keys = row ? keysFor(commands.at(row->data(0, Qt::UserRole).toInt())) : QStringList();
        editor->setKeySequence(sequence(keys.value(0)));
    });
    const auto change = [&](bool restore, const QKeySequence &key) {
        const auto *row = rows->currentItem();
        if (!row) return;
        const auto &command = commands.at(row->data(0, Qt::UserRole).toInt());
        if(key.count()>2){problem(tr("Use at most two shortcut steps."));return;}
        if (!key.isEmpty()) {
            for (const auto &other : commands) {
                if (other.key == command.key) continue;
                for (const auto &candidate : keysFor(other)) {
                    const auto existing = sequence(candidate);
                    if (existing.isEmpty()) continue;
                    if (existing.matches(key) != QKeySequence::NoMatch || key.matches(existing) != QKeySequence::NoMatch) {
                        QMessageBox::warning(&dialog, tr("Shortcut Conflict"), tr("Already used by %1.").arg(other.key));
                        return;
                    }
                }
            }
        }
        if (restore) overrides.remove(command.key);
        else overrides.insert(command.key, key.toString(QKeySequence::PortableText));
        refresh();
    };
    connect(assign, &QPushButton::clicked, &dialog, [&] { change(false, editor->keySequence()); });
    connect(clear, &QPushButton::clicked, &dialog, [&] { change(false, {}); editor->clear(); });
    connect(reset, &QPushButton::clicked, &dialog, [&] { change(true, {}); });
    connect(resetAll, &QPushButton::clicked, &dialog, [&] { overrides.clear(); refresh(); });
    connect(exportKeys, &QPushButton::clicked, &dialog, [&] {
        const auto path = QFileDialog::getSaveFileName(&dialog, tr("Export Keyboard Shortcuts"),
            QStringLiteral("MyEd-shortcuts.json"), tr("JSON files (*.json)"));
        if (path.isEmpty()) return;
        QSaveFile file(path);
        const auto bytes = QJsonDocument(QJsonObject::fromVariantMap(overrides)).toJson();
        if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit())
            problem(file.errorString());
    });
    connect(importKeys, &QPushButton::clicked, &dialog, [&] {
        const auto path = QFileDialog::getOpenFileName(&dialog, tr("Import Keyboard Shortcuts"),
            {}, tr("JSON files (*.json)"));
        if (path.isEmpty()) return;
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly) || file.size() > 256 * 1024) {
            problem(tr("Could not read the shortcut file."));
            return;
        }
        const auto data = QJsonDocument::fromJson(file.readAll());
        if (!data.isObject()) { problem(tr("Invalid shortcut file.")); return; }
        const auto object = data.object();
        const auto previous = overrides;
        for (const auto &command : commands) {
            const auto value = object.value(command.key);
            if (value.isUndefined()) continue;
            if (!value.isString() || (!value.toString().isEmpty() && sequence(value.toString()).isEmpty())) {
                overrides = previous;
                problem(tr("Invalid shortcut for %1.").arg(command.key));
                return;
            }
            overrides.insert(command.key, value.toString());
        }
        for (const auto &command : commands) {
            if (!overrides.contains(command.key) || overrides.value(command.key) == previous.value(command.key)) continue;
            const auto key = sequence(overrides.value(command.key));
            if (key.isEmpty()) continue;
            for (const auto &other : commands) {
                if (other.key == command.key) continue;
                for (const auto &value : keysFor(other)) {
                    const auto otherKey = sequence(value);
                    if (otherKey.isEmpty()) continue;
                    if (key.matches(otherKey) == QKeySequence::NoMatch &&
                        otherKey.matches(key) == QKeySequence::NoMatch) continue;
                    overrides = previous;
                    problem(tr("Import conflicts with %1.").arg(other.key));
                    return;
                }
            }
        }
        refresh();
    });
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    refresh();
    if (dialog.exec() != QDialog::Accepted) return;
    settings.setValue("keyboard/shortcuts", overrides);
    for (const auto &command : commands) {
        if (overrides.contains(command.key)) {
            command.action->setShortcut(sequence(overrides.value(command.key)));
        } else {
            QList<QKeySequence> defaults;
            for (const auto &value : keysFor(command)) defaults.append(sequence(value));
            command.action->setShortcuts(defaults);
        }
    }
}
