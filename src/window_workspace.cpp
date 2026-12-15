#include "window.hpp"
#include "stability.hpp"
#include "index_process.hpp"
#include "dap_client.hpp"
#include "task_graph.hpp"
#include <QCryptographicHash>
#include <chrono>

#include <QDirIterator>
#include <QElapsedTimer>
#include <functional>
#include <memory>
#include <QRegularExpression>
#include <QCloseEvent>
#include <QSignalBlocker>
#include <QFileSystemWatcher>
#include <QSettings>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QMessageBox>
#include <QSaveFile>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QUuid>
#include <QStandardPaths>

void Window::restoreLayout() {
        if(Stability::safeMode())return;
        QSettings settings;
        restoreGeometry(settings.value(displayProfileKey(), settings.value("geometry")).toByteArray());
        if (!restoreState(settings.value("dockStateFlexibleRails").toByteArray(), 1)) restoreState(defaultLayout, 1);
    }

void Window::restoreSession(bool manual) {
        if(Stability::safeMode()&&!manual)return;
        QSettings settings;
        if (!manual && !settings.value("startup/restoreEditors", true).toBool()) {
            recoverDocuments();
            return;
        }
        const auto folder = settings.value("folder").toString();
        if (QFileInfo(folder).isDir()) standaloneFolder = folder;
        const auto definition = settings.value("workspace").toString();
        if (QFileInfo(definition).isFile()) loadWorkspace(definition, false);
        if (workspace.isEmpty()) {
            QList<Project> restored;
            for (const auto &path : settings.value("projects").toStringList()) {
                const auto project = readProject(path);
                if (!project.root.isEmpty()) restored.append(project);
            }
            if (!restored.isEmpty()) setProjects(restored, 0);
        }
        const int projectRow = settings.value("activeProjectRow", projectsView.currentRow()).toInt();
        if (projectRow >= 0 && projectRow < projectsView.count()) projectsView.setCurrentRow(projectRow);
        if(workspaceRoots.isEmpty()){workspaceRoots=settings.value("workspace/roots").toStringList();if(rootList){rootList->clear();rootList->addItems(workspaceRoots);}}
        restoreTemporaryProjects(QJsonArray::fromVariantList(settings.value("workspace/temporaryProjects").toList()),QDir(QDir::rootPath()));
        if(projects.isEmpty()){const auto roots=workspaceRoots;for(const auto &root:roots)openFolderContext(root,0);}
        if(projects.isEmpty()&&QFileInfo(folder).isDir())openFolderContext(folder,0);
        const auto activeProject=settings.value("activeProjectRoot").toString();for(int i=0;i<projects.size();++i)if(projects[i].root==activeProject){const QSignalBlocker block(&projectsView);projectsView.setCurrentRow(i);break;}
        if(QFileInfo(folder).isDir())standaloneFolder=folder;
        updateContext();
        const auto sessionKey = QStringLiteral("editorSessions/%1")
            .arg(QString::fromLatin1(activeRoot.toUtf8().toHex()));
        const auto session = settings.value(sessionKey).toMap();
        const auto editorSetting = [&](const QString &key) {
            return session.isEmpty() ? settings.value(key) : session.value(key);
        };
        QVariantMap editorState;
        for (const auto &key : {QStringLiteral("files"), QStringLiteral("editorSplits"), QStringLiteral("editorPositions"),
                                QStringLiteral("editorViews"), QStringLiteral("pinnedTabs"), QStringLiteral("tabGroups"), QStringLiteral("pinnedSplitFile"), QStringLiteral("activeTab")})
            editorState.insert(key, editorSetting(key));
        restoreEditors(editorState);
        if (!manual) recoverDocuments();
    }

