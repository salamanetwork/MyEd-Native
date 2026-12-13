#include "extension_host.hpp"
#include "command_console.hpp"
#include <QApplication>
#include <QTemporaryDir>
#include <QEventLoop>
#include <iostream>
#ifdef Q_OS_WIN
#include <io.h>
#include <fcntl.h>
#endif

static void binaryStreams() {
#ifdef Q_OS_WIN
    _setmode(_fileno(stdin), _O_BINARY); _setmode(_fileno(stdout), _O_BINARY);
#endif
}
int runMockExtension(bool malformed) {
    binaryStreams(); std::string line;
    while (std::getline(std::cin, line)) {
        const auto message = QJsonDocument::fromJson(QByteArray::fromStdString(line)).object();
        const auto send = [](const QJsonObject &object) { const auto data = QJsonDocument(object).toJson(QJsonDocument::Compact); std::cout.write(data.constData(), data.size()); std::cout << '\n'; std::cout.flush(); };
        if (message.value("type").toString() == "initialize") {
            if (malformed) { std::cout << "{malformed}\n" << std::flush; continue; }
            send({{"type", "ready"}, {"apiVersion", 1}});
        } else if (message.value("type").toString() == "command") {
            if(qApp->arguments().contains("--ignore-commands"))continue;
            send({{"type", "panel"}, {"id", "info"}, {"text", "hello"}});
            send({{"type", "edit"}, {"requestId", message.value("requestId")}, {"text", message.value("context").toObject().value("selection").toString() + "!"}});
        }
    }
    return 0;
}
int runMockTask() {
    binaryStreams(); const std::string data((std::istreambuf_iterator<char>(std::cin)), {});
    std::cout << data << qgetenv("MYED_TEST_ENV").constData() << std::flush; return 7;
}
static bool spinUntil(const std::function<bool()> &done, int milliseconds = 5000) {
    if (done()) return true;
    QEventLoop loop; QTimer poll, timeout; poll.setInterval(20); timeout.setSingleShot(true);
    QObject::connect(&poll, &QTimer::timeout, &loop, [&] { if (done()) loop.quit(); });
    QObject::connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
    poll.start(); timeout.start(milliseconds); loop.exec(); return done();
}
int verifyExtensionsAndTasks(QApplication &app) {
    QTemporaryDir directory; if (!directory.isValid()) return 101;
    const QJsonObject object{{"apiVersion", 1}, {"id", "test"}, {"name", "Test Extension"}, {"program", QCoreApplication::applicationFilePath()},
        {"arguments", QJsonArray{"--mock-extension"}}, {"commands", QJsonArray{QJsonObject{{"id", "replace"}, {"title", "Replace"}}}},
        {"panels", QJsonArray{QJsonObject{{"id", "info"}, {"title", "Info"}}}}};
    ExtensionManifest manifest; QString error;
    if (!parseExtensionManifest(object, directory.path(), manifest, error)) return 102;
    auto invalid = object; invalid.insert("apiVersion", 999); ExtensionManifest ignored;
    if (parseExtensionManifest(invalid, directory.path(), ignored, error)) return 103;
    ExtensionHost host(manifest, &app); host.start(); if (!spinUntil([&] { return host.isReady(); })) return 104;
    QString edit, panel; qint64 reply = 0;
    host.edit = [&](qint64 id, const QString &text) { reply = id; edit = text; };
    host.panel = [&](const QString &, const QString &text, bool) { panel = text; };
    const auto request = host.invoke("replace", {{"selection", "abc"}});
    if (!request || !spinUntil([&] { return reply == request; }) || edit != "abc!" || panel != "hello") return 105;
    if (host.invoke("undeclared", {}) != 0) return 106;
    host.stop();
    manifest.arguments = {"--mock-extension", "bad"}; manifest.id = "bad-test";
    ExtensionHost bad(manifest, &app); QString status; bad.status = [&](const QString &text) { status = text; }; bad.start();
    if (!spinUntil([&] { return status.contains("Malformed"); }) || bad.isReady() || !QFileInfo::exists(bad.logPath())) return 107;
    QSettings settings; const auto old = settings.value("tasks/saveLogs");
    struct Restore { QVariant old; ~Restore() { if (old.isValid()) QSettings().setValue("tasks/saveLogs", old); else QSettings().remove("tasks/saveLogs"); } } restore{old};
    settings.setValue("tasks/saveLogs", true);
    CommandConsole console; console.directory = directory.path(); console.logDirectory = directory.path(); console.environment.insert("MYED_TEST_ENV", "env-value");
    QJsonObject record; console.completed = [&](const QJsonObject &value) { record = value; };
    if (!console.setInput("test-input\n") || !console.runProgram(QCoreApplication::applicationFilePath(), {"--mock-task"})) return 108;
    if (!spinUntil([&] { return !record.isEmpty(); }) || record.value("exitCode").toInt() != 7 || record.value("state").toString() != "finished" ||
        !console.output.toPlainText().contains("test-input\nenv-value")) return 109;
    QFile log(record.value("log").toString());
    if (!log.open(QIODevice::ReadOnly) || !log.readAll().contains("test-input\nenv-value")) return 110;
    return 0;
}
