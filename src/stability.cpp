#include "stability.hpp"
#include "version.hpp"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QLockFile>
#include <QSaveFile>
#include <QStandardPaths>
#include <QSysInfo>
#include <QTimer>
#include <QUuid>
#include <QVersionNumber>
#ifdef Q_OS_WIN
// clang-format off
#include <windows.h>
#include <psapi.h>
// clang-format on
#endif
namespace Stability {
namespace {
bool diagnostic = false;
QString marker;
std::unique_ptr<QLockFile> sessionLock;
QJsonArray samples;
int lagCount = 0;
qint64 worstLag = 0;
bool saveJson(const QString &path, const QJsonObject &value) {
    QSaveFile f(path);
    const auto bytes = QJsonDocument(value).toJson();
    return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size() && f.commit();
}
} // namespace
bool safeMode() {
    return diagnostic;
}
void setSafeMode(bool value) {
    diagnostic = value;
}
QString dataFolder() {
    const auto folder =
        QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/diagnostics";
    QDir().mkpath(folder);
    return folder;
}
QString backupSettings(QString *error) {
    const auto folder = dataFolder() + "/settings-backups";
    QDir().mkpath(folder);
    const auto path = folder + "/settings-" +
                      QDateTime::currentDateTimeUtc().toString("yyyyMMdd-hhmmss-zzz") + "-" +
                      QUuid::createUuid().toString(QUuid::Id128).left(8) + ".ini";
    QSettings source;
    QSettings target(path, QSettings::IniFormat);
    for (const auto &key : source.allKeys())
        target.setValue(key, source.value(key));
    target.sync();
    if (target.status() != QSettings::NoError) {
        if (error)
            *error = "Could not write settings backup";
        QFile::remove(path);
        return {};
    }
    // Backups can contain local paths and account-related settings. They are never uploaded.
    QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    auto files = QDir(folder).entryInfoList({"settings-*.ini"}, QDir::Files, QDir::Time);
    for (int i = 10; i < files.size(); ++i)
        QFile::remove(files[i].absoluteFilePath());
    return path;
}
bool prepareSettings(QString &error) {
    QSettings s;
    const int schema = s.value("compat/settingsSchema", 1).toInt();
    if (schema > 2) {
        error =
            "These settings were created by a newer MyEd version. Use that version or a separate profile.";
        return false;
    }
    if (s.value("compat/lastVersion").toString() != MYED_VERSION || schema < 2) {
        if (!s.allKeys().isEmpty() && backupSettings(&error).isEmpty())
            return false;
        s.setValue("compat/settingsSchema", 2);
        s.setValue("compat/lastVersion", MYED_VERSION);
        s.sync();
        if (s.status() != QSettings::NoError) {
            error = "Could not save settings version";
            return false;
        }
    }
    return true;
}
QStringList previousFailures() {
    QStringList failures;
    QDir folder(dataFolder() + "/sessions");
    for (const auto &file : folder.entryInfoList({"*.json"}, QDir::Files)) {
        QLockFile lock(file.absoluteFilePath() + ".lock");
        lock.setStaleLockTime(0);
        if (!lock.tryLock(0))
            continue; // Another live MyEd instance is not a crash.
        QFile f(file.absoluteFilePath());
        if (f.open(QIODevice::ReadOnly)) {
            const auto object = QJsonDocument::fromJson(f.read(8192)).object();
            failures.append(object.value("version").toString() + " · " +
                            object.value("startedUtc").toString());
            if (QSettings().value("diagnostics/localReports", true).toBool()) {
                auto report = object;
                report.insert("status", "unclean exit (crash, force close or power loss)");
                saveJson(dataFolder() + "/unclean-" + file.fileName(), report);
            }
        }
        f.close();
        QFile::remove(file.absoluteFilePath());
    }
    auto reports = QDir(dataFolder()).entryInfoList({"unclean-*.json"}, QDir::Files, QDir::Time);
    for (int i = 20; i < reports.size(); ++i)
        QFile::remove(reports[i].absoluteFilePath());
    if (!failures.isEmpty())
        QSettings().setValue("diagnostics/consecutiveFailures",
                             QSettings().value("diagnostics/consecutiveFailures", 0).toInt() + 1);
    return failures;
}
void beginSession() {
    if (!QSettings().value("diagnostics/trackUncleanExit", true).toBool())
        return;
    QDir().mkpath(dataFolder() + "/sessions");
    marker = dataFolder() + "/sessions/" + QUuid::createUuid().toString(QUuid::Id128) + ".json";
    sessionLock = std::make_unique<QLockFile>(marker + ".lock");
    sessionLock->setStaleLockTime(0);
    if (!sessionLock->tryLock(0)) {
        marker.clear();
        return;
    }
    saveJson(marker, {{"version", MYED_VERSION},
                      {"build", MYED_BUILD_ID},
                      {"qt", qVersion()},
                      {"pid", double(QCoreApplication::applicationPid())},
                      {"startedUtc", QDateTime::currentDateTimeUtc().toString(Qt::ISODate)},
                      {"safeMode", safeMode()}});
}
void finishSession() {
    if (!marker.isEmpty())
        QFile::remove(marker);
    marker.clear();
    sessionLock.reset();
    QSettings().setValue("diagnostics/consecutiveFailures", 0);
}
void metric(const QString &kind, qint64 milliseconds, const QString &detail) {
    if (!QSettings().value("diagnostics/performanceEnabled", true).toBool())
        return;
    samples.append(QJsonObject{{"kind", kind},
                               {"ms", double(milliseconds)},
                               {"detail", detail.left(180)},
                               {"utc", QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)}});
    while (samples.size() > 500)
        samples.removeAt(0);
}
QJsonObject processUsage(qint64 pid) {
    QJsonObject result{{"pid", double(pid)}};
#ifdef Q_OS_WIN
    HANDLE h = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, DWORD(pid));
    if (h) {
        PROCESS_MEMORY_COUNTERS_EX m{};
        m.cb = sizeof(m);
        if (GetProcessMemoryInfo(h, reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&m), sizeof(m))) {
            result.insert("rssMiB", double(m.WorkingSetSize) / (1024 * 1024));
            result.insert("privateMiB", double(m.PrivateUsage) / (1024 * 1024));
        }
        FILETIME a, b, k, u;
        if (GetProcessTimes(h, &a, &b, &k, &u)) {
            ULARGE_INTEGER kernel{}, user{};
            kernel.LowPart = k.dwLowDateTime;
            kernel.HighPart = k.dwHighDateTime;
            user.LowPart = u.dwLowDateTime;
            user.HighPart = u.dwHighDateTime;
            result.insert("cpuSeconds", double(kernel.QuadPart + user.QuadPart) / 10000000.0);
        }
        CloseHandle(h);
    }