void Window::restoreEditors(const QVariantMap &state) {
        const auto splits = state.value("editorSplits").toMap();
        const auto positions = state.value("editorPositions").toMap();
        const auto pinnedTabs = state.value("pinnedTabs").toStringList();
        for (const auto &file : state.value("files").toStringList())
            if (QFileInfo(file).isFile()) openFile(file, false);
        QHash<QString, Document *> documents;
        for (int i = 0; i < tabs.count(); ++i) {
            auto *doc = static_cast<Document *>(tabs.widget(i));
            documents.insert(doc->path, doc);
            const auto group = state.value("tabGroups").toMap().value(doc->path).toMap();
            doc->setProperty("tabGroup", group.value("name")); doc->setProperty("tabGroupColor", group.value("color"));
            label(doc);
            if (pinnedTabs.contains(doc->path)) {
                doc->setProperty("myedPinnedTab", true);
                label(doc);
            }
            if (positions.contains(doc->path)) {
                auto caret = doc->source->textCursor();
                caret.setPosition(qBound(0, positions.value(doc->path).toInt(),
                    doc->source->document()->characterCount() - 1));
                doc->source->setTextCursor(caret);
            }
        }
        const auto views=state.value("editorViews").toMap();for(auto *doc:documents)if(views.contains(doc->path)){QSettings().setValue("editor/views/"+QString::fromUtf8(doc->path.toUtf8().toHex()),views.value(doc->path));restoreEditorState(doc);}
        for (auto *doc : documents) {
            const auto state = splits.value(doc->path).toMap();
            const auto peerFile = state.value("peerFile").toString();
            auto *peer = peerFile.isEmpty() ? nullptr : documents.value(peerFile);
            if (peerFile.isEmpty() || peer) doc->restoreCodeSplit(state, peer);
        }
        pinnedSplit = documents.value(state.value("pinnedSplitFile").toString());
        const auto paths = state.value("files").toStringList();
        const auto activePath = paths.value(state.value("activeTab").toInt());
        if (auto *active = documents.value(activePath); active && !activePath.isEmpty()) tabs.setCurrentWidget(active);
}

void Window::namedSession(bool save) {
    QSettings settings;
    auto sessions = settings.value("workspace/namedSessions").toMap();
    bool accepted = false;
    if (save) {
        const auto name = QInputDialog::getText(this, tr("Save Named Session"), tr("Session name"),
            QLineEdit::Normal, {}, &accepted).trimmed();
        if (!accepted || name.isEmpty()) return;
        if (sessions.contains(name) && QMessageBox::question(this, tr("Replace Session"),
                tr("Replace the saved session %1?").arg(name)) != QMessageBox::Yes) return;
        auto state = captureEditors();
        state.insert("folder", standaloneFolder);
        state.insert("workspace", workspace);
        QStringList projectPaths;
        for (const auto &project : projects) if(!project.file.isEmpty()) projectPaths.append(project.file);
        state.insert("projects", projectPaths);
        state.insert("temporaryProjects",temporaryProjectDefinitions(QDir(QDir::rootPath())).toVariantList());
        state.insert("activeProjectRow", projectsView.currentRow());
        state.insert("activeProjectRoot",projectsView.currentRow()>=0?projects.value(projectsView.currentRow()).root:QString());
        sessions.insert(name, state);
        settings.setValue("workspace/namedSessions", sessions);
        return;
    }
    if (sessions.isEmpty()) { statusBar()->showMessage(tr("No named sessions saved."), 4000); return; }
    const auto name = QInputDialog::getItem(this, tr("Open Named Session"), tr("Session"),
        sessions.keys(), 0, false, &accepted);
    if (!accepted) return;
    const auto state = sessions.value(name).toMap();
    const auto folder = state.value("folder").toString();
    standaloneFolder = QFileInfo(folder).isDir() ? folder : QString();
    const auto definition = state.value("workspace").toString();
    if (definition.isEmpty() || !loadWorkspace(definition, false)) {
        workspace.clear();
        QList<Project> restored;
        for (const auto &path : state.value("projects").toStringList()) {
            const auto project = readProject(path);
            if (!project.root.isEmpty()) restored.append(project);
        }
        setProjects(restored, 0);
    }
    restoreTemporaryProjects(QJsonArray::fromVariantList(state.value("temporaryProjects").toList()),QDir(QDir::rootPath()));
    const int row = state.value("activeProjectRow", -1).toInt();
    if (row >= 0 && row < projectsView.count()) projectsView.setCurrentRow(row);
    for(int i=0;i<projects.size();++i)if(projects[i].root==state.value("activeProjectRoot").toString()){const QSignalBlocker block(&projectsView);projectsView.setCurrentRow(i);break;}
    standaloneFolder=QFileInfo(folder).isDir()?folder:QString();
    updateContext();
    restoreEditors(state);
}

void Window::closeFolder() {
        for(int i=0;i<projects.size();++i)if(i==projectsView.currentRow()&&projects[i].file.isEmpty()&&projects[i].root==standaloneFolder){
            {const QSignalBlocker block(&projectsView);projectsView.setCurrentRow(i);}closeProject();return;
        }
        standaloneFolder.clear();
        updateContext();
    }

