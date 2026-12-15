#include "index_process.hpp"
#include "stability.hpp"
#include "version.hpp"
#include "window.hpp"
#include <QIcon>
#include <QMessageBox>
#include <QSettings>
#include <QTemporaryDir>

int runMockLanguageServer(const QString &name);
int runMockExtension(bool malformed);
int runMockTask();
int runMockDebugAdapter();

int runSmokeTests(QApplication &app, Window &window);

int main(int argc, char **argv) {
    if (argc == 3 && QByteArray(argv[1]) == "--index-worker") {
        QCoreApplication worker(argc, argv);
        return runIndexWorker(QString::fromLocal8Bit(argv[2]));
    }
    if (argc >= 2 && QByteArray(argv[1]) == "--crash-watch") {
        QCoreApplication worker(argc, argv);
        return Stability::crashWatch(worker.arguments().mid(2));
    }
    if (argc == 4 && QByteArray(argv[1]) == "--integrity-worker") {
        QCoreApplication worker(argc, argv);
        return Stability::integrityWorker(worker.arguments().value(2), worker.arguments().value(3));
    }
    if (argc == 5 && QByteArray(argv[1]) == "--inspect-index-cache") {
        QCoreApplication worker(argc, argv);
        const auto values = worker.arguments();
        const auto result = readIndexCache(values.value(2), values.value(3));
        QSaveFile out(values.value(4));
        const auto bytes = QJsonDocument(QJsonObject{{"root", values.value(2)},
                                                     {"status", result.status},
                                                     {"entries", result.files.size()},
                                                     {"invalidEntries", result.invalidEntries}})
                               .toJson();
        return out.open(QIODevice::WriteOnly) && out.write(bytes) == bytes.size() && out.commit() ? 0 : 2;
    }
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("MyEd Native"));
    app.setApplicationVersion(QStringLiteral(MYED_VERSION));
    app.setWindowIcon(QIcon(QStringLiteral(":/packaging/myed.ico")));
    app.setOrganizationName(QStringLiteral("MyEd"));
    QFontDatabase::addApplicationFont(QCoreApplication::applicationDirPath() + "/fonts/FiraCode-Medium.ttf");
    const int mock = app.arguments().indexOf("--mock-lsp");
    if (mock >= 0)
        return runMockLanguageServer(app.arguments().value(mock + 1));
    const int extension = app.arguments().indexOf("--mock-extension");
    if (extension >= 0)
        return runMockExtension(app.arguments().value(extension + 1) == "bad");
    if (app.arguments().contains("--mock-task"))
        return runMockTask();
    if (app.arguments().contains("--mock-dap"))
        return runMockDebugAdapter();
    std::unique_ptr<QTemporaryDir> smokeSettings;
    if (app.arguments().contains("--smoke") || app.arguments().contains("--hierarchy-smoke") || app.arguments().contains("--panel-smoke") ||
        app.arguments().contains("--followup-smoke") || app.arguments().contains("--lsp-health-smoke") ||
        (app.arguments().contains("--stability-smoke") || app.arguments().contains("--performance-smoke"))) {
        smokeSettings = std::make_unique<QTemporaryDir>();
        if (!smokeSettings->isValid())
            return 254;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, smokeSettings->path());
        QSettings::setPath(QSettings::IniFormat, QSettings::SystemScope, smokeSettings->path());
        app.setOrganizationName("MyEdTests");
        app.setApplicationName("NativeSmoke");
        QStandardPaths::setTestModeEnabled(true);
    }
    if (app.arguments().contains("--crash-fixture"))
        return Stability::crashFixture(app.arguments().value(app.arguments().indexOf("--crash-fixture") + 1),
                                       &app);
    const bool testing =
        app.arguments().contains("--smoke") || app.arguments().contains("--hierarchy-smoke") || app.arguments().contains("--panel-smoke") ||
        app.arguments().contains("--followup-smoke") || app.arguments().contains("--lsp-health-smoke") ||
        (app.arguments().contains("--stability-smoke") || app.arguments().contains("--performance-smoke"));
    if (!testing) {
        QString error;
        if (app.arguments().contains("--cancel-settings-restore"))
            Stability::cancelSettingsRestore();
        if (!app.arguments().contains("--safe-mode") &&
            !QSettings().value("startup/safeModeNext", false).toBool() &&
            !Stability::applyPendingSettingsRestore(error)) {
            QMessageBox::critical(nullptr, "Settings Restore", error);
            return 2;
        }
        if (!Stability::prepareSettings(error)) {
            QMessageBox::critical(nullptr, "Settings Compatibility", error);
            return 2;
        }
        Stability::setSafeMode(app.arguments().contains("--safe-mode") ||
                               QSettings().value("startup/safeModeNext", false).toBool());
        QSettings().remove("startup/safeModeNext");
        const auto failures = Stability::previousFailures();
        if (!failures.isEmpty() && QSettings().value("diagnostics/suggestSafeMode", true).toBool() &&
            !Stability::safeMode())
            Stability::setSafeMode(
                QMessageBox::question(
                    nullptr, "Previous Unclean Exit",
                    QString("The previous session did not close cleanly. This can follow a crash, force "
                            "close or power loss.\n%1\nOpen in diagnostic mode without session restoration, "
                            "custom syntax, automatic LSP or indexing?")
                        .arg(failures.join('\n')),
                    QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes) == QMessageBox::Yes);
        Stability::beginSession();
        if (QSettings().value("diagnostics/crashDumps", false).toBool())
            Stability::startCrashMonitor(Stability::dataFolder() + "/dumps", &app);
    }
    if (!Stability::safeMode())
        loadSyntaxDefinitions();
    if (app.arguments().contains("--lsp-health-smoke")) { extern int verifyLspHealth(QApplication &); return verifyLspHealth(app); }
    if (app.arguments().contains("--followup-smoke")) {
        extern int verifyStabilityFollowup(QApplication &);
        return verifyStabilityFollowup(app);
    }
    if (app.arguments().contains("--stability-smoke")) {
        extern int verifyStability(QApplication &);
        return verifyStability(app);
    }
    int result = 0;
    {
        Window window;
        Stability::startMonitor(&window);
        if(app.arguments().contains("--hierarchy-smoke")) return window.verifyHierarchy(app)?0:244;
        if (app.arguments().contains("--performance-smoke"))
            return window.verifyPerformance(app) ? 0 : 223;
        if (app.arguments().contains("--panel-smoke"))
            return window.verifyPanelPopups(app) ? 0 : 196;
        if (app.arguments().contains(QStringLiteral("--smoke")))
            return runSmokeTests(app, window);
        const bool earlyLayout = QSettings().value("startup/layoutBeforeShow", true).toBool();
        if (earlyLayout)
            window.restoreLayout();
        window.show();
        QTimer::singleShot(0, &window, [&window, earlyLayout] {
            if (!earlyLayout)
                window.restoreLayout();
            window.restoreSession();
        });
        result = app.exec();
    }
    if (!testing)
        Stability::finishSession();
    return result;
}
