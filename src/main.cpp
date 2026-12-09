#include <QAction>
#include <QCloseEvent>
#include <QSignalBlocker>
#include <QStringConverter>
#include <QTextCursor>
#include <QUrl>
#include <QApplication>
#include <QDir>
#include <QDockWidget>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFileSystemModel>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QListWidget>
#include <QMainWindow>
#include <QMenu>
#include <QKeySequence>
#include <QMenuBar>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QSaveFile>
#include <QSplitter>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTextBrowser>
#include <QTextDocument>
#include <QTimer>
#include <QTreeView>
#include <QVBoxLayout>

class CommandConsole : public QWidget {
public:
    explicit CommandConsole(QWidget *parent = nullptr) : QWidget(parent) {
        auto *layout = new QVBoxLayout(this);
        output.setReadOnly(true);
        output.document()->setMaximumBlockCount(4000);
        input.setPlaceholderText(tr("Enter a command"));
        layout->addWidget(&output);
        layout->addWidget(&input);
        process.setProcessChannelMode(QProcess::MergedChannels);
        connect(&input, &QLineEdit::returnPressed, this, [this] {
            if (run(input.text()))
                input.clear();
        });
        connect(&process, &QProcess::readyRead, this, [this] { drain(); });
        connect(&process, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
            drain();
            output.appendPlainText(status == QProcess::NormalExit
                ? tr("Exited with code %1").arg(code) : tr("Process stopped"));
            input.setEnabled(true);
            input.setFocus();
        });
        connect(&process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart) {
                output.appendPlainText(process.errorString());
                input.setEnabled(true);
            }
        });
    }

    bool run(const QString &command) {
        if (command.trimmed().isEmpty() || process.state() != QProcess::NotRunning)
            return false;
#ifdef Q_OS_WIN
        const auto shell = QStandardPaths::findExecutable(QStringLiteral("powershell.exe"));
        const QStringList arguments{QStringLiteral("-NoLogo"), QStringLiteral("-NoProfile"),
            QStringLiteral("-NonInteractive"), QStringLiteral("-Command"),
            QStringLiteral("[Console]::OutputEncoding = [Text.Encoding]::UTF8; ") + command};
#else
        const QString shell = QStringLiteral("/bin/sh");
        const QStringList arguments{QStringLiteral("-c"), command};
#endif
        if (shell.isEmpty()) {
            output.appendPlainText(tr("PowerShell could not be located."));
            return false;
        }
        decoder.resetState();
        output.appendPlainText(QStringLiteral("> ") + command);
        input.setEnabled(false);
        process.setWorkingDirectory(directory);
        process.start(shell, arguments, QIODevice::ReadOnly);
        return true;
    }

    void stop() { if (process.state() != QProcess::NotRunning) process.kill(); }
    void focusInput() { input.setFocus(); }
    QString directory;
    QProcess process;
    QPlainTextEdit output;

private:
    QLineEdit input;
    QStringDecoder decoder{QStringDecoder::Utf8};
    void drain() {
        auto cursor = output.textCursor();
        cursor.movePosition(QTextCursor::End);
        const QString text = decoder(process.readAll());
        cursor.insertText(text);
        output.setTextCursor(cursor);
    }
};

class Document : public QSplitter {
public:
    explicit Document(const QString &file, const QString &text) : path(file) {
        source = new QPlainTextEdit(text, this);
        preview = new QTextBrowser(this);
        preview->setOpenExternalLinks(false);
        addWidget(source);
        addWidget(preview);
        if (!path.isEmpty())
            preview->document()->setBaseUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath() + '/'));
        preview->hide();
        connect(source, &QPlainTextEdit::textChanged, this, [this] {
            if (preview->isVisible()) refresh();
        });
    }
    void refresh() { preview->setMarkdown(source->toPlainText()); }
    bool markdown() const {
        return QStringList{QStringLiteral("md"), QStringLiteral("markdown"), QStringLiteral("mdown")}
            .contains(QFileInfo(path).suffix().toLower());
    }
    QString path;
    QByteArray lineEnding = "\n";
    bool utf8Bom = false;
    QPlainTextEdit *source;
    QTextBrowser *preview;
};

struct Project { QString file; QString name; QString root; };