void Window::closeWorkspace() {
        if (workspace.isEmpty()&&projects.isEmpty()&&workspaceRoots.isEmpty()) return;
        workspace.clear();
        standaloneFolder.clear();
        workspaceRoots.clear(); if(rootList)rootList->clear();
        setProjects({});
    }

void Window::closeProject() {
        const auto row = projectsView.currentRow();
        if (row < 0) return;
        auto next = projects;
        const auto removed=next.takeAt(row);
        QStringList removedRoots=removed.folders;removedRoots.append(removed.root);
        for(const auto &root:removedRoots){bool shared=false;for(const auto &project:next)if(project.root==root||project.folders.contains(root)){shared=true;break;}if(!shared)workspaceRoots.removeAll(root);
            const auto relative=QDir(root).relativeFilePath(standaloneFolder);
            if(!standaloneFolder.isEmpty()&&relative!=".."&&!relative.startsWith("../")&&!QDir::isAbsolutePath(relative))standaloneFolder.clear();
        }
        setProjects(next, qMin(row, int(next.size()) - 1));
    }

bool Window::verifyContexts() {
        QTemporaryDir fixture;
        const QDir dir(fixture.path());
        if (!fixture.isValid() || !dir.mkdir("project") || !dir.mkdir("folder")) return false;
        QFile project(dir.filePath("test.edx"));
        if (!project.open(QIODevice::WriteOnly)) return false;
        project.write(R"({"schemaVersion":1,"name":"Test","root":"project","folders":["folder","folder","missing"],"virtualFolders":{"Shared":["test.edx"]}})");
        project.close();
        QFile work(dir.filePath("test.edw"));
        if (!work.open(QIODevice::WriteOnly)) return false;
        work.write(R"({"schemaVersion":1,"projects":["test.edx"]})");
        work.close();
        if (!loadWorkspace(work.fileName())) return false;
        if(projects.size()!=1 || projects.first().folders!=QStringList{dir.filePath("folder")})return false;
        if(rootForFile(dir.filePath("folder/example.rs"))!=dir.filePath("folder"))return false;
        bool virtualSeen=false;
        for(int i=0;i<workspaceView.count();++i)if(workspaceView.item(i)->data(Qt::UserRole+3).toString()=="Shared")virtualSeen=true;
        if(!virtualSeen)return false;
        if(tree.contextMenuPolicy()!=Qt::CustomContextMenu || symbols.contextMenuPolicy()!=Qt::CustomContextMenu || problems.contextMenuPolicy()!=Qt::CustomContextMenu)return false;
        standaloneFolder = dir.filePath("folder");
        updateContext();
        if (console.directory != dir.filePath("folder")) return false;
        closeFolder();
        if (!activeRoot.endsWith("/project") || !closeWorkspaceAction->isEnabled()) return false;
        closeProject();
        if (!activeRoot.isEmpty() || closeProjectAction->isEnabled()) return false;
        closeWorkspace();
        return workspace.isEmpty() && !closeWorkspaceAction->isEnabled() && tabs.count() == 1;
    }

bool Window::loadWorkspace(const QString &path, bool report) {
        const auto data = loadObject(path);
        if (data.value("schemaVersion").toInt() != 1 || !data.value("projects").isArray()) {
            if (report) problem(tr("Invalid workspace: %1").arg(path));
            return false;
        }
        const QDir anchor(QFileInfo(path).absolutePath());
        QList<Project> next;
        for (const auto &entry : data.value("projects").toArray()) {
            const auto project = readProject(anchor.absoluteFilePath(entry.toString()));
            if (project.root.isEmpty()) {
                if (report) problem(tr("Invalid project in workspace: %1").arg(entry.toString()));
                return false;
            }
            next.append(project);
        }
        workspaceRoots.clear(); for(const auto &folder:data.value("folders").toArray()){const auto root=QFileInfo(anchor.absoluteFilePath(folder.toString())).canonicalFilePath();if(QFileInfo(root).isDir()&&!workspaceRoots.contains(root))workspaceRoots.append(root);}
        if(rootList){rootList->clear();rootList->addItems(workspaceRoots);}
        workspace = path;
        standaloneFolder.clear();
        setProjects(next, 0);
        restoreTemporaryProjects(data.value("temporaryProjects").toArray(),anchor);
        if(projects.isEmpty()){const auto roots=workspaceRoots;for(const auto &root:roots)openFolderContext(root,0);}
        return true;
    }

