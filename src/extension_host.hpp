#pragma once
#include <QObject>
#include <QMap>
#include <QProcess>
#include <QTimer>
#include <QElapsedTimer>
#include <utility>
#include <QDateTime>
#include <QJsonObject>
#include <QJsonArray>
#include <QJsonDocument>
#include <QFile>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>
#include <QRegularExpression>
#include <QUuid>
#include <functional>

struct ExtensionManifest {
    QString id, name, program, directory;
    QStringList arguments;
    QMap<QString, QString> commands, panels;
};
inline bool parseExtensionManifest(const QJsonObject &object, const QString &directory, ExtensionManifest &manifest, QString &error) {
    const QRegularExpression identifier("^[A-Za-z][A-Za-z0-9._-]{0,63}$");
    if (object.value("apiVersion").toInt() != 1 || !identifier.match(object.value("id").toString()).hasMatch() ||
        !object.value("name").isString() || object.value("name").toString().isEmpty() || object.value("name").toString().size() > 100 ||
        object.value("program").toString().isEmpty() || object.value("program").toString().size() > 4096 || !object.value("arguments").isArray()) {
        error = "Invalid extension manifest or unsupported apiVersion."; return false;
    }
    ExtensionManifest next; next.id = object.value("id").toString(); next.name = object.value("name").toString(); next.program = object.value("program").toString(); next.directory = directory;
    for (const auto &argument : object.value("arguments").toArray()) {
        if (!argument.isString() || argument.toString().size() > 8192 || next.arguments.size() >= 128) { error = "Invalid extension arguments."; return false; }
        next.arguments.append(argument.toString());
    }
    for (const auto &field : {QString("commands"), QString("panels")}) {
        if (!object.value(field).isArray()) { error = "Commands and panels must be arrays."; return false; }
        auto &items = field == "commands" ? next.commands : next.panels;
        for (const auto &value : object.value(field).toArray()) {
            const auto item = value.toObject(); const auto id = item.value("id").toString(), title = item.value("title").toString();
            if (!identifier.match(id).hasMatch() || title.isEmpty() || title.size() > 100 || items.contains(id) || items.size() >= (field == "commands" ? 32 : 8)) {
                error = "Invalid, duplicate or excessive extension registration."; return false;
            }
            items.insert(id, title);
        }
    }
    manifest = next; error.clear(); return true;
}

class ExtensionHost : public QObject {
public:
    explicit ExtensionHost(ExtensionManifest manifest, QObject *parent) : QObject(parent), manifest(std::move(manifest)) {
        const auto folder = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/extension-logs"; QDir().mkpath(folder);
        logFile = QDir(folder).filePath(this->manifest.id + '_' + QUuid::createUuid().toString(QUuid::Id128).left(8) + ".log");
        connect(&process, &QProcess::started, this, [this] { write({{"type", "initialize"}, {"apiVersion", 1}, {"capabilities", QJsonArray{"commands", "panels", "selection-edit"}}}); startup.start(5000); });
        connect(&process, &QProcess::readyReadStandardOutput, this, [this] { const auto bytes = process.readAllStandardOutput(); if (!stopping) { buffer += bytes; read(); } });
        connect(&process, &QProcess::readyReadStandardError, this, [this] { log(QString::fromUtf8(process.readAllStandardError()).left(65536)); });
        connect(&process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError) { log(process.errorString()); if (!stopping && status) status(process.errorString()); });
        connect(&process, &QProcess::finished, this, [this](int code, QProcess::ExitStatus state) {
            ready = false; startup.stop(); log(QString("Exit %1, status %2").arg(code).arg(int(state))); if (availability) availability(false);
            const auto ids = pending.keys(); pending.clear(); for (auto id : ids) if (finished) finished(id);
        });
        startup.setSingleShot(true); connect(&startup, &QTimer::timeout, this, [this] { fail("Extension initialization timed out."); });
        watchdog.setInterval(1000); connect(&watchdog, &QTimer::timeout, this, [this] {
            const auto now = QDateTime::currentMSecsSinceEpoch();
            for (auto id : pending.keys()) if (now - pending.value(id) >= 10000) {
                pending.remove(id); write({{"type", "cancel"}, {"requestId", double(id)}});
                if (finished) finished(id); if (status) status("Extension command timed out.");
            }
        }); watchdog.start();
    }
    ~ExtensionHost() override { availability = {}; status = {}; finished = {}; stop(); }
    void start() {
        if (process.state() != QProcess::NotRunning) return;
        QString program = manifest.program;
        if (!QFileInfo(program).isAbsolute()) {
            const auto relative = QDir(manifest.directory).filePath(program);
            program = QFileInfo(relative).isFile() ? relative : QStandardPaths::findExecutable(program);
        }
        if (program.isEmpty()) { if (status) status("Extension executable not found."); return; }
        buffer.clear(); ready = false; stopping = false; process.setWorkingDirectory(manifest.directory); log("Starting " + program); process.start(program, manifest.arguments, QIODevice::ReadWrite);
    }
    void stop() {
        ready = false; stopping = true; startup.stop();
        const auto ids = pending.keys(); pending.clear(); for (auto id : ids) if (finished) finished(id);
        if (availability) availability(false); if (process.state() != QProcess::NotRunning) process.kill();
    }
    qint64 invoke(const QString &command, const QJsonObject &context) {
        if (!ready || !manifest.commands.contains(command) || pending.size() >= 16) return 0;
        const auto id = ++sequence; pending.insert(id, QDateTime::currentMSecsSinceEpoch());
        write({{"type", "command"}, {"requestId", double(id)}, {"command", command}, {"context", context}}); return id;
    }
    bool isReady() const { return ready; }
    QString logPath() const { return logFile; }
    ExtensionManifest manifest;
    std::function<void(bool)> availability;
    std::function<void(const QString &)> status;
    std::function<void(const QString &, const QString &, bool)> panel;
    std::function<void(qint64, const QString &)> edit;
    std::function<void(qint64, const QJsonValue &)> result;
    std::function<void(qint64)> finished;