class Window : public QMainWindow {
public:
    Window() {
        resize(1130, 760);
        setWindowTitle(QStringLiteral("MyEd Native"));
        setCentralWidget(&tabs);
        tabs.setTabsClosable(true);
        tabs.setMovable(true);
        connect(&tabs, &QTabWidget::tabCloseRequested, this, [this](int index) { closeTab(index); });
        connect(&tabs, &QTabWidget::currentChanged, this, [this] {
            syncConsole();
            updateTitle();
        });
        tree.setModel(&model);
        model.setReadOnly(true);
        model.setFilter(QDir::AllEntries | QDir::NoDotAndDotDot);
        for (int i = 1; i < model.columnCount(); ++i) tree.hideColumn(i);
        connect(&tree, &QTreeView::doubleClicked, this, [this](const QModelIndex &index) {
            if (!model.isDir(index)) openFile(model.filePath(index));
        });
        auto *folders = dock(tr("Files"), &tree, Qt::LeftDockWidgetArea);
        folders->hide();
        folderDock = folders;
        auto *projectsDock = dock(tr("Projects"), &projectsView, Qt::LeftDockWidgetArea);
        connect(&projectsView, &QListWidget::currentRowChanged, this, [this] { updateContext(); });
        terminalDock = dock(tr("Command Console"), &console, Qt::BottomDockWidgetArea);
        terminalDock->hide();

        auto *file = menuBar()->addMenu(tr("&File"));
        file->addAction(tr("&New"), QKeySequence::New, this, [this] { addDocument({}, {}); });
        file->addAction(tr("&Open File…"), QKeySequence::Open, this, [this] {
            const auto name = QFileDialog::getOpenFileName(this, tr("Open File"));
            if (!name.isEmpty()) openFile(name);
        });
        file->addAction(tr("&Save"), QKeySequence::Save, this, [this] { if (current()) save(current()); });
        file->addAction(tr("Save &As…"), QKeySequence::SaveAs, this, [this] { if (current()) save(current(), true); });
        file->addAction(tr("Close Tab"), QKeySequence::Close, this, [this] { closeTab(tabs.currentIndex()); });

        auto *work = menuBar()->addMenu(tr("&Workspace"));
        work->addAction(tr("Open Folder…"), this, [this] {
            const auto path = QFileDialog::getExistingDirectory(this, tr("Open Folder"));
            if (!path.isEmpty()) { standaloneFolder = path; updateContext(); }
        });
        closeFolderAction = work->addAction(tr("Close Folder"), this, [this] { closeFolder(); });
        work->addSeparator();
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
        view->addAction(tr("Source"), this, [this] { setMode(true, false); });
        view->addAction(tr("Markdown Preview"), this, [this] { setMode(false, true); });
        view->addAction(tr("Markdown Split"), this, [this] { setMode(true, true); });
        auto *tools = menuBar()->addMenu(tr("&Terminal"));
        tools->addAction(tr("Open Terminal"), this, [this] {
            syncConsole();
            terminalDock->show();
            console.focusInput();
        });
        tools->addAction(tr("Stop Command"), this, [this] { console.stop(); });
        tools->addAction(tr("Close Terminal"), this, [this] { console.stop(); terminalDock->hide(); });
        addDocument({}, {});
    }

    void closeFolder() {
        standaloneFolder.clear();
        updateContext();
    }

    void closeWorkspace() {
        if (workspace.isEmpty()) return;
        workspace.clear();
        setProjects({});
    }

    void closeProject() {
        const auto row = projectsView.currentRow();
        if (row < 0) return;
        auto next = projects;
        next.removeAt(row);
        setProjects(next, qMin(row, int(next.size()) - 1));
    }