QVariantMap Window::captureEditors() const {
        QStringList savedPaths, pinnedTabs;
        QVariantMap splits;
        QVariantMap positions;
        QVariantMap groups, views;
        int selected = 0;
        for (int i = 0; i < tabs.count(); ++i) {
            const auto *doc = static_cast<Document *>(tabs.widget(i));
            if (doc->path.isEmpty()) continue;
            if (i == tabs.currentIndex()) selected = savedPaths.size();
            savedPaths.append(doc->path);
            if (doc->property("myedPinnedTab").toBool()) pinnedTabs.append(doc->path);
            const auto caret=doc->source->textCursor();positions.insert(doc->path,caret.position());
            views.insert(doc->path,QVariantMap{{"position",caret.position()},{"anchor",caret.anchor()},{"vertical",doc->source->verticalScrollBar()->value()},{"horizontal",doc->source->horizontalScrollBar()->value()}});
            groups.insert(doc->path, QVariantMap{{"name", doc->property("tabGroup")}, {"color", doc->property("tabGroupColor")}});
            const auto split = doc->codeSplitState();
            if (!split.isEmpty()) splits.insert(doc->path, split);
        }
        return {{"files", savedPaths}, {"editorSplits", splits}, {"editorPositions", positions},
            {"editorViews",views}, {"tabGroups", groups}, {"pinnedTabs", pinnedTabs}, {"pinnedSplitFile", pinnedSplit ? pinnedSplit->path : QString()},
            {"activeTab", selected}};
}

void Window::closeEvent(QCloseEvent *event) {
        if (presentationMode) togglePresentation(false);
        if (editorMaximized) toggleFocusEditor(false);
        QList<Document *> documents;
        for (int i = 0; i < tabs.count(); ++i) documents.append(static_cast<Document *>(tabs.widget(i)));
        if (!confirmDocuments(documents)) { event->ignore(); return; }
        if(!Stability::safeMode()){
        QSettings settings;
        settings.setValue("geometry", saveGeometry());
        settings.setValue(displayProfileKey(), saveGeometry());
        settings.setValue("dockStateFlexibleRails", saveState(1));

        const auto editors = captureEditors();
        QStringList projectPaths;
        for (const auto &project : projects) if(!project.file.isEmpty()) projectPaths.append(project.file);
        for (int i = 0; i < tabs.count(); ++i) {
            auto *doc = static_cast<Document *>(tabs.widget(i));
            rememberEditorState(doc);
            if (!doc->recoveryPath.isEmpty()) QFile::remove(doc->recoveryPath);
        }
        const auto sessionKey = QStringLiteral("editorSessions/%1")
            .arg(QString::fromLatin1(activeRoot.toUtf8().toHex()));
        if (!editors.value("files").toStringList().isEmpty() || !activeRoot.isEmpty() || settings.value("startup/restoreEditors", true).toBool()) {
            settings.setValue("folder", standaloneFolder);
            settings.setValue("workspace", workspace);
            settings.setValue(sessionKey, editors);
            settings.setValue("projects", projectPaths);
            settings.setValue("workspace/temporaryProjects",temporaryProjectDefinitions(QDir(QDir::rootPath())).toVariantList());
            settings.setValue("activeProjectRow", projectsView.currentRow());
            settings.setValue("activeProjectRoot",projectsView.currentRow()>=0?projects.value(projectsView.currentRow()).root:QString());
            settings.setValue("workspace/roots",workspaceRoots);
        }
        }
        if(Stability::safeMode())for(auto *doc:documents)if(!doc->recoveryPath.isEmpty())QFile::remove(doc->recoveryPath);
        if(taskGraph)taskGraph->stop();
        if (debugger) debugger->disconnectSession(!debugAttached);
        console.stop();
        stopExtensions();
        outline.stopAll();
        terminal.closeAll();
        event->accept();
    }

