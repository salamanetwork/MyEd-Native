#pragma once

#include "document.hpp"
#include "command_catalog.hpp"
#include "project_index.hpp"
#include "command_console.hpp"
#include "language_servers.hpp"
#include "terminal.hpp"
#include <QMainWindow>
#include <QDockWidget>
#include <QFileSystemModel>
#include <QTreeView>
#include <QTreeWidget>
#include <QListWidget>
#include <QDirIterator>
#include <QPointer>
#include <memory>

class QCheckBox;
class QComboBox;
class QFileSystemWatcher;
class QMenu;
class QToolBar;
class ExtensionHost;
class DapClient;
class TaskGraphRunner;
class TestExplorer;
class IndexProcess;
struct DiskWatchState;

struct Project { QString file; QString name; QString root; QStringList folders; QJsonObject virtualFolders; };

QIcon myEdFileIcon(const QString &path);

class MyEdFileSystemModel : public QFileSystemModel {
public:
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
};

class Window : public QMainWindow {
public:
    Window();
    ~Window() override;

    void restoreLayout();

    void restoreSession(bool manual = false);

    void closeFolder();

    void closeWorkspace();

    void closeProject();

    bool verifyContexts();
    bool verifyHierarchy(QApplication &app);
    bool verifyWindowTools();
    bool verifyPanelPopups(QApplication &app);
    bool verifyRefinedUx(QApplication &app);
    bool verifyPerformance(QApplication &app);
    bool verifyStabilityUi(QApplication &app);
    bool verifyMaintenanceUi(QApplication &app);

