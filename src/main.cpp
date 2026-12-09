#include <QLabel>
#include <QAbstractItemView>
#include <QCompleter>
#include <QDesktopServices>
#include <QFontDatabase>
#include <QKeyEvent>
#include <QPainter>
#include <QRegularExpression>
#include <QStringListModel>
#include <QSyntaxHighlighter>
#include <QTextBlock>
#include <QWheelEvent>
#include <QXmlStreamReader>
#include <QAction>
#include <QCloseEvent>
#include <QSignalBlocker>
#include <QSettings>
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

class Syntax : public QSyntaxHighlighter {
public:
    explicit Syntax(QTextDocument *document) : QSyntaxHighlighter(document) {}
    void setLanguage(const QString &language) { kind = language; rehighlight(); }
    static QStringList keywords(const QString &kind) {
        if (kind == "C/C++") return QStringLiteral("alignas auto bool break case catch char class concept const constexpr continue co_await co_return co_yield decltype default delete do double else enum explicit extern float for friend if inline int long namespace new noexcept nullptr operator private protected public requires return short signed sizeof static struct switch template this throw try typedef typename union unsigned using virtual void volatile while").split(' ');
        if (kind == "Python") return QStringLiteral("and as assert async await break class continue def del elif else except False finally for from global if import in is lambda None nonlocal not or pass raise return True try while with yield").split(' ');
        if (kind == "Perl") return QStringLiteral("my our local sub use require if elsif else unless while foreach for last next return package print say die warn").split(' ');
        if (kind == "JSON") return {"true", "false", "null"};
        return {};
    }
protected:
    void highlightBlock(const QString &line) override {
        setCurrentBlockState(0);
        if (kind == "Text") return;
        const bool dark = qApp->palette().color(QPalette::Base).lightness() < 128;
        const QColor key(dark ? "#9fb9ff" : "#4332aa");
        const QColor value(dark ? "#b4d997" : "#246330");
        const QColor comment(dark ? "#a5aeb8" : "#596573");
        auto apply = [&](const QRegularExpression &pattern, const QColor &color) {
            auto matches = pattern.globalMatch(line);
            while (matches.hasNext()) {
                const auto m = matches.next();
                setFormat(m.capturedStart(), m.capturedLength(), color);
            }
        };
        if (kind == "Markdown") {
            apply(QRegularExpression(R"(^\s{0,3}#{1,6}\s.*$)"), key);
            apply(QRegularExpression(R"(`[^`]+`|\[[^\]]+\]\([^)]+\))"), value);
            return;
        }
        if (kind == "XML") {
            apply(QRegularExpression(R"(</?[\w:.-]+|/?>|\b[\w:.-]+(?=\s*=))"), key);
            apply(QRegularExpression(R"rx("[^"]*"|'[^']*')rx"), value);
            return;
        }
        static const QRegularExpression words(R"(\b[A-Za-z_][A-Za-z_0-9]*\b)");
        static const QRegularExpression numbers(R"(\b\d+(?:\.\d+)?\b)");
        const auto reserved = keywords(kind);
        auto tokens = words.globalMatch(line);
        while (tokens.hasNext()) {
            const auto word = tokens.next();
            if (reserved.contains(word.captured())) setFormat(word.capturedStart(), word.capturedLength(), key);
        }
        apply(numbers, key);
        const bool cpp = kind == "C/C++";
        const bool hash = kind == "Python" || kind == "Perl";
        for (qsizetype pos = 0; pos < line.size();) {
            if (cpp && ((pos == 0 && previousBlockState() == 1) || line.mid(pos, 2) == "/*")) {
                const bool continued = pos == 0 && previousBlockState() == 1;
                const auto end = line.indexOf("*/", continued ? pos : pos + 2);
                if (end < 0) {
                    setFormat(pos, line.size() - pos, comment);
                    setCurrentBlockState(1);
                    break;
                }
                setFormat(pos, end + 2 - pos, comment);
                pos = end + 2;
            } else if ((cpp && line.mid(pos, 2) == "//") || (hash && line[pos] == '#')) {
                setFormat(pos, line.size() - pos, comment);
                break;
            } else if (line[pos] == '"' || line[pos] == '\'') {
                const auto quote = line[pos];
                const auto start = pos++;
                while (pos < line.size()) {
                    const auto character = line[pos++];
                    if (character == quote) break;
                    if (character == '\\' && pos < line.size()) ++pos;
                }
                setFormat(start, pos - start, value);
            } else {
                ++pos;
            }
        }
        if (line.isEmpty() && cpp && previousBlockState() == 1) setCurrentBlockState(1);
    }
private:
    QString kind = "Text";
};

class Editor : public QPlainTextEdit {
public:
    Editor(const QString &text, QWidget *parent) : QPlainTextEdit(text, parent) {
        auto font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
        font.setPointSize(12);
        setFont(font);
        setLineWrapMode(QPlainTextEdit::NoWrap);
        setTabStopDistance(fontMetrics().horizontalAdvance(' ') * 4);
        gutter.setObjectName("lineNumberGutter");
        connect(this, &QPlainTextEdit::blockCountChanged, this, [this] { updateGutter(); });
        connect(this, &QPlainTextEdit::updateRequest, this, [this](const QRect &, int) { gutter.update(); });
        connect(this, &QPlainTextEdit::cursorPositionChanged, this, [this] { markLine(); });
        completion.setWidget(this);
        completion.setCaseSensitivity(Qt::CaseInsensitive);
        completion.setModel(&suggestions);
        connect(&completion, QOverload<const QString &>::of(&QCompleter::activated), this,
                [this](const QString &word) {
                    auto cursor = textCursor();
                    cursor.select(QTextCursor::WordUnderCursor);
                    cursor.insertText(word);
                    setTextCursor(cursor);
                });
        highlighter = new Syntax(document());
        updateGutter();
        markLine();
    }

    void setLanguage(const QString &kind) {
        highlighter->setLanguage(kind);
        suggestions.setStringList(Syntax::keywords(kind));
    }

    void adjustZoom(int amount) {
        const int next = qBound(-6, zoom + amount, 24);
        if (next != zoom) zoomIn(next - zoom);
        zoom = next;
        updateGutter();
    }

    void setDirection(Qt::LayoutDirection direction) {
        auto option = document()->defaultTextOption();
        option.setTextDirection(direction);
        document()->setDefaultTextOption(option);
        viewport()->update();
    }

    int zoom = 0;

protected:
    void resizeEvent(QResizeEvent *event) override {
        QPlainTextEdit::resizeEvent(event);
        updateGutter();
    }

    void wheelEvent(QWheelEvent *event) override {
        if (event->modifiers().testFlag(Qt::ControlModifier) && event->angleDelta().y()) {
            adjustZoom(event->angleDelta().y() > 0 ? 1 : -1);
            event->accept();
        } else QPlainTextEdit::wheelEvent(event);
    }

    void keyPressEvent(QKeyEvent *event) override {
        if (completion.popup()->isVisible()) {
            switch (event->key()) {
            case Qt::Key_Enter: case Qt::Key_Return: case Qt::Key_Tab:
            case Qt::Key_Backtab: case Qt::Key_Escape:
                event->ignore();
                return;
            default: break;
            }
        }
        if (event->key() == Qt::Key_Space && event->modifiers() == Qt::ControlModifier) {
            auto cursor = textCursor();
            cursor.select(QTextCursor::WordUnderCursor);
            completion.setCompletionPrefix(cursor.selectedText());
            if (completion.completionCount()) {
                auto rect = cursorRect();
                rect.setWidth(260);
                completion.complete(rect);
            }
            return;
        }
        QPlainTextEdit::keyPressEvent(event);
    }

private:
    class Gutter : public QWidget {
    public:
        explicit Gutter(Editor *editor) : QWidget(editor), owner(editor) {}
    protected:
        void paintEvent(QPaintEvent *) override { owner->paintNumbers(this); }
    private:
        Editor *owner;
    };
    Gutter gutter{this};
    QStringListModel suggestions;
    QCompleter completion;
    Syntax *highlighter;

    void updateGutter() {
        const auto width = 14 + fontMetrics().horizontalAdvance('9') * QString::number(blockCount()).size();
        if (viewportMargins().left() != width) setViewportMargins(width, 0, 0, 0);
        const auto area = contentsRect();
        gutter.setGeometry(area.left(), area.top(), width, area.height());
        gutter.update();
    }

    void paintNumbers(QWidget *target) {
        QPainter painter(target);
        painter.fillRect(target->rect(), palette().alternateBase());
        painter.setFont(font());
        auto block = firstVisibleBlock();
        while (block.isValid()) {
            const auto bounds = blockBoundingGeometry(block).translated(contentOffset());
            if (bounds.top() > target->height()) break;
            if (block.isVisible()) {
                const bool active = block.blockNumber() == textCursor().blockNumber();
                painter.setPen(palette().color(active ? QPalette::Text : QPalette::PlaceholderText));
                painter.drawText(0, int(bounds.top()), target->width() - 6, fontMetrics().height(),
                                 Qt::AlignRight, QString::number(block.blockNumber() + 1));
            }
            block = block.next();
        }
    }

    void markLine() {
        QTextEdit::ExtraSelection line;
        line.format.setBackground(palette().alternateBase());
        line.format.setProperty(QTextFormat::FullWidthSelection, true);
        line.cursor = textCursor();
        line.cursor.clearSelection();
        setExtraSelections({line});
        gutter.update();
    }
};

class Document : public QSplitter {
public:
    explicit Document(const QString &file, const QString &text) : path(file) {
        source = new Editor(text, this);
        preview = new QTextBrowser(this);
        preview->setOpenLinks(false);
        connect(preview, &QTextBrowser::anchorClicked, this, [](const QUrl &url) {
            if (url.scheme() == "https" || url.scheme() == "http") QDesktopServices::openUrl(url);
        });
        setLanguage(detect(path));
        previewRefresh.setSingleShot(true);
        previewRefresh.setInterval(150);
        connect(&previewRefresh, &QTimer::timeout, this, [this] { refresh(); });
        addWidget(source);
        addWidget(preview);
        if (!path.isEmpty())
            preview->document()->setBaseUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath() + '/'));
        preview->hide();
        connect(source, &QPlainTextEdit::textChanged, this, [this] {
            if (!preview->isHidden()) previewRefresh.start();
        });
    }
    static QString detect(const QString &path) {
        const auto ext = QFileInfo(path).suffix().toLower();
        if (QStringList{"md", "markdown", "mdown"}.contains(ext)) return "Markdown";
        if (QStringList{"edx", "edw", "json"}.contains(ext)) return "JSON";
        if (QStringList{"xml", "xsd", "svg"}.contains(ext)) return "XML";
        if (QStringList{"cpp", "cc", "c", "hpp", "h", "cxx", "hxx"}.contains(ext)) return "C/C++";
        if (ext == "py" || ext == "pyw") return "Python";
        if (ext == "pl" || ext == "pm") return "Perl";
        return "Text";
    }
    void setLanguage(const QString &next) { language = next; source->setLanguage(next); }
    bool canPreview() const { return language == "Markdown" || language == "JSON" || language == "XML"; }
    void refresh() {
        const auto text = source->toPlainText();
        if (language == "Markdown") {
            preview->setMarkdown(text);
        } else if (language == "JSON") {
            QJsonParseError error;
            const auto doc = QJsonDocument::fromJson(text.toUtf8(), &error);
            preview->setPlainText(error.error == QJsonParseError::NoError
                ? QString::fromUtf8(doc.toJson(QJsonDocument::Indented))
                : tr("JSON parse error: %1").arg(error.errorString()));
        } else if (language == "XML") {
            QXmlStreamReader xml(text);
            while (!xml.atEnd()) xml.readNext();
            preview->setPlainText(xml.hasError()
                ? tr("XML parse error on line %1: %2").arg(xml.lineNumber()).arg(xml.errorString())
                : text);
        }
    }
    QString language;
    QTimer previewRefresh;
    QString path;
    QByteArray lineEnding = "\n";
    bool utf8Bom = false;
    Editor *source;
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
            updateEditorStatus();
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