private:
    QProcess process;
    QByteArray buffer;
    QTimer startup, watchdog;
    QString logFile;
    QHash<qint64, qint64> pending;
    qint64 sequence = 0;
    bool ready = false, stopping = false;
    void log(const QString &text) {
        if (QFileInfo(logFile).size() > 2 * 1024 * 1024) { QFile::remove(logFile + ".previous"); QFile::rename(logFile, logFile + ".previous"); }
        QFile file(logFile); if (file.open(QIODevice::Append)) file.write((QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs) + " " + text.left(65536) + '\n').toUtf8());
    }
    void fail(const QString &message) { log(message); if (status) status(message); stop(); buffer.clear(); }
    void write(const QJsonObject &object) { const auto data = QJsonDocument(object).toJson(QJsonDocument::Compact); if (data.size() <= 1024 * 1024) process.write(data + '\n'); }
    void read() {
        if (buffer.size() > 1024 * 1024) { fail("Extension message buffer exceeds 1 MiB."); return; }
        int count = 0; QElapsedTimer budget; budget.start();
        while (buffer.contains('\n') && count++ < 16 && budget.elapsed() < 4) {
            const int end = buffer.indexOf('\n'); const auto line = buffer.left(end); buffer.remove(0, end + 1);
            QJsonParseError error; const auto doc = QJsonDocument::fromJson(line, &error);
            if (error.error != QJsonParseError::NoError || !doc.isObject()) { fail("Malformed extension JSON message."); return; }
            const auto message = doc.object(); const auto type = message.value("type").toString();
            if (type == "ready") {
                if (message.value("apiVersion").toInt() != 1) { fail("Unsupported extension API version."); return; }
                ready = true; startup.stop(); if (availability) availability(true); continue;
            }
            if (!ready) { fail("Extension sent content before its ready handshake."); return; }
            if (type == "panel") {
                const auto id = message.value("id").toString(), text = message.value("text").toString();
                if (!manifest.panels.contains(id) || text.size() > 65536) { fail("Invalid extension panel update."); return; }
                if (panel) panel(id, text, message.value("format").toString() == "markdown");
                continue;
            }
            const auto id = qint64(message.value("requestId").toDouble());
            if (!pending.contains(id)) continue;
            if (type == "edit") {
                const auto text = message.value("text").toString(); if (text.size() > 65536) { fail("Extension edit exceeds 64 KiB."); return; }
                pending.remove(id); if (edit) edit(id, text); if (finished) finished(id);
            } else if (type == "result" || type == "error") {
                pending.remove(id); if (type == "error") log(message.value("message").toString());
                if (result) result(id, type == "error" ? message.value("message") : message.value("value")); if (finished) finished(id);
            }
        }
        if (buffer.contains('\n')) QTimer::singleShot(0, this, [this] { read(); });
    }
};