#else
    QFile f(QString("/proc/%1/status").arg(pid));
    if (f.open(QIODevice::ReadOnly))
        for (const auto &line : f.readAll().split('\n'))
            if (line.startsWith("VmRSS:"))
                result.insert("rssMiB", line.simplified().split(' ').value(1).toDouble() / 1024.0);
#endif
    return result;
}
QJsonObject performanceReport() {
    return {{"version", MYED_VERSION}, {"build", MYED_BUILD_ID},
            {"qt", qVersion()},        {"os", QSysInfo::prettyProductName()},
            {"safeMode", safeMode()},  {"mainProcess", processUsage(QCoreApplication::applicationPid())},
            {"uiLagEvents", lagCount}, {"worstUiLagMs", double(worstLag)},
            {"samples", samples}};
}
void startMonitor(QObject *owner) {
    auto *timer = new QTimer(owner);
    timer->setInterval(1000);
    auto elapsed = std::make_shared<QElapsedTimer>();
    elapsed->start();
    QObject::connect(timer, &QTimer::timeout, owner, [elapsed] {
        const qint64 delay = elapsed->restart() - 1000;
        if (QSettings().value("diagnostics/performanceEnabled", true).toBool() &&
            delay >= QSettings().value("diagnostics/lagThresholdMs", 200).toInt()) {
            ++lagCount;
            worstLag = qMax(worstLag, delay);
            metric("ui-lag", delay);
        }
    });
    timer->start();
}
bool resetLayout(QString &error) {
    if (backupSettings(&error).isEmpty())
        return false;
    QSettings s;
    for (const auto &key : s.allKeys())
        if (key == "geometry" || key.startsWith("dockState") || key.startsWith("layouts/") ||
            key.startsWith("displayLayouts/") || key.startsWith("displayProfiles/") ||
            key.startsWith("display/") || key == "ui/commandLayout")
            s.remove(key);
    s.sync();
    return s.status() == QSettings::NoError;
}
bool validReleaseUrl(const QUrl &u) {
    return u.scheme() == "https" && u.host() == "github.com" && u.userInfo().isEmpty() && u.port() == -1 &&
           u.path().startsWith("/salamanetwork/MyEd-Native/releases/") && u.query().isEmpty();
}
QJsonArray selectUpdates(const QJsonArray &releases, const QString &channel, const QString &current) {
    QJsonArray selected;
    const auto installed = QVersionNumber::fromString(current);
    for (const auto &v : releases) {
        const auto o = v.toObject();
        if (o.value("draft").toBool() || (channel == "stable" && o.value("prerelease").toBool()))
            continue;
        auto tag = o.value("tag_name").toString();
        if (tag.startsWith('v'))
            tag.remove(0, 1);
        const auto ver = QVersionNumber::fromString(tag);
        if (ver.segmentCount() < 3 || QVersionNumber::compare(ver, installed) <= 0 ||
            !validReleaseUrl(QUrl(o.value("html_url").toString())))
            continue;
        selected.append(o);
    }
    return selected;
}
int integrityWorker(const QString &root, const QString &output) {
    QFile manifest(QDir(root).filePath("integrity.json"));
    QJsonArray results;
    bool ok = true;
    if (!manifest.open(QIODevice::ReadOnly) || manifest.size() > 1024 * 1024)
        return 2;
    const auto object = QJsonDocument::fromJson(manifest.readAll()).object();
    if (object.value("schemaVersion").toInt() != 1 || !object.value("files").isArray())
        return 3;
    const auto base = QFileInfo(root).canonicalFilePath();
    if (base.isEmpty())
        return 4;
    for (const auto &v : object.value("files").toArray()) {
        const auto e = v.toObject();
        const auto name = e.value("path").toString();
        const auto path = QDir(root).filePath(name);
        const auto canonical = QFileInfo(path).canonicalFilePath();
        if (name.isEmpty() || QDir::isAbsolutePath(name) || name.split('/').contains("..") ||
            canonical.isEmpty() || !canonical.startsWith(base + "/")) {
            results.append(QJsonObject{{"file", name}, {"state", "missing or unsafe path"}});
            ok = false;
            continue;
        }
        QFile f(path);
        QCryptographicHash h(QCryptographicHash::Sha256);
        const bool match = f.open(QIODevice::ReadOnly) && h.addData(&f) &&
                           h.result().toHex() == e.value("sha256").toString().toLatin1();
        results.append(QJsonObject{{"file", name}, {"state", match ? "OK" : "mismatch/unreadable"}});
        ok &= match;
    }
    if (results.isEmpty())
        ok = false;
    return saveJson(output, {{"ok", ok}, {"files", results}, {"version", object.value("version")}})
               ? (ok ? 0 : 1)
               : 5;
}
} // namespace Stability