        auto *edit = menuBar()->addMenu(tr("&Edit"));
        edit->addAction(tr("Undo"), QKeySequence::Undo, this, [this] { if (current()) current()->source->undo(); });
        edit->addAction(tr("Redo"), QKeySequence::Redo, this, [this] { if (current()) current()->source->redo(); });
        edit->addAction(tr("Find…"), QKeySequence::Find, this, [this] {
            if (!current()) return;
            bool accepted = false;
            const auto query = QInputDialog::getText(this, tr("Find"), tr("Text to find"),
                QLineEdit::Normal, searchText, &accepted);
            if (accepted && !query.isEmpty()) { searchText = query; findNext(); }
        });
        edit->addAction(tr("Find next"), QKeySequence::FindNext, this, [this] { findNext(); });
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
        view->addAction(tr("Document Preview"), this, [this] { setMode(false, true); });
        view->addAction(tr("Source + Preview"), this, [this] { setMode(true, true); });
        view->addSeparator();
        auto *direction = view->addMenu(tr("Text direction"));
        direction->addAction(tr("Automatic"), this, [this] { if (current()) current()->source->setDirection(Qt::LayoutDirectionAuto); });
        direction->addAction(tr("Left to right"), this, [this] { if (current()) current()->source->setDirection(Qt::LeftToRight); });
        direction->addAction(tr("Right to left"), this, [this] { if (current()) current()->source->setDirection(Qt::RightToLeft); });
        auto *language = view->addMenu(tr("Syntax language"));
        for (const auto &name : QStringList{"Text", "Markdown", "JSON", "XML", "C/C++", "Python", "Perl"}) {
            language->addAction(name, this, [this, name] {
                if (auto *doc = current()) {
                    doc->setLanguage(name);
                    if (!doc->canPreview()) setMode(true, false);
                    else if (!doc->preview->isHidden()) doc->refresh();
                    updateEditorStatus();
                }
            });
        }
        view->addAction(tr("Increase editor text"), QKeySequence::ZoomIn, this, [this] { if (current()) current()->source->adjustZoom(1); });
        view->addAction(tr("Decrease editor text"), QKeySequence::ZoomOut, this, [this] { if (current()) current()->source->adjustZoom(-1); });
        auto *tools = menuBar()->addMenu(tr("&Terminal"));
        tools->addAction(tr("Open Terminal"), this, [this] {
            syncConsole();
            terminalDock->show();
            console.focusInput();
        });
        tools->addAction(tr("Stop Command"), this, [this] { console.stop(); });
        tools->addAction(tr("Close Terminal"), this, [this] { console.stop(); terminalDock->hide(); });
        statusBar()->addPermanentWidget(&editorStatus);
        addDocument({}, {});
    }

    void restoreSession() {
        QSettings settings;
        restoreGeometry(settings.value("geometry").toByteArray());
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
        updateContext();
        for (const auto &file : settings.value("files").toStringList()) {
            if (QFileInfo(file).isFile()) openFile(file, false);
        }
        const int index = settings.value("activeTab", 0).toInt();
        if (index >= 0 && index < tabs.count()) tabs.setCurrentIndex(index);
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
    bool loadWorkspace(const QString &path, bool report = true) {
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
        workspace = path;
        setProjects(next, 0);
        return true;
    }

protected:
    void closeEvent(QCloseEvent *event) override {
        for (int i = 0; i < tabs.count(); ++i)
            if (!confirm(static_cast<Document *>(tabs.widget(i)))) { event->ignore(); return; }
        QSettings settings;
        settings.setValue("geometry", saveGeometry());
        settings.setValue("folder", standaloneFolder);
        settings.setValue("workspace", workspace);
        QStringList savedPaths;
        QStringList projectPaths;
        for (const auto &project : projects) projectPaths.append(project.file);
        int selected = 0;
        for (int i = 0; i < tabs.count(); ++i) {
            const auto *doc = static_cast<Document *>(tabs.widget(i));
            if (doc->path.isEmpty()) continue;
            if (i == tabs.currentIndex()) selected = savedPaths.size();
            savedPaths.append(doc->path);
        }
        settings.setValue("files", savedPaths);
        settings.setValue("projects", projectPaths);
        settings.setValue("activeTab", selected);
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
    QLabel editorStatus;
    QString searchText;

    void findNext() {
        auto *doc = current();
        if (!doc || searchText.isEmpty()) return;
        doc->source->setFocus();
        auto *editor = doc->source;
        const auto start = editor->textCursor();
        if (editor->find(searchText)) return;
        editor->moveCursor(QTextCursor::Start);
        if (!editor->find(searchText)) {
            editor->setTextCursor(start);
            statusBar()->showMessage(tr("Text not found"), 2500);
        }
    }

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
        connect(doc->source, &QPlainTextEdit::cursorPositionChanged, this, [this] { updateEditorStatus(); });
        connect(doc->source, &QPlainTextEdit::selectionChanged, this, [this] { updateEditorStatus(); });
        label(doc);
        doc->source->setFocus();
    }
    void updateEditorStatus() {
        const auto *doc = current();
        if (!doc) { editorStatus.clear(); return; }
        const auto cursor = doc->source->textCursor();
        editorStatus.setText(tr("%1   |   Ln %2, Col %3   |   %4 selected   |   UTF-8")
            .arg(doc->language).arg(cursor.blockNumber() + 1).arg(cursor.positionInBlock() + 1)
            .arg(qAbs(cursor.anchor() - cursor.position())));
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
    void openFile(const QString &path, bool report = true) {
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
            if (report) problem(tr("Could not read file, or it exceeds 8 MiB: %1").arg(path));
            return;
        }
        const auto bytes = file.readAll();
        QStringDecoder decode(QStringDecoder::Utf8);
        const QString text = decode(bytes);
        if (decode.hasError() || text.contains(QChar::Null)) {
            if (report) problem(tr("Only UTF-8 text files are supported by this build."));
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
        const auto previousPath = doc->path;
        doc->path = QFileInfo(path).canonicalFilePath();
        if (QFileInfo(previousPath).suffix() != QFileInfo(doc->path).suffix()) {
            doc->setLanguage(Document::detect(doc->path));
            if (!doc->canPreview()) setMode(true, false);
        }
        updateEditorStatus();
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
        if (!doc || (preview && !doc->canPreview())) return;
        doc->source->setVisible(source);
        doc->preview->setVisible(preview);
        if (preview) doc->refresh();
    }
};

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("MyEd Native"));
    app.setOrganizationName(QStringLiteral("MyEd"));
    Window window;
    if (app.arguments().contains(QStringLiteral("--smoke"))) {
        if (!window.verifyContexts()) return 5;
        Document json("settings.json", "{\"enabled\":true}");
        json.refresh();
        if (!json.canPreview() || !json.preview->toPlainText().contains("\"enabled\": true")) return 6;
        Document cpp("sample.cpp", "int main() { return 0; }");
        if (cpp.canPreview() || cpp.language != "C/C++") return 7;
        cpp.source->adjustZoom(1);
        if (cpp.source->zoom != 1) return 8;
        cpp.source->setDirection(Qt::RightToLeft);
        if (cpp.source->document()->defaultTextOption().textDirection() != Qt::RightToLeft) return 9;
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
    QTimer::singleShot(0, &window, [&window] { window.restoreSession(); });
    return app.exec();
}
