#pragma once
#include "process_tree.hpp"
#include "project_index.hpp"
#include <QCoreApplication>
#include <QJsonDocument>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QTimer>
#include <iostream>
#include <thread>

inline QJsonObject indexResultJson(const ProjectIndexResult &r) {
    QJsonObject words;
    for (auto i = r.words.cbegin(); i != r.words.cend(); ++i) {
        QJsonArray a;
        for (const auto &w : i.value())
            a.append(w);
        words.insert(i.key(), a);
    }
    return {{"words", words},
            {"files", r.files},
            {"hashedFiles", r.hashedFiles},
            {"hashedBytes", double(r.hashedBytes)},
            {"verified", r.verified},
            {"parsed", r.parsed},
            {"changedDuringRead", r.changedDuringRead},
            {"estimatedBytes", double(r.estimatedBytes)},
            {"roots", r.roots},
            {"reasons", QJsonArray::fromStringList(r.reasons)},
            {"reused", r.reused},
            {"skipped", r.skipped},
            {"canceled", r.canceled},
            {"error", r.error},
            {"directories", QJsonArray::fromStringList(r.directories.values())},
            {"watchedFiles", QJsonArray::fromStringList(r.watchedFiles)}};
}
inline ProjectIndexResult indexResultFromJson(const QJsonObject &o) {
    ProjectIndexResult r;
    r.files = o.value("files").toInt();
    r.hashedFiles = o.value("hashedFiles").toInt();
    r.hashedBytes = qint64(o.value("hashedBytes").toDouble());
    r.verified = o.value("verified").toInt();
    r.parsed = o.value("parsed").toInt();
    r.changedDuringRead = o.value("changedDuringRead").toInt();
    r.estimatedBytes = qint64(o.value("estimatedBytes").toDouble());
    r.roots = o.value("roots").toArray();
    for (const auto &v : o.value("reasons").toArray())
        r.reasons.append(v.toString());
    r.reused = o.value("reused").toInt();
    r.skipped = o.value("skipped").toInt();
    r.canceled = o.value("canceled").toBool();
    r.error = o.value("error").toString();
    const auto words = o.value("words").toObject();
    for (auto i = words.begin(); i != words.end(); ++i)
        for (const auto &w : i.value().toArray())
            r.words[i.key()].insert(w.toString());
    for (const auto &v : o.value("directories").toArray())
        r.directories.insert(v.toString());
    for (const auto &v : o.value("watchedFiles").toArray())
        r.watchedFiles.append(v.toString());
    return r;
}
inline int runIndexWorker(const QString &requestPath) {
    QFile request(requestPath);
    if (!request.open(QIODevice::ReadOnly) || request.size() > 1024 * 1024)
        return 2;
    const auto o = QJsonDocument::fromJson(request.readAll()).object();
    if (o.isEmpty())
        return 3;
    indexPolicy().memoryBytes = qBound<qint64>(
        16 * 1024 * 1024, o.value("memoryMiB").toInt(128) * qint64(1024 * 1024), 1024LL * 1024 * 1024);
    indexPolicy().priority = o.value("priority").toArray().toVariantList();
    indexPolicy().throttleMs = qBound(0, o.value("throttleMs").toInt(), 20);
    indexPolicy().pausePath = o.value("pausePath").toString();
    indexPolicy().followSymlinks = o.value("followSymlinks").toBool();
    indexPolicy().verifyContentHashes = o.value("verifyContentHashes").toBool();
    QHash<QString, QString> languages;
    const auto l = o.value("languages").toObject();
    for (auto i = l.begin(); i != l.end(); ++i)
        languages.insert(i.key(), i.value().toString());
    QStringList excluded;
    for (const auto &v : o.value("excluded").toArray())
        excluded.append(v.toString());
    auto cancel = std::make_shared<std::atomic_bool>(false);
    auto progress = std::make_shared<std::atomic_int>(0);
    std::atomic_bool done = false;
    const auto cancelPath = o.value("cancelPath").toString();
    std::thread monitor([&] {
        while (!done.load()) {
            if (!cancelPath.isEmpty() && QFileInfo::exists(cancelPath))
                cancel->store(true);
            std::cout << progress->load() << std::endl;
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    });
    ProjectIndexResult r;
    try {
        r = buildWorkspaceIndex(o.value("roots").toString(), o.value("cache").toString(), languages, excluded,
                                o.value("honorGit").toBool(), o.value("reveal").toBool(), cancel, progress);
    } catch (const std::exception &e) {
        r.error = QString::fromUtf8(e.what());
    }
    done = true;
    monitor.join();
    QSaveFile result(o.value("output").toString());
    const auto bytes = QJsonDocument(indexResultJson(r)).toJson(QJsonDocument::Compact);
    const bool saved =
        result.open(QIODevice::WriteOnly) && result.write(bytes) == bytes.size() && result.commit();
    if (saved && r.canceled && !o.value("cancelAckPath").toString().isEmpty()) {
        QFile acknowledgment(o.value("cancelAckPath").toString());
        if (acknowledgment.open(QIODevice::WriteOnly))
            acknowledgment.write("canceled\n");
    }
    return saved ? 0 : 4;
}
class IndexProcess : public QObject {
  public:
    explicit IndexProcess(QObject *parent) : QObject(parent) {
        guardProcessTree(&process);
        connect(&process, &QProcess::readyReadStandardOutput, this, [this] {
            buffer += process.readAllStandardOutput();
            while (buffer.contains('\n')) {
                const auto n = buffer.indexOf('\n');
                bool ok;
                int value = buffer.left(n).trimmed().toInt(&ok);
                if (ok)
                    progress = value;
                buffer.remove(0, n + 1);
            }
        });
        connect(&process, &QProcess::readyReadStandardError, this, [this] {
            diagnostic = (diagnostic + QString::fromUtf8(process.readAllStandardError())).right(16000);
        });
        connect(&process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
            if (e == QProcess::FailedToStart) {
                result.error = process.errorString();
                finished = true;
            }
        });
        connect(&process, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
            finished = true;
            if (canceled) {
                result.canceled = true;
                cancelAcknowledged = code == 0 && status == QProcess::NormalExit &&
                                     QFileInfo::exists(temp.filePath("cancel.ack"));
                return;
            }
            QFile f(temp.filePath("result.json"));
            if (code != 0 || status != QProcess::NormalExit || !f.open(QIODevice::ReadOnly) ||
                f.size() > 128 * 1024 * 1024) {
                result.error = QString("Index worker failed (%1). %2").arg(code).arg(diagnostic);
                return;
            }
            QJsonParseError error;
            const auto d = QJsonDocument::fromJson(f.readAll(), &error);
            if (error.error != QJsonParseError::NoError || !d.isObject()) {
                result.error = "Invalid index worker result";
                return;
            }
            result = indexResultFromJson(d.object());
        });
    }
    ~IndexProcess() override {
        process.disconnect(this);
        killProcessTree(&process);
        process.waitForFinished(500);
    }
    qint64 elapsedMs() const {
        return elapsed.isValid() ? elapsed.elapsed() : 0;
    }
    qint64 pid() const {
        return process.processId();
    }
    QJsonObject summary() const {
        return {{"files", result.files},
                {"hashedFiles", result.hashedFiles},
                {"hashedBytes", double(result.hashedBytes)},
                {"verified", result.verified},
                {"parsed", result.parsed},
                {"changedDuringRead", result.changedDuringRead},
                {"reused", result.reused},
                {"skipped", result.skipped},
                {"estimatedBytes", double(result.estimatedBytes)},
                {"roots", result.roots},
                {"reasons", QJsonArray::fromStringList(result.reasons)},
                {"error", result.error},
                {"elapsedMs", double(elapsedMs())},
                {"progress", progress},
                {"paused", paused},
                {"cancelMode", canceled ? (cancelAcknowledged ? "cooperative"
                                           : forcedCancel     ? "forced"
                                                              : "unacknowledged")
                                        : "none"},
                {"loadPaused", loadPaused},
                {"canceled", result.canceled}};
    }
    bool start(QJsonObject o) {
        if (!temp.isValid() || process.state() != QProcess::NotRunning)
            return false;
        ++generation;
        finished = false;
        canceled = false;
        forcedCancel = false;
        cancelAcknowledged = false;
        progress = 0;
        result = {};
        buffer.clear();
        diagnostic.clear();
        QFile::remove(temp.filePath("cancel"));
        QFile::remove(temp.filePath("cancel.ack"));
        QFile::remove(temp.filePath("result.json"));
        updatePauseFile();
        elapsed.start();
        o.insert("output", temp.filePath("result.json"));
        o.insert("pausePath", temp.filePath("pause"));
        o.insert("cancelPath", temp.filePath("cancel"));
        o.insert("cancelAckPath", temp.filePath("cancel.ack"));
        QSaveFile request(temp.filePath("request.json"));
        const auto bytes = QJsonDocument(o).toJson();
        if (!request.open(QIODevice::WriteOnly) || request.write(bytes) != bytes.size() || !request.commit())
            return false;
        process.start(QCoreApplication::applicationFilePath(),
                      {"--index-worker", temp.filePath("request.json")});
        return true;
    }
    void loadPause(bool value) {
        if (loadPaused == value)
            return;
        loadPaused = value;
        updatePauseFile();
    }
    void pause(bool value) {
        paused = value;
        updatePauseFile();
    }
    void updatePauseFile() {
        if (paused || loadPaused) {
            QFile f(temp.filePath("pause"));
            f.open(QIODevice::WriteOnly);
        } else
            QFile::remove(temp.filePath("pause"));
    }
    void cancel() {
        if (canceled)
            return;
        canceled = true;
        const int grace = qBound(0, QSettings().value("index/cancelGraceMs", 500).toInt(), 3000);
        QFile marker(temp.filePath("cancel"));
        if (grace == 0 || !marker.open(QIODevice::WriteOnly)) {
            forcedCancel = true;
            killProcessTree(&process);
            return;
        }
        marker.close();
        const auto token = generation;
        QTimer::singleShot(grace, this, [this, token] {
            if (token == generation && process.state() != QProcess::NotRunning) {
                forcedCancel = true;
                killProcessTree(&process);
            }
        });
    }
    int progress = 0;
    bool finished = false, paused = false, loadPaused = false, canceled = false;
    ProjectIndexResult result;

  private:
    int generation = 0;
    bool forcedCancel = false, cancelAcknowledged = false;
    QElapsedTimer elapsed;
    QProcess process;
    QTemporaryDir temp;
    QByteArray buffer;
    QString diagnostic;
};