namespace Stability {
bool adaptiveIndexPause(double cpu, bool paused, int threshold) {
    if (cpu < 0)
        return paused;
    return paused ? cpu > threshold - 15 : cpu >= threshold;
}
double systemCpuPercent() {
    static QElapsedTimer sampleClock;
    static double latest = -1;
    if (sampleClock.isValid() && sampleClock.elapsed() < 500)
        return latest;
    if (sampleClock.isValid())
        sampleClock.restart();
    else
        sampleClock.start();
    static quint64 oldIdle = 0, oldTotal = 0;
    quint64 idle = 0, total = 0;
#ifdef Q_OS_WIN
    FILETIME i, k, u;
    if (!GetSystemTimes(&i, &k, &u))
        return -1;
    const auto ticks = [](FILETIME f) {
        return (quint64(f.dwHighDateTime) << 32) | f.dwLowDateTime;
    };
    idle = ticks(i);
    total = ticks(k) + ticks(u);
#else
    QFile file("/proc/stat");
    if (!file.open(QIODevice::ReadOnly))
        return -1;
    const auto fields = file.readLine().simplified().split(' ');
    if (fields.size() < 5 || fields[0] != "cpu")
        return -1;
    // guest values are already included in user/nice; omit them from total.
    for (int n = 1; n < qMin(9, int(fields.size())); ++n)
        total += fields[n].toULongLong();
    idle = fields[4].toULongLong() + fields.value(5).toULongLong();
#endif
    const auto elapsed = total >= oldTotal ? total - oldTotal : 0,
               free = idle >= oldIdle ? idle - oldIdle : 0;
    const bool initialized = oldTotal != 0;
    oldTotal = total;
    oldIdle = idle;
    if (!initialized || !elapsed)
        return -1;
    latest = qBound(0.0, 100.0 * (double(elapsed) - double(free)) / double(elapsed), 100.0);
    return latest;
}
} // namespace Stability
