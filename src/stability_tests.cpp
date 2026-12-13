#include "extension_host.hpp"
#include "index_process.hpp"
#include "stability.hpp"
#include "window.hpp"
#include <QCheckBox>
#include <QDialog>
#include <QEventLoop>
#include <QFile>
#include <QKeyEvent>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QTimer>
#include <QTreeWidget>
#include <cstdio>
namespace {
bool wait(const std::function<bool()> &done, int ms = 6000) {
    if (done())
        return true;
    QEventLoop loop;
    QTimer poll, timeout;
    poll.setInterval(10);
    timeout.setSingleShot(true);
    QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
        if (done())
            loop.quit();
    });
    QObject::connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
    poll.start();
    timeout.start(ms);
    loop.exec();
    return done();
}
bool write(const QString &path, const QByteArray &bytes) {
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
}
} // namespace
int verifyStability(QApplication &app) {
    QTemporaryDir dir;
    if (!dir.isValid())
        return 201;
    QSettings settings;
    settings.setValue("editor/indentWidth", 8);
    settings.setValue("ui/commandLayout", QVariantMap{{"x", QVariantMap{{"menu", "Git"}}}});
    QString error;
    const auto backup = Stability::backupSettings(&error);
    if (backup.isEmpty())
        return 202;
    QSettings saved(backup, QSettings::IniFormat);
    if (saved.value("editor/indentWidth").toInt() != 8 || saved.value("ui/commandLayout").toMap().isEmpty())
        return 203;
    if (!Stability::prepareSettings(error) || settings.value("compat/settingsSchema").toInt() != 2)
        return 204;
    settings.setValue("compat/settingsSchema", 999);
    if (Stability::prepareSettings(error))
        return 205;
    settings.setValue("compat/settingsSchema", 2);
    settings.setValue("dockStateFlexibleRails", QByteArray("bad"));
    if (!Stability::resetLayout(error) || settings.contains("dockStateFlexibleRails") ||
        settings.value("editor/indentWidth").toInt() != 8)
        return 206;
    Stability::beginSession();
    if (!Stability::previousFailures().isEmpty())
        return 207;
    Stability::finishSession();
    for (int i = 0; i < 510; ++i)
        Stability::metric("fixture", i);
    if (Stability::performanceReport().value("samples").toArray().size() != 500)
        return 208;
    const QJsonArray releases{
        QJsonObject{{"tag_name", "v99.0.0"},
                    {"html_url", "https://github.com/salamanetwork/MyEd-Native/releases/tag/v99.0.0"},
                    {"prerelease", false}},
        QJsonObject{
            {"tag_name", "v100.0.0-preview"},
            {"html_url", "https://github.com/salamanetwork/MyEd-Native/releases/tag/v100.0.0-preview"},
            {"prerelease", true}},
        QJsonObject{{"tag_name", "v101.0.0"}, {"html_url", "https://evil.example/releases/tag/v101"}}};
    if (Stability::selectUpdates(releases, "stable", "0.8.0").size() != 1 ||
        Stability::selectUpdates(releases, "preview", "0.8.0").size() != 2 ||
        Stability::validReleaseUrl(
            QUrl("https://github.com@evil.example/salamanetwork/MyEd-Native/releases/a")))
        return 209;
    const auto payload = dir.filePath("sample.dat");
    write(payload, "original");
    const auto manifest = [&](const QString &name) {
        return QJsonDocument(
                   QJsonObject{{"schemaVersion", 1},
                               {"files",
                                QJsonArray{QJsonObject{
                                    {"path", name},
                                    {"sha256", QString::fromLatin1(QCryptographicHash::hash(
                                                                       "original", QCryptographicHash::Sha256)
                                                                       .toHex())}}}}})
            .toJson();
    };
    write(dir.filePath("integrity.json"), manifest("sample.dat"));
    if (Stability::integrityWorker(dir.path(), dir.filePath("result.json")) != 0)
        return 210;
    write(payload, "changed");
    if (Stability::integrityWorker(dir.path(), dir.filePath("result.json")) != 1)
        return 211;
    write(dir.filePath("integrity.json"), manifest("../escape"));
    if (Stability::integrityWorker(dir.path(), dir.filePath("result.json")) != 1)
        return 212;
    const QJsonObject object{{"apiVersion", 1},
                             {"id", "stability"},
                             {"name", "Stability fixture"},
                             {"program", QCoreApplication::applicationFilePath()},
                             {"arguments", QJsonArray{"--mock-extension"}},
                             {"commands", QJsonArray{QJsonObject{{"id", "replace"}, {"title", "Replace"}}}},
                             {"panels", QJsonArray{QJsonObject{{"id", "info"}, {"title", "Info"}}}}};
    ExtensionManifest manifestExtension;
    if (!parseExtensionManifest(object, dir.path(), manifestExtension, error))
        return 213;
    auto bad = object;
    bad.insert("minimumMyEdVersion", "999.0.0");
    if (parseExtensionManifest(bad, dir.path(), manifestExtension, error))
        return 214;
    if (!parseExtensionManifest(object, dir.path(), manifestExtension, error))
        return 215;
    ExtensionHost host(manifestExtension, &app);
    host.setAllowed({});
    bool completed = false, edited = false, panel = false;
    host.edit = [&](qint64, const QString &) {
        edited = true;
    };
    host.panel = [&](const QString &, const QString &, bool) {
        panel = true;
    };
    host.finished = [&](qint64) {
        completed = true;
    };
    host.start();
    if (!wait([&] {
            return host.isReady();
        }))
        return 216;
    if (!host.invoke("replace", {{"selection", "private"}}) || !wait([&] {
            return completed;
        }) ||
        edited || panel)
        return 217;
    host.stop();
    manifestExtension.commandMs = 200;
    manifestExtension.arguments = {"--mock-extension", "--ignore-commands"};
    ExtensionHost slow(manifestExtension, &app);
    slow.start();
    if (!wait([&] {
            return slow.isReady();
        }))
        return 218;
    slow.invoke("replace", {});
    if (!wait([&] {
            return slow.health().value("timeouts").toInt() > 0 && !slow.isReady();
        }))
        return 219;
    settings.setValue("files/largeFileThresholdKiB", 128);
    {
        Editor large(QString(140000, 'x'), nullptr);
        large.setLanguage("Python");
        if (!large.property("largeFileMode").toBool() || large.toPlainText().size() != 140000)
            return 224;
    }
    Stability::setSafeMode(true);
    Window window;
    window.show();
    window.restoreSession();
    app.processEvents();
    for (auto *p : window.findChildren<QProcess *>())
        if (p->state() != QProcess::NotRunning)
            return 220; // No automatic LSP/index launch.
    if (!window.verifyStabilityUi(app))
        return 225;
    auto *open = window.findChild<QAction *>();
    Q_UNUSED(open);
    window.close();
    Stability::setSafeMode(false);
#ifdef Q_OS_WIN
    QTemporaryDir dumpFolder;
    QProcess child;
    auto environment = QProcessEnvironment::systemEnvironment();
    environment.insert("QT_QPA_PLATFORM", "offscreen");
    child.setProcessEnvironment(environment);
    child.start(QCoreApplication::applicationFilePath(), {"--crash-fixture", dumpFolder.path()});
    if (!wait(
            [&] {
                return child.state() == QProcess::NotRunning;
            },
            12000))
        return 221;
    const auto dumps = QDir(dumpFolder.path()).entryInfoList({"*.dmp"}, QDir::Files);
    if (dumps.isEmpty() || dumps.first().size() < 100) {
        std::fprintf(stderr, "Crash fixture exit=%d status=%d stderr=%s\n", child.exitCode(),
                     int(child.exitStatus()), child.readAllStandardError().constData());
        for (const auto &error : QDir(dumpFolder.path()).entryInfoList({"*.error.txt"}, QDir::Files)) {
            QFile file(error.absoluteFilePath());
            if (file.open(QIODevice::ReadOnly))
                std::fprintf(stderr, "%s\n", file.readAll().constData());
        }
        return 222;
    }
#endif
    std::fprintf(stderr, "Stability checks passed: backups/schema, live-session exclusion, bounded metrics, "
                         "update channels, integrity tamper/path checks, extension "
                         "compatibility/permissions/timeout, diagnostic startup and Windows crash helper\n");
    return 0;
}

