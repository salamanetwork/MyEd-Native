#include "index_process.hpp"
#include "window.hpp"
#include "version.hpp"
#include <QIcon>
#include <QTemporaryDir>
#include <QSettings>

int runMockLanguageServer(const QString &name);
int runMockExtension(bool malformed);
int runMockTask();
int runMockDebugAdapter();

int runSmokeTests(QApplication &app, Window &window);

int main(int argc, char **argv) {
    if(argc==3 && QByteArray(argv[1])=="--index-worker"){QCoreApplication worker(argc,argv);return runIndexWorker(QString::fromLocal8Bit(argv[2]));}
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("MyEd Native"));
    app.setApplicationVersion(QStringLiteral(MYED_VERSION));
    app.setWindowIcon(QIcon(QStringLiteral(":/packaging/myed.ico")));
    app.setOrganizationName(QStringLiteral("MyEd"));
    QFontDatabase::addApplicationFont(QCoreApplication::applicationDirPath() + "/fonts/FiraCode-Medium.ttf");
    const int mock = app.arguments().indexOf("--mock-lsp");
    if (mock >= 0) return runMockLanguageServer(app.arguments().value(mock + 1));
    const int extension = app.arguments().indexOf("--mock-extension");
    if (extension >= 0) return runMockExtension(app.arguments().value(extension + 1) == "bad");
    if (app.arguments().contains("--mock-task")) return runMockTask();
    if (app.arguments().contains("--mock-dap")) return runMockDebugAdapter();
    std::unique_ptr<QTemporaryDir> smokeSettings;
    if(app.arguments().contains("--smoke") || app.arguments().contains("--panel-smoke")){smokeSettings=std::make_unique<QTemporaryDir>();if(!smokeSettings->isValid())return 254;QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,smokeSettings->path());QSettings::setPath(QSettings::IniFormat,QSettings::SystemScope,smokeSettings->path());app.setOrganizationName("MyEdTests");app.setApplicationName("NativeSmoke");QStandardPaths::setTestModeEnabled(true);}
    loadSyntaxDefinitions();
    Window window;
    if(app.arguments().contains("--panel-smoke"))return window.verifyPanelPopups(app)?0:196;
    if (app.arguments().contains(QStringLiteral("--smoke"))) return runSmokeTests(app, window);
    const bool earlyLayout = QSettings().value("startup/layoutBeforeShow", true).toBool();
    if (earlyLayout) window.restoreLayout();
    window.show();
    QTimer::singleShot(0, &window, [&window, earlyLayout] {
        if (!earlyLayout) window.restoreLayout();
        window.restoreSession();
    });
    return app.exec();
}
