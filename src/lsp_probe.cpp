#include "version.hpp"
#include <QApplication>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <cstdio>

int runMockLanguageServer(const QString &name);
int verifyLspHealth(QApplication &app);

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    const int mock = app.arguments().indexOf("--mock-lsp");
    if (mock >= 0)
        return runMockLanguageServer(app.arguments().value(mock + 1));
    QTemporaryDir settings;
    if (!settings.isValid())
        return 254;
    app.setOrganizationName("MyEdTests");
    app.setApplicationName("LspResilienceProbe");
    app.setApplicationVersion(MYED_VERSION);
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    QSettings::setPath(QSettings::IniFormat, QSettings::SystemScope, settings.path());
    QStandardPaths::setTestModeEnabled(true);
    const int result = verifyLspHealth(app);
    std::fprintf(stderr, "LSP resilience and completion probe: exit %d\n", result);
    return result;
}