void Window::indexWorkspace() {
    if(Stability::safeMode()||!QSettings().value("index/enabled",true).toBool()){cancelProjectIndex();return;}
    const auto *doc = current();
    QStringList roots=workspaceRoots;for(const auto &project:projects){roots.append(project.root); roots.append(project.folders);}if(!activeRoot.isEmpty()&&!roots.contains(activeRoot))roots.prepend(activeRoot);if(roots.isEmpty()&&doc&&!doc->path.isEmpty())roots.append(QFileInfo(doc->path).absolutePath());
    if(!QSettings().value("index/allWorkspaceRoots",true).toBool()&&!roots.isEmpty())roots={activeRoot.isEmpty()?roots.first():activeRoot};roots.removeDuplicates();roots.removeAll(QString());
    const auto root=roots.join('\n');
    if (root == indexRoot) return;
    indexRoot = root;
    if (indexService && !indexService->finished) indexService->cancel();
    if(root!=runningIndexRoot)projectSymbols.clear();
    indexTimer.start(120);
    scanWorkspace();
}

void Window::cancelProjectIndex() {
    indexRoot.clear();
    if (indexService && !indexService->finished) indexService->cancel();
    statusBar()->showMessage(tr("Canceling project indexing…"), 3000);
}

void Window::scanWorkspace() {
    if(Stability::safeMode()||!QSettings().value("index/enabled",true).toBool()){if(indexService&&!indexService->finished)indexService->cancel();indexTimer.stop();return;}
    if (indexService) {
        if (!indexService->finished) {
            statusBar()->showMessage(tr("Indexing project in background · %1 files").arg(indexService->progress));
            return;
        }
        bool retryCanceled=false;
        try {
            auto result = indexService->result;retryCanceled=result.canceled;
            Stability::metric("index",indexService->elapsedMs(),QString("files=%1 reused=%2 skipped=%3").arg(result.files).arg(result.reused).arg(result.skipped));
            lastIndexReport=indexService->summary();
            delete indexService;indexService=nullptr;
            if (!result.canceled && runningIndexRoot == indexRoot) {
                const auto event=tr("Indexed %1 files, reused %2, skipped %3. %4").arg(result.files).arg(result.reused).arg(result.skipped).arg(result.error);indexEvents.append(event);indexEvents=indexEvents.mid(qMax(0,int(indexEvents.size())-100));if(indexStatus)indexStatus->appendPlainText(event);
                projectSymbols = std::move(result.words);
                if(!projectWatcher){projectWatcher=new QFileSystemWatcher(this);indexWatchDebounce.setSingleShot(true);indexWatchDebounce.setInterval(800);connect(projectWatcher,&QFileSystemWatcher::directoryChanged,this,[this](const QString &){if(QSettings().value("index/watchEnabled",true).toBool())indexWatchDebounce.start();});connect(projectWatcher,&QFileSystemWatcher::fileChanged,this,[this](const QString &){if(QSettings().value("index/watchEnabled",true).toBool())indexWatchDebounce.start();});indexSafetyPoll.setInterval(60000);connect(&indexSafetyPoll,&QTimer::timeout,this,[this]{if(!QSettings().value("index/watchEnabled",true).toBool()||(indexService&&!indexService->finished))return;indexRoot.clear();indexWorkspace();});connect(&indexWatchDebounce,&QTimer::timeout,this,[this]{indexRoot.clear();indexWorkspace();});}
                const auto watched=projectWatcher->directories()+projectWatcher->files();if(!watched.isEmpty())projectWatcher->removePaths(watched);QStringList directories=result.directories.values();directories=directories.mid(0,4096);bool watchFailed=false;if(!directories.isEmpty())watchFailed=!projectWatcher->addPaths(directories).isEmpty();const auto files=result.watchedFiles.mid(0,4096);if(!files.isEmpty())watchFailed=(!projectWatcher->addPaths(files).isEmpty())||watchFailed;if(watchFailed||result.watchedFiles.size()>4096||result.directories.size()>4096)indexSafetyPoll.start();else indexSafetyPoll.stop();
                statusBar()->showMessage(result.error.isEmpty()
                    ? tr("Project indexed · %1 files · %2 unchanged files reused").arg(result.files).arg(result.reused)
                    : tr("Index completed with a limit or error: %1").arg(result.error), 5000);
            }
        } catch (const std::exception &error) {
            statusBar()->showMessage(tr("Indexing failed: %1").arg(QString::fromUtf8(error.what())), 5000);
        }
        if (runningIndexRoot == indexRoot && !retryCanceled) { indexTimer.stop(); return; }
    }
    if (indexRoot.isEmpty() || QDir(indexRoot).isRoot() || QDir(indexRoot) == QDir::home()) {
        indexTimer.stop();
        return;
    }
    QHash<QString, QString> languages;
    for (const auto &ext : QStringList{"c","cpp","cc","cxx","h","hpp","hxx","py","pyi","pl","pm","php","phtml","md","json","xml"})
        languages.insert(ext, Document::detect("file." + ext));
    for (const auto &definition : additionalBuiltInSyntax())
        for (const auto &ext : definition.extensions) languages.insert(ext, definition.name);
    for (const auto &definition : syntaxDefinitions())
        for (const auto &ext : definition.extensions) languages.insert(ext, definition.name);
    const auto excluded = sharedProjectExclusions();
    const auto digest = QCryptographicHash::hash(indexRoot.toUtf8(), QCryptographicHash::Sha256).toHex();
    const auto cache = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/project-index";
    runningIndexRoot = indexRoot;
    QJsonObject languageMap;for(auto i=languages.cbegin();i!=languages.cend();++i)languageMap.insert(i.key(),i.value());
    indexService=new IndexProcess(this);
    QJsonObject request{{"roots",indexRoot},{"cache",cache},{"languages",languageMap},{"excluded",QJsonArray::fromStringList(excluded)},{"honorGit",QSettings().value("project/respectGitignore",true).toBool()},{"reveal",QSettings().value("project/revealExcluded",false).toBool()},{"followSymlinks",QSettings().value("index/followSymlinks",false).toBool()},{"memoryMiB",QSettings().value("index/memoryMiB",128).toInt()}};
    QStringList priority;for(int i=0;i<tabs.count();++i)priority.append(static_cast<Document*>(tabs.widget(i))->path);
    request.insert("verifyContentHashes", QSettings().value("index/verifyContentHashes",false).toBool());
    request.insert("priority",QJsonArray::fromStringList(priority));request.insert("throttleMs",QSettings().value("index/throttleMs",0).toInt());
    if(!indexService->start(request)){delete indexService;indexService=nullptr;indexTimer.stop();statusBar()->showMessage(tr("Could not start index worker"));}

}

