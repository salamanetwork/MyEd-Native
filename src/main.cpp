#include "window.hpp"
#include "version.hpp"

int runSmokeTests(QApplication &app, Window &window);

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("MyEd Native"));
    app.setApplicationVersion(QStringLiteral(MYED_VERSION));
    app.setOrganizationName(QStringLiteral("MyEd"));
    QFontDatabase::addApplicationFont(QCoreApplication::applicationDirPath() + "/fonts/FiraCode-Medium.ttf");
    loadSyntaxDefinitions();
    Window window;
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