bool Window::verifyPerformance(QApplication &app) {
    QSettings().setValue("index/enabled", false);
    QSettings().setValue("lsp/autoStart", false);
    QTemporaryDir root;
    if (!root.isValid())
        return false;
    QStringList files;
    QHash<QString, QString> contents;
    for (const auto &ext : QStringList{"py", "rs", "js"}) {
        QString text;
        for (int i = 0; i < 2500; ++i)
            text += ext == "py"   ? QString("def function_%1(value):\n    return value + %1\n").arg(i)
                    : ext == "rs" ? QString("fn function_%1(value: i32) -> i32 { value + %1 }\n").arg(i)
                                  : QString("function function_%1(value) { return value + %1; }\n").arg(i);
        const auto path = root.filePath("large." + ext);
        if (!write(path, text.toUtf8()))
            return false;
        files.append(path);
        contents.insert(path, text);
    }
    for (const auto &path : files) {
        QElapsedTimer t;
        t.start();
        openFile(path);
        app.processEvents();
        if (!current() || current()->source->toPlainText() != contents.value(path) || t.elapsed() > 15000)
            return false;
    }
    for (int pass = 0; pass < 4; ++pass)
        for (const auto &path : files) {
            QElapsedTimer t;
            t.start();
            openFile(path);
            app.processEvents();
            Stability::metric("benchmark-cached-switch-ui", t.elapsed(), QFileInfo(path).suffix());
            if (t.elapsed() > 1500 || !current() || current()->source->toPlainText() != contents.value(path))
                return false;
        }
    QFile output("performance-baseline.json");
    if (!output.open(QIODevice::WriteOnly))
        return false;
    auto report = Stability::performanceReport();
    report.insert("fixture", "2500 functions each in Python/Rust/JavaScript; 4 cached-switch passes");
    report.insert("cachedSwitchLimitMs", 1500);
    output.write(QJsonDocument(report).toJson());
    return true;
}

bool Window::verifyStabilityUi(QApplication &app) {
    stabilityCenter();
    app.processEvents();
    QPointer<QDialog> center = findChild<QDialog *>("StabilityCenter");
    if (!center || center->isModal())
        return false;
    auto *tree = center->findChild<QCheckBox *>();
    if (!tree)
        return false;
    tree->setFocus();
    app.processEvents();
    auto *before = QApplication::focusWidget();
    QKeyEvent tab(QEvent::KeyPress, Qt::Key_Tab, Qt::NoModifier);
    QApplication::sendEvent(tree, &tab);
    app.processEvents();
    if (before && QApplication::focusWidget() == before)
        return false;
    QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(center, &escape);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    return !center;
}