void Window::createProject() {
        const auto root = QFileDialog::getExistingDirectory(this, tr("Project root"), activeRoot);
        if (root.isEmpty()) return;
        const auto output = QFileDialog::getSaveFileName(this, tr("Create project"), QDir(root).filePath("project.edx"),
                                                        tr("MyEd Project (*.edx)"));
        if (output.isEmpty()) return;
        const QDir anchor(QFileInfo(output).absolutePath());
        if (!writeDefinition(output, {{"schemaVersion", 1}, {"name", QFileInfo(root).fileName()},
                {"root", anchor.relativeFilePath(root)}, {"languages", QJsonObject{}},
                {"requirements", QJsonObject{}}, {"tasks", QJsonObject{}}})) return;
        auto next = projects;
        next.append(readProject(output));
        setProjects(next, next.size() - 1);
    }

void Window::saveProject() {
        const int row = projectsView.currentRow();
        if (row < 0 || row >= projects.size()) return;
        auto project = projects.at(row);
        if(project.file.isEmpty()){materializeProject(row);return;}
        bool accepted;
        auto name = QInputDialog::getText(this, tr("Save project"), tr("Project name"),
                                        QLineEdit::Normal, project.name, &accepted).trimmed();
        if (!accepted || name.isEmpty()) return;
        if(project.file.isEmpty()){projects[row].name=name;updateContext();return;}
        auto data = loadObject(project.file);
        if (data.isEmpty()) { problem(tr("Project definition is missing or invalid.")); return; }
        data.insert("name", name);
        if (writeDefinition(project.file, data)) {
            project.name = name;
            projects[row] = project;
            projectsView.item(row)->setText(name);
            updateContext();
        }
    }

void Window::saveWorkspace(bool create) {
        auto path = workspace;
        if (create || path.isEmpty())
            path = QFileDialog::getSaveFileName(this, tr("Save workspace"), QDir(activeRoot).filePath("workspace.edw"),
                                              tr("MyEd Workspace (*.edw)"));
        if (path.isEmpty()) return;
        auto data = loadObject(path);
        QJsonArray paths;
        const QDir anchor(QFileInfo(path).absolutePath());
        for (const auto &project : projects) if(!project.file.isEmpty()) paths.append(anchor.relativeFilePath(project.file));
        data.insert("schemaVersion", 1);
        data.insert("projects", paths);
        data.insert("temporaryProjects", temporaryProjectDefinitions(anchor));
        QJsonArray folders;for(const auto &root:workspaceRoots)folders.append(anchor.relativeFilePath(root));data.insert("folders",folders);
        if (!data.contains("name")) data.insert("name", QFileInfo(path).completeBaseName());
        if (writeDefinition(path, data)) {
            workspace = path;
            updateContext();
        }
    }