    bool verifyContexts() {
        QTemporaryDir fixture;
        const QDir dir(fixture.path());
        if (!fixture.isValid() || !dir.mkdir("project") || !dir.mkdir("folder")) return false;
        QFile project(dir.filePath("test.edx"));
        if (!project.open(QIODevice::WriteOnly)) return false;
        project.write(R"({"schemaVersion":1,"name":"Test","root":"project"})");
        project.close();
        QFile work(dir.filePath("test.edw"));
        if (!work.open(QIODevice::WriteOnly)) return false;
        work.write(R"({"schemaVersion":1,"projects":["test.edx"]})");
        work.close();
        if (!loadWorkspace(work.fileName())) return false;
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

    Document *current() const { return static_cast<Document *>(tabs.currentWidget()); }
    bool loadWorkspace(const QString &path) {
        const auto data = loadObject(path);
        if (data.value("schemaVersion").toInt() != 1 || !data.value("projects").isArray()) {
            problem(tr("Invalid workspace: %1").arg(path));
            return false;
        }
        const QDir anchor(QFileInfo(path).absolutePath());
        QList<Project> next;
        for (const auto &entry : data.value("projects").toArray()) {
            const auto project = readProject(anchor.absoluteFilePath(entry.toString()));
            if (project.root.isEmpty()) {
                problem(tr("Invalid project in workspace: %1").arg(entry.toString()));
                return false;
            }
            next.append(project);
        }
        workspace = path;
        setProjects(next, 0);
        return true;
    }

protected:
    void closeEvent(QCloseEvent *event) override {
        for (int i = 0; i < tabs.count(); ++i)
            if (!confirm(static_cast<Document *>(tabs.widget(i)))) { event->ignore(); return; }
        console.stop();
        event->accept();
    }

private:
    QTabWidget tabs;
    QTreeView tree;
    QFileSystemModel model;
    QListWidget projectsView;
    CommandConsole console;
    QDockWidget *folderDock;
    QDockWidget *terminalDock;
    QAction *closeFolderAction = nullptr;
    QAction *closeWorkspaceAction = nullptr;
    QAction *closeProjectAction = nullptr;
    QList<Project> projects;
    QString workspace;
    QString standaloneFolder;
    QString activeRoot;

    QDockWidget *dock(const QString &title, QWidget *content, Qt::DockWidgetArea area) {
        auto *panel = new QDockWidget(title, this);
        panel->setWidget(content);
        addDockWidget(area, panel);
        return panel;
    }
    static QJsonObject loadObject(const QString &path) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly) || file.size() > 2 * 1024 * 1024) return {};
        return QJsonDocument::fromJson(file.readAll()).object();
    }
    static Project readProject(const QString &path) {
        const auto data = loadObject(path);
        const auto name = data.value("name").toString();
        if (data.value("schemaVersion").toInt() != 1 || name.isEmpty()) return {};
        const QFileInfo definition(path);
        const QFileInfo root(definition.dir().absoluteFilePath(data.value("root").toString(".")));
        if (!root.isDir()) return {};
        return {definition.canonicalFilePath(), name, root.canonicalFilePath()};
    }
    void setProjects(const QList<Project> &next, int row = -1) {
        const QSignalBlocker blocked(&projectsView);
        projects = next;
        projectsView.clear();
        for (const auto &project : projects) projectsView.addItem(project.name);
        if (row >= 0 && row < projects.size()) projectsView.setCurrentRow(row);
        updateContext();
    }
    void updateContext() {
        const int row = projectsView.currentRow();
        if (closeFolderAction) closeFolderAction->setEnabled(!standaloneFolder.isEmpty());
        if (closeWorkspaceAction) closeWorkspaceAction->setEnabled(!workspace.isEmpty());
        if (closeProjectAction) closeProjectAction->setEnabled(row >= 0);
        activeRoot = !standaloneFolder.isEmpty() ? standaloneFolder : row >= 0 ? projects[row].root : QString{};
        if (activeRoot.isEmpty()) {
            tree.setRootIndex({});
            tree.setEnabled(false);
            folderDock->hide();
        } else {
            tree.setEnabled(true);
            tree.setRootIndex(model.setRootPath(activeRoot));
            folderDock->show();
        }
        syncConsole();
        statusBar()->showMessage(activeRoot);
    }
    void syncConsole() {
        console.directory = activeRoot;
        if (console.directory.isEmpty() && current() && !current()->path.isEmpty())
            console.directory = QFileInfo(current()->path).absolutePath();
        if (console.directory.isEmpty()) console.directory = QDir::homePath();
    }
    void problem(const QString &message) { QMessageBox::warning(this, tr("MyEd Native"), message); }
    void addDocument(const QString &path, const QString &text) {
        auto *doc = new Document(path, text);
        const auto index = tabs.addTab(doc, tr("Untitled"));
        tabs.setCurrentIndex(index);
        connect(doc->source->document(), &QTextDocument::modificationChanged, this, [this, doc] { label(doc); });
        label(doc);
        doc->source->setFocus();
    }
    void label(Document *doc) {
        const auto name = doc->path.isEmpty() ? tr("Untitled") : QFileInfo(doc->path).fileName();
        tabs.setTabText(tabs.indexOf(doc), name + (doc->source->document()->isModified() ? "*" : ""));
        updateTitle();
    }
    void updateTitle() {
        setWindowTitle(current() ? tabs.tabText(tabs.currentIndex()) + QStringLiteral(" — MyEd Native")
                                 : QStringLiteral("MyEd Native"));
    }
    void openFile(const QString &path) {
        QFileInfo info(path);
        const auto canonical = info.canonicalFilePath();
        for (int i = 0; i < tabs.count(); ++i) {
            if (!canonical.isEmpty() && static_cast<Document *>(tabs.widget(i))->path == canonical) {
                tabs.setCurrentIndex(i);
                return;
            }
        }
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly) || file.size() > 8 * 1024 * 1024) {
            problem(tr("Could not read file, or it exceeds 8 MiB: %1").arg(path));
            return;
        }
        const auto bytes = file.readAll();
        QStringDecoder decode(QStringDecoder::Utf8);
        const QString text = decode(bytes);
        if (decode.hasError() || text.contains(QChar::Null)) {
            problem(tr("Only UTF-8 text files are supported by this build."));
            return;
        }
        const auto index = tabs.count() == 1 && current()->path.isEmpty()
            && current()->source->document()->isEmpty() && !current()->source->document()->isModified() ? 0 : -1;
        if (index == 0) closeTab(index);
        addDocument(canonical, text);
        current()->utf8Bom = bytes.startsWith("\xef\xbb\xbf");
        if (bytes.contains("\r\n")) current()->lineEnding = "\r\n";
        else if (bytes.contains('\r')) current()->lineEnding = "\r";
    }
    bool save(Document *doc, bool as = false) {
        auto path = doc->path;
        if (as || path.isEmpty()) path = QFileDialog::getSaveFileName(this, tr("Save File"), path);
        if (path.isEmpty()) return false;
        QSaveFile file(path);
        auto bytes = doc->source->toPlainText().toUtf8();
        if (doc->lineEnding != "\n") bytes.replace("\n", doc->lineEnding);
        if (doc->utf8Bom) bytes.prepend("\xef\xbb\xbf");
        if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
            problem(file.errorString());
            return false;
        }
        doc->path = QFileInfo(path).canonicalFilePath();
        doc->preview->document()->setBaseUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath() + '/'));
        doc->source->document()->setModified(false);
        label(doc);
        syncConsole();
        return true;
    }
    bool confirm(Document *doc) {
        if (!doc->source->document()->isModified()) return true;
        const auto answer = QMessageBox::question(this, tr("Unsaved Changes"),
            tr("Save changes to %1?").arg(tabs.tabText(tabs.indexOf(doc))),
            QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
        return answer == QMessageBox::Discard || (answer == QMessageBox::Save && save(doc));
    }
    void closeTab(int index) {
        auto *doc = static_cast<Document *>(tabs.widget(index));
        if (doc && confirm(doc)) { tabs.removeTab(index); doc->deleteLater(); }
    }
    void setMode(bool source, bool preview) {
        auto *doc = current();
        if (!doc || (preview && !doc->markdown())) return;
        doc->source->setVisible(source);
        doc->preview->setVisible(preview);
        if (preview) doc->refresh();
    }
};

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("MyEd Native"));
    Window window;
    if (app.arguments().contains(QStringLiteral("--smoke"))) {
        if (!window.verifyContexts()) return 5;
        CommandConsole console;
        if (console.process.state() != QProcess::NotRunning || !console.output.toPlainText().isEmpty())
            return 1;
#ifdef Q_OS_WIN
        const auto command = QStringLiteral("Write-Output ('MYED_' + 'COMMAND_OK')");
#else
        const auto command = QStringLiteral("printf 'MYED_%s' COMMAND_OK");
#endif
        if (!console.run(command)) return 2;
        QObject::connect(&console.process, &QProcess::finished, &app, [&](int code) {
            app.exit(code == 0 && console.output.toPlainText().count(QStringLiteral("MYED_COMMAND_OK")) == 1 ? 0 : 3);
        });
        QTimer::singleShot(8000, &app, [&] { console.stop(); app.exit(4); });
        return app.exec();
    }
    window.show();
    return app.exec();
}
