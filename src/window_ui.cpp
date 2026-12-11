#include "window.hpp"
#include "toolbar_icons.hpp"
#include <QActionGroup>
#include <QKeySequenceEdit>
#include <QCursor>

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
#include <QTextBrowser>
#include <QTimer>
#include <QTreeView>
#include <QVBoxLayout>

Window::Window() : outline(this) {
        connect(&indexTimer, &QTimer::timeout, this, [this] { scanWorkspace(); });
        defaultFont = qApp->font();
        defaultPalette = qApp->palette();
        resize(1130, 760);
        setWindowTitle(QStringLiteral("MyEd Native"));
        setCentralWidget(&tabs);
        tabs.setTabsClosable(true);
        tabs.setMovable(true);
        connect(&tabs, &QTabWidget::tabCloseRequested, this, [this](int index) { closeTab(index); });
        connect(&tabs, &QTabWidget::currentChanged, this, [this] {
            if (pinnedSplit && current() && current() != pinnedSplit && !current()->splitTarget())
                current()->splitCode(Qt::Horizontal, pinnedSplit);

            syncConsole();
            updateTitle();
            updateEditorStatus();
            refreshOutline();
            indexWorkspace();
        });
        tree.setModel(&model);
        model.setReadOnly(true);
        model.setFilter(QDir::AllEntries | QDir::NoDotAndDotDot);
        for (int i = 1; i < model.columnCount(); ++i) tree.hideColumn(i);
        connect(&tree, &QTreeView::doubleClicked, this, [this](const QModelIndex &index) {
            if (!model.isDir(index)) openFile(model.filePath(index));
        });
        auto *folders = dock(tr("Files"), &tree, Qt::RightDockWidgetArea);
        folders->setObjectName("Files");
        folderDock = folders;
        auto *projectsDock = dock(tr("Projects"), &projectsView, Qt::RightDockWidgetArea);
        projectsDock->setObjectName("Projects");
        symbols.setHeaderLabels({tr("Name"), tr("Kind")});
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
        outline.symbols = [this](const QJsonArray &result) { symbols.clear(); addSymbols(result); filterSymbols(); };
        problems.setHeaderLabels({tr("Severity"), tr("Line"), tr("Message")});
        auto *problemsDock = dock(tr("Problems"), &problems, Qt::BottomDockWidgetArea);
        problemsDock->setObjectName("Problems");
        problemsDock->hide();
        connect(&problems, &QTreeWidget::itemActivated, this,
                [this](QTreeWidgetItem *item) { navigateSymbol(item); });
        outline.diagnostics = [this](const QJsonArray &entries) { showDiagnostics(entries); };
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
            for (const auto &candidate : items) {
                if (values.size() >= 100) break;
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

        connect(&projectsView, &QListWidget::currentRowChanged, this, [this] { updateContext(); });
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
            if (!path.isEmpty()) { standaloneFolder = path; updateContext(); folderDock->show(); }
        });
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
        development->addAction(tr("Show Problems"), this, [problemsDock] { problemsDock->show(); });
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
                                              terminalDock, consoleDock, parametersDock};
        for (int i = 0; i < dockPanels.size(); ++i) {
            auto *panel = dockPanels.at(i);
            auto *toggle = panel->toggleViewAction();
            toggle->setShortcut(QKeySequence(QString("Alt+Shift+%1").arg(i + 1)));
            dockMenu->addAction(toggle);
            auto *restore = new QToolButton(panelStrip);
            restore->setDefaultAction(toggle);
            restore->setToolButtonStyle(Qt::ToolButtonTextOnly);
            stripLayout->addWidget(restore);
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
            symbolsDock->show();
            symbolsDock->raise();
            if (!outline.running()) statusBar()->showMessage(
                tr("Open a saved source file and select Development > Start language server."), 7000);
        });
        addTool(ToolGlyph::Warning, tr("Problems"), [problemsDock] {
            problemsDock->show();
            problemsDock->raise();
        });
        addTool(ToolGlyph::Terminal, tr("Terminal"), [this] { showTerminal(); });
        const auto resetPanels = [this, symbolsDock, problemsDock] {
            restoreState(defaultLayout, 1);
            symbolsDock->show();
            problemsDock->show();
            terminalDock->show();
        };
        auto *focusMode = view->addAction(tr("Focus Mode"));
        focusMode->setCheckable(true);
        auto beforeFocus = std::make_shared<QByteArray>();
        connect(focusMode, &QAction::toggled, this, [this, dockPanels, panels, panelStrip, beforeFocus](bool enabled) {
            if (enabled) {
                *beforeFocus = saveState(1);
                for (auto *panel : dockPanels) panel->hide();
                panels->hide();
                panelStrip->hide();
            } else {
                restoreState(*beforeFocus, 1);
                panelStrip->show();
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
        configureShortcuts(false);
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
        if (!current() || current()->source->isReadOnly()) return;
        auto cursor = current()->source->textCursor();
        if (!cursor.hasSelection()) return;
        auto selected = cursor.selectedText();
        selected.replace(QChar::ParagraphSeparator, '\n');
        const int start = cursor.selectionStart();
        cursor.insertText(transform(selected));
        cursor.setPosition(start, QTextCursor::KeepAnchor);
        current()->source->setTextCursor(cursor);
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
    auto *search = new QLineEdit(menuBar());
    search->setPlaceholderText(tr("Search files and text…"));
    search->setAccessibleName(tr("Search files and text in workspace"));
    search->setMinimumWidth(340);
    search->setMaximumWidth(480);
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
    menuBar()->setCornerWidget(search, Qt::TopRightCorner);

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
        file->addAction(tr("Document History…"), this, [this] {
            if (current()) QMessageBox::information(this, tr("Document History"),
                current()->focusedDocument()->trail.join('\n'));
        });
        file->addAction(tr("Close Other Tabs"), this, [this] {
            const auto *keep = current();
            for (int i = tabs.count() - 1; i >= 0; --i) {
                if (tabs.widget(i) == keep) continue;
                const int count = tabs.count();
                closeTab(i);
                if (tabs.count() == count) break;
            }
        });
        file->addAction(tr("Close All Tabs"), this, [this] {
            while (tabs.count()) {
                const int count = tabs.count();
                closeTab(count - 1);
                if (tabs.count() == count) break;
            }
        });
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
        lsp->addAction(tr("Restart language server"), this, [this] { startLanguageServer(); });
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
        auto *syntax = tools->addMenu(tr("Syntax Highlighting"));
        connect(syntax, &QMenu::aboutToShow, this, [this, syntax] {
            syntax->clear();
            syntax->addAction(tr("Detect from File Name"), this, [this] {
                if (current()) selectSyntax(Document::detect(current()->path));
            });
            const auto languages = QStringList{"Text", "Markdown", "JSON", "XML", "C/C++", "Python", "Perl"}
                + syntaxDefinitions().keys();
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
        auto *bom = tools->addAction(tr("UTF-8 Byte Order Mark"));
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
            "<li>Windows ConPTY for integrated shell sessions</li>"
            "<li>Language Server Protocol for code navigation and completion</li>"
            "<li>CMake, GitHub Actions and Inno Setup</li>"
            "<li>Fira Code font, SIL Open Font License</li></ul>").arg(QString::fromLatin1(qVersion())));
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
        connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        layout->addWidget(buttons);
        dialog.exec();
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
    auto *bar = new QWidget(panel);
    auto *row = new QHBoxLayout(bar);
    row->setContentsMargins(6, 0, 2, 0);
    row->addWidget(new QLabel(title, bar), 1);
    auto *pin = button(bar, QStringLiteral("−"), tr("Auto Hide"));
    auto *floating = button(bar, QStringLiteral("↗"), tr("Toggle Floating"));
    auto *dismiss = button(bar, QStringLiteral("×"), tr("Close Panel"));
    row->addWidget(pin);
    row->addWidget(floating);
    row->addWidget(dismiss);
    panel->setTitleBarWidget(bar);

    auto *tab = button(statusBar(), title, tr("Reveal %1").arg(title));
    statusBar()->addPermanentWidget(tab);
    tab->hide();
    struct PanelState { Qt::DockWidgetArea area; bool autoHide = false, pinnedOpen = false; };
    auto state = std::make_shared<PanelState>(PanelState{area});
    auto *timer = new QTimer(panel);
    timer->setInterval(120);
    const auto showOverlay = [this, panel, state] {
        auto *editor = centralWidget();
        if (!editor || panel->isVisible()) return;
        const int width = qMin(editor->width(), 440);
        const int height = qMin(editor->height(), 300);
        const auto origin = editor->mapToGlobal(QPoint(
            state->area == Qt::RightDockWidgetArea ? editor->width() - width : 0,
            state->area == Qt::BottomDockWidgetArea ? editor->height() - height : 0));
        panel->setGeometry(QRect(origin, QSize(width, height)));
        panel->show();
        panel->raise();
    };
    connect(timer, &QTimer::timeout, panel, [panel, tab, state, showOverlay] {
        if (tab->underMouse() && !panel->isVisible()) showOverlay();
        else if (panel->isVisible() && !state->pinnedOpen && !tab->underMouse() &&
            !panel->frameGeometry().contains(QCursor::pos()) && !panel->isActiveWindow()) panel->hide();
    });
    connect(tab, &QToolButton::clicked, panel, [panel, state, showOverlay] {
        if (state->pinnedOpen) { state->pinnedOpen = false; panel->hide(); }
        else { state->pinnedOpen = true; showOverlay(); panel->activateWindow(); }
    });
    const auto pinPanel = [this, panel, pin, tab, timer, state] {
        state->autoHide = false;
        state->pinnedOpen = false;
        timer->stop();
        tab->hide();
        panel->setFloating(false);
        addDockWidget(state->area, panel);
        pin->setText(QStringLiteral("−"));
        pin->setToolTip(tr("Auto Hide"));
        pin->setAccessibleName(tr("Auto Hide"));
        panel->show();
    };
    connect(pin, &QToolButton::clicked, panel, [this, panel, pin, tab, timer, state, pinPanel] {
        if (state->autoHide) { pinPanel(); return; }
        if (dockWidgetArea(panel) != Qt::NoDockWidgetArea) state->area = dockWidgetArea(panel);
        state->autoHide = true;
        panel->setFloating(true);
        panel->hide();
        tab->show();
        pin->setText(QStringLiteral("⊙"));
        pin->setToolTip(tr("Pin Panel"));
        pin->setAccessibleName(tr("Pin Panel"));
        timer->start();
    });
    connect(floating, &QToolButton::clicked, panel, [panel, state, pinPanel] {
        if (state->autoHide) pinPanel();
        panel->setFloating(!panel->isFloating());
    });
    connect(dismiss, &QToolButton::clicked, panel, [panel, state] {
        state->pinnedOpen = false;
        panel->hide();
    });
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
    collect(menuBar()->actions(), {});
    QSettings settings;
    auto overrides = settings.value("keyboard/shortcuts").toMap();
    const auto sequence = [](const QVariant &value) {
        return QKeySequence::fromString(value.toString(), QKeySequence::PortableText);
    };
    for (const auto &command : commands) {
        auto *action = command.action;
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
    rows->setHeaderLabels({tr("Command"), tr("Shortcut")});
    rows->setRootIsDecorated(false);
    rows->setColumnWidth(0, 470);
    layout->addWidget(rows);
    auto *editor = new QKeySequenceEdit(&dialog);
    layout->addWidget(editor);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    auto *assign = buttons->addButton(tr("Assign"), QDialogButtonBox::ActionRole);
    auto *clear = buttons->addButton(tr("Remove"), QDialogButtonBox::ActionRole);
    auto *reset = buttons->addButton(tr("Reset Selected"), QDialogButtonBox::ResetRole);
    auto *resetAll = buttons->addButton(tr("Reset All"), QDialogButtonBox::ResetRole);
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
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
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