void Window::saveLayout() {
        bool accepted;
        const auto name = QInputDialog::getText(this, tr("Save layout"), tr("Layout name"),
                                              QLineEdit::Normal, {}, &accepted).trimmed();
        if (!accepted || name.isEmpty()) return;
        QSettings settings;
        auto layouts = settings.value("workspace/layouts").toMap();
        if (layouts.contains(name) && QMessageBox::question(this, tr("Replace layout"),
                tr("Replace the saved layout %1?").arg(name)) != QMessageBox::Yes) return;
        layouts.insert(name, saveState(1));
        settings.setValue("workspace/layouts", layouts);
    }

void Window::openLayout() {
        const auto layouts = QSettings().value("workspace/layouts").toMap();
        auto names = layouts.keys();
        const auto preset = tr("Development (default)");
        names.prepend(preset);
        bool accepted;
        const auto name = QInputDialog::getItem(this, tr("Open layout"), tr("Layout"),
                                              names, 0, false, &accepted);
        if (accepted) restoreState(name == preset ? defaultLayout : layouts.value(name).toByteArray(), 1);
    }

QJsonObject Window::loadObject(const QString &path) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly) || file.size() > 2 * 1024 * 1024) return {};
        return QJsonDocument::fromJson(file.readAll()).object();
    }

Project Window::readProject(const QString &path) {
        const auto data = loadObject(path);
        const auto name = data.value("name").toString();
        if (data.value("schemaVersion").toInt() != 1 || name.isEmpty()) return {};
        const QFileInfo definition(path);
        const QFileInfo root(definition.dir().absoluteFilePath(data.value("root").toString(".")));
        if (!root.isDir()) return {};
        QStringList folders;
        for (const auto &entry : data.value("folders").toArray()) {
            const auto folder = QFileInfo(definition.dir().absoluteFilePath(entry.toString())).canonicalFilePath();
            if (QFileInfo(folder).isDir() && folder != root.canonicalFilePath() && !folders.contains(folder)) folders.append(folder);
        }
        return {definition.canonicalFilePath(), name, root.canonicalFilePath(), folders, data.value("virtualFolders").toObject()};
    }

void Window::setProjects(const QList<Project> &next, int row) {
        const QSignalBlocker blocked(&projectsView);
        projects = next;
        projectsView.clear();
        for (const auto &project : projects)
            new QListWidgetItem(myEdFileIcon(project.file), project.name, &projectsView);
        if (row >= 0 && row < projects.size()) { standaloneFolder.clear(); projectsView.setCurrentRow(row); }
        updateContext();
    }