    Document *current() const { return static_cast<Document *>(tabs.currentWidget()); }
    bool loadWorkspace(const QString &path, bool report = true);

protected:
    void closeEvent(QCloseEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    QTabWidget tabs;
    QSplitter *editorWorkspace = nullptr;
    QList<QPair<QString, int>> closedTabs;
    QPointer<Document> pinnedSplit;
    QTreeView tree;
    MyEdFileSystemModel model;
    QListWidget projectsView, workspaceView, taskView; // Compatibility selection models, not visible panels.
    QTreeWidget projectHierarchy, workspaceHierarchy, propertiesView;
    QDockWidget *propertiesDock = nullptr;
    QLabel *folderContextLabel = nullptr;
    QTimer propertiesTimer;
    QString hierarchyStamp, propertiesPath, propertiesKind, propertiesProjectRoot;
    QSet<QString> hierarchyLoaded;
    QHash<QString, quint64> hierarchyJobs;
    quint64 hierarchyJobSerial = 0;
    int propertiesProject = -1;
    void materializeProject(int project);
    void newExplorerEntry(const QString &folder, bool directory);
    void setupHierarchy();
    void rebuildHierarchy();
    void populateHierarchyFolder(QTreeWidgetItem *item);
    void openFolderContext(const QString &path, int mode = -1, int project = -1);
    void showProperties(const QString &path, const QString &kind = {}, int project = -1);
    void refreshProperties();
    QJsonArray temporaryProjectDefinitions(const QDir &anchor) const;
    void restoreTemporaryProjects(const QJsonArray &definitions, const QDir &anchor);
    CommandConsole console;
    TerminalPanel terminal;
    QDockWidget *folderDock;
    QDockWidget *terminalDock;
    QAction *closeFolderAction = nullptr;
    QAction *closeWorkspaceAction = nullptr;
    QAction *closeProjectAction = nullptr;
    QList<Project> projects;
    QStringList workspaceRoots;
    QListWidget *rootList = nullptr;
    QString workspace;
    QString standaloneFolder;
    QString activeRoot;
    QLabel editorStatus;
    QDialog *searchDock = nullptr;
    QLineEdit *queryEdit = nullptr;
    QCheckBox *caseCheck = nullptr, *wordCheck = nullptr, *regexCheck = nullptr;
    QLabel *searchFeedback = nullptr;
    QTreeWidget symbols, problems;
    QPointer<Editor> hoverEditor;
    quint64 hoverId = 0;
    int hoverPosition = -1;
    quint64 completionId = 0, completionGeneration = 0;
    int completionPosition = -1;
    QPointer<Editor> completionEditor;
    QString indexRoot;
    QHash<QString, QSet<QString>> projectSymbols;
    IndexProcess *indexService=nullptr;
    QPlainTextEdit *indexStatus=nullptr;
    QStringList indexEvents;
    std::shared_ptr<std::atomic_bool> indexCancel;
    std::shared_ptr<std::atomic_int> indexProgress;
    QString runningIndexRoot;
    QTimer indexTimer;

    void setupExplorerActions();
    void addFolderToProject(const QString &path);
    void addWorkspaceTools(QMenu *tools);
    void applyProjectEditorSettings(Document *doc);
    QVariantMap effectiveEditorSettings(const QString &path, QMap<QString,QString> *sources = nullptr) const;
    void showEffectiveEditorSettings();
    void configureRootEditor();
    void discoverProjectTools();
    void configureWslProject();
    QString rootForFile(const QString &path) const;
    QFileSystemWatcher *projectWatcher = nullptr;
    QTimer indexWatchDebounce,indexSafetyPoll;
    void indexWorkspace();
    void scanWorkspace();
    void cancelProjectIndex();
    QAction *menuBarToggle = nullptr;
    QLabel parameterHelp;
    QDockWidget *parametersDock = nullptr;
    QPointer<Editor> signatureEditor;
    int signaturePosition = -1;
    quint64 signatureId = 0;
    void requestSignature(bool explicitRequest);
    void selectSyntax(const QString &language);
    void importSyntax();
    void transformSelection(const std::function<QString(QString)> &transform);
    void showGit(const QString &initialOperation = {});
    void showGitConflict(const QString &root, const QString &relative);
    void refreshGitMarkers();
    QString gitMarkerStamp;
    QTimer gitMarkerTimer;
    bool gitMarkerBusy = false;
    void findReferences();
    void requestRename();
    bool previewRename(const QJsonObject &response);
    void showReferences(const QJsonArray &locations);
    void addRecoveryTools(QMenu *file, QMenu *tools);
    void recoveryCenter(bool history = false);
    void sessionBrowser();
    void reviewExternalChange(Document *doc);
    void rememberEditorState(Document *doc);
    void restoreEditorState(Document *doc);
    void configureRecovery();
    QTimer recoverySweep, diskWatchTimer;
    QHash<QString,QByteArray> externalChanges;
    QHash<QString,QString> diskStamps;
    std::shared_ptr<DiskWatchState> diskWatch;
    void checkpoint(Document *doc);
    void recoverDocuments();
    void runProjectTask(bool build, bool configure = false);
    void runTaskCommand(const QString &command, const QByteArray &input = {});
    void addTestTools(QMenu *tools);
    void importCoverage();
    QHash<QString,QMap<int,int>> coverageData;
    void addDebugTools(QMenu *tools);
    void showDebugPanel();
    void configureDebug();
    void startDebug(bool attach = false);
    void debugCommand(const QString &command);
    void syncBreakpoints(const std::function<void()> &done = {});
    void registerDebugDocument(Document *doc);
    void refreshDebugStack(int thread);
    void refreshDebugVariables(int frame);
    void refreshDebugWatches();
    void addDebugVariables(QTreeWidgetItem *parent, const QJsonArray &values, int parentReference);
    DapClient *debugger = nullptr;
    QTreeWidget *debugStack = nullptr, *debugVariables = nullptr, *debugWatches = nullptr;
    QPlainTextEdit *debugOutput = nullptr;
    QDockWidget *debugDock = nullptr;
    QComboBox *debugThreads = nullptr;
    int debugThread = 0, debugFrame = 0, debugGeneration = 0, debugWatchGeneration = 0;
    QString debugRoot;
    bool debugAttached = false, debugStopped = false, debugConfigured = false;
    void addTaskFlowTools(QMenu *tools);
    void taskFlowDialog();
    TaskGraphRunner *taskGraph = nullptr;
    QJsonArray taskDiagnostics;
    void addTaskTools(QMenu *tools);
    void configureProjectRuntime();
    void runCurrentWithRuntime(const QByteArray &input);
    void configureTaskLogDirectory();
    QString namedTasksKey() const;
    void refreshTaskExplorer();
    void addNamedTask();
    void runNamedTask(QListWidgetItem *item);
    void quickOpen(bool palette = false, const QString &initial = {}, bool searchContents = false);
    QPointer<QDialog> quickPopup;
    void compareDocument(const QString &base);
    void showComparison(Document *doc, const QString &previous, const QString &title, bool review);
    void newWorkspaceFile();
    void splitWithFile();
    void webSearch();
    void showProjectSearch();
    void configureShortcuts(bool interactive);
    void snippetLibrary(bool project);
    static QList<QPointer<Window>> &windowRegistry();
    void addLayoutTools(QMenu *file, QMenu *view);
    void applyTabGroup(const QString &group);
    bool transferTab(Document *doc, Window *target);
    QString displayProfileKey() const;
    void togglePresentation(bool enabled);
    void toggleFocusEditor(bool enabled);
    QString activeTabGroup = "*";
    QPointer<Document> draggedTab, focusedDocument;
    QPoint tabDragOrigin;
    bool presentationMode = false, editorMaximized = false, presentationMenu = true;
    QByteArray focusLayout, presentationLayout;
    QMap<QToolBar *, bool> presentationToolbars;
    QMap<QDockWidget *, bool> presentationPanels, focusPanels;
    void addInsightTools(QMenu *go, QMenu *view, QMenu *lsp, QMenu *tools);
    void updateInsight();
    void recordNavigation();
    void moveNavigation(int direction);
    void languageTool(const QString &tool);
    void showLocations(const QJsonValue &value, const QString &title, bool peek);
    void showServerDashboard();
    void completionPreferences();
    void configureLanguageFeatures();
    void showCodeActions(const QString &kind = {});
    void chooseCodeAction(const QJsonObject &action);
    void formatCode(bool changedOnly);
    void previewText(Document *doc, const QString &before, const QString &after, const QString &title);
    void showAdvancedSearch();
    void pinSearchResults(QTreeWidget *rows);
    QTabWidget *searchResultTabs = nullptr;
    void showWorkspaceSymbols();
    QLabel *breadcrumbLabel = nullptr;
    QToolBar *breadcrumbBar = nullptr;
    struct NavPoint { QPointer<Document> document; QString path; int position = 0; };
    QList<NavPoint> navigation;
    int navigationIndex = -1;
    bool replayNavigation = false;
    QTimer insightTimer;
    QString hintFingerprint;
    QJsonArray currentDiagnostics;
    void addTextOperations(QMenu *edit);
    void addProjectTools(QMenu *file, QMenu *tools);
    void projectReport(int kind);
    void moveLinkedFile();
    void batchRenameFiles();
    void compareFolders();
    QMenu *extensionsMenu = nullptr;
    QHash<QString, QPointer<ExtensionHost>> extensions;
    void addExtensionTools(QMenu *tools);
    void loadExtension();
    void stopExtensions();
    QTreeWidget *markdownContents = nullptr;
    QDockWidget *markdownContentsDock = nullptr;
    void addDocumentTools(QMenu *file, QMenu *view, QMenu *tools);
    void showMarkdownContents();
    void refreshMarkdownContents();
    void editMarkdownTable();
    void printDocument(bool preview, bool selection, bool pdf);
    void addContentTools(QMenu *file, QMenu *edit, QMenu *tools);
    void addDataTools(QMenu *file, QMenu *edit, QMenu *tools);
    void addFileInspectionTools(QMenu *file, QMenu *tools);
    void renameMarkupTag();
    void previewCsv();
    void openCsv();
    void inspectArchive();
    void addEditingTools(QMenu *file, QMenu *edit, QMenu *view);
    void addEditorMenus(QMenu *file, QMenu *edit, QMenu *view, QMenu *lsp, QMenu *terminalMenu);
    LanguageServers outline;
    QString outlineKind;
    QPalette defaultPalette;
    QFont defaultFont;
    QByteArray defaultLayout;

    void applyAppearance();
    QFont codeFont() const;
    void zoomUi(int step);
    QList<EditorCommand> commandCatalog;
    QList<QPointer<QMenu>> commandStateMenus;
    bool catalogReady=false;
    QTimer commandStateTimer;
    void refineUserExperience();
    void rebuildCommandMenus();
    void refreshCommandStates();
    void registerCommand(QAction *action,const QString &key,const QString &category={},const QString &title={});
    void commandCenter(const QString &category={});
    void menuEditor();
    void languagePicker();
    void panelSwitcher();
    void githubConnection();
    void editGitIgnore();
    void repositoryConnection();
    void addStabilityCommands();
    void localSettingsBackups();
    void indexCacheMaintenance();
    void stabilityCenter();
    void updatesCenter();
    QJsonObject lastIndexReport;
    void preferences();
    void addNextBatchTools(QMenu *settings,QMenu *tools);
    void settingsCenter();
    void themeEditor();
    void languageAppearance();
    void applyLanguageAppearance(Document *doc);
    void showIndexStatus();
    void explorerOperations();
    void applyStyle();
    void showFind();
    void findNext(bool backwards = false);

    bool writeDefinition(const QString &path, const QJsonObject &definition);
    void createProject();
    void saveProject();
    void saveWorkspace(bool create = false);
    void saveLayout();
    void openLayout();
    static QString languageId(const Document *doc);
    static QString serverKey(const Document *doc);
    void startLanguageServer(bool interactive = true);
    void scheduleLanguageServer();
    void configureServer();
    QString serverRoot(const Document *doc) const;
    void refreshOutline(bool clear = true);
    QLineEdit symbolFilter;
    void filterSymbols();
    void renderSymbols(const QJsonArray &values);
    quint64 symbolRenderGeneration = 0;
    void addSymbols(const QJsonArray &values, QTreeWidgetItem *parent = nullptr, int depth = 0);
    void showDiagnostics(const QJsonArray &entries);
    void requestDefinition(bool declaration = false);
    void displayDefinition(const QJsonValue &result);
    void navigateSymbol(QTreeWidgetItem *item);
    void navigatePosition(int line, int column);

    QDockWidget *dock(const QString &title, QWidget *content, Qt::DockWidgetArea area);
    static QJsonObject loadObject(const QString &path);
    static Project readProject(const QString &path);
    void setProjects(const QList<Project> &next, int row = -1);
    void updateContext();
    QVariantMap captureEditors() const;
    void restoreEditors(const QVariantMap &state);
    void namedSession(bool save);
    void showTerminal();
    void syncConsole();
    void problem(const QString &message);
    void addDocument(const QString &path, const QString &text);
    void updateEditorStatus();
    void label(Document *doc);
    void showAbout();
    void updateTitle();
    void openFile(const QString &path, bool report = true);
    bool save(Document *doc, bool as = false);
    bool confirm(Document *doc);
    bool confirmDocuments(const QList<Document *> &documents);
    void closeTabs(bool keepCurrent);
    void closeTab(int index, bool confirmChanges = true);
    void setMode(bool source, bool preview);
};