void Window::updateContext() {
        const int row = projectsView.currentRow();
        if (closeFolderAction) closeFolderAction->setEnabled(!standaloneFolder.isEmpty());
        if (closeWorkspaceAction) closeWorkspaceAction->setEnabled(!workspace.isEmpty()||!projects.isEmpty()||!workspaceRoots.isEmpty());
        if (closeProjectAction) closeProjectAction->setEnabled(row >= 0);
        activeRoot = !standaloneFolder.isEmpty() ? rootForFile(QDir(standaloneFolder).filePath("__myed_context__")) : row >= 0 ? projects[row].root : workspaceRoots.value(0);
        const auto explorerFolder=standaloneFolder.isEmpty()?activeRoot:standaloneFolder;
        if (activeRoot.isEmpty()) {
            tree.setRootIndex({});
            tree.setEnabled(false);
        } else {
            tree.setEnabled(true);
            tree.setRootIndex(model.setRootPath(explorerFolder));

        }
        workspaceView.clear();
        if (!workspace.isEmpty()) {
            auto *entry = new QListWidgetItem(myEdFileIcon(workspace), QFileInfo(workspace).fileName(), &workspaceView);
            entry->setData(Qt::UserRole, workspace);
        }
        for (int i = 0; i < projects.size(); ++i) {
            const auto &project = projects.at(i);
            auto *entry = new QListWidgetItem(myEdFileIcon(project.file), project.name, &workspaceView);
            entry->setData(Qt::UserRole + 1, i);
        }
        for (const auto &root : workspaceRoots) {
            auto *entry = new QListWidgetItem(myEdFileIcon(root), root, &workspaceView);
            entry->setData(Qt::UserRole + 2, root);
        }
        for (int i = 0; i < projects.size(); ++i) for (const auto &root : projects[i].folders) {
            auto *entry = new QListWidgetItem(myEdFileIcon(root), projects[i].name + " / " + root, &workspaceView);
            entry->setData(Qt::UserRole + 2, root);
            entry->setData(Qt::UserRole + 4, i);
        }
        for (int i=0;i<projects.size();++i) {
            const auto groups=loadObject(projects[i].file).value("virtualFolders").toObject();
            for(auto group=groups.begin();group!=groups.end();++group){
                auto *entry=new QListWidgetItem(projects[i].name+" / ["+group.key()+"]",&workspaceView);
                entry->setData(Qt::UserRole+3,group.key());entry->setData(Qt::UserRole+4,i);
                for(const auto &file:group.value().toArray()){
                    const auto path=QFileInfo(projects[i].file).dir().absoluteFilePath(file.toString());
                    auto *member=new QListWidgetItem(myEdFileIcon(path),"    "+QFileInfo(path).fileName(),&workspaceView);
                    member->setData(Qt::UserRole,path);member->setToolTip(path);
                }
            }
        }
        if(rootList){rootList->clear();rootList->addItems(workspaceRoots);}
        rebuildHierarchy();
        if(folderContextLabel) {
            QString owner=tr("Temporary project");
            for(const auto &project:projects)if(project.root==activeRoot || project.folders.contains(activeRoot)){owner=project.name;break;}
            folderContextLabel->setText(tr("Project: %1\nFolder: %2").arg(owner,explorerFolder.isEmpty()?tr("None"):explorerFolder));
            folderContextLabel->setToolTip(explorerFolder);
        }
        refreshProperties();
        refreshTaskExplorer();
        syncConsole();
        statusBar()->showMessage(activeRoot);
        indexWorkspace();
    }

static QDir recoveryFolder() {
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/recovery");
}

void Window::checkpoint(Document *doc) {
    if (!doc->isDirty()) { if (!doc->recoveryPath.isEmpty()) QFile::remove(doc->recoveryPath);doc->recoveryPath.clear(); doc->setProperty("checkpointHash", QVariant()); return; }
    if (!QSettings().value("recovery/enabled", true).toBool()) return;
    const auto text = doc->source->toPlainText();
    const auto hash = QCryptographicHash::hash(text.toUtf8()+doc->encodingName.toUtf8()+doc->lineEnding+(doc->utf8Bom?"bom":""), QCryptographicHash::Sha256);
    if (doc->property("checkpointHash").toByteArray() == hash) return;
    if (text.size() > 2 * 1024 * 1024) return;
    const auto folder = recoveryFolder();
    if (!QDir().mkpath(folder.absolutePath())) return;
    if (doc->recoveryPath.isEmpty())
        doc->recoveryPath = folder.filePath(QUuid::createUuid().toString(QUuid::WithoutBraces) + ".json");
    const auto bytes = QJsonDocument(QJsonObject{{"path", doc->path}, {"text", text}, {"encoding", doc->encodingName},
        {"eol", QString::fromLatin1(doc->lineEnding)}, {"bom", doc->utf8Bom}}).toJson(QJsonDocument::Compact);
    QSaveFile output(doc->recoveryPath);
    if (output.open(QIODevice::WriteOnly) && output.write(bytes) == bytes.size() && output.commit()) doc->setProperty("checkpointHash", hash);
}

void Window::recoverDocuments() {
    const auto folder = recoveryFolder();
    const auto paths = folder.entryList({"*.json"}, QDir::Files | QDir::NoSymLinks);
    if (paths.isEmpty()) return;
    recoveryCenter(false);
}

bool Window::writeDefinition(const QString &path, const QJsonObject &definition) {
        QSaveFile out(path);
        const auto data = QJsonDocument(definition).toJson();
        if (out.open(QIODevice::WriteOnly) && out.write(data) == data.size() && out.commit())
            return true;
        problem(out.errorString());
        return false;
    }
