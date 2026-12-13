#include "stability.hpp"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QLockFile>
#include <QSaveFile>
#include <QUuid>
namespace Stability {
namespace {
bool readBackup(const QString &path, QVariantMap &values, QString &error) {
    QFileInfo info(path);
    if (!info.isFile() || info.size() > 4 * 1024 * 1024) {
        error = "Backup is missing or exceeds 4 MiB";
        return false;
    }
    QSettings ini(path, QSettings::IniFormat);
    const auto keys = ini.allKeys();
    if (keys.isEmpty() || keys.size() > 100000 || ini.status() != QSettings::NoError) {
        error = "Invalid or empty settings backup";
        return false;
    }
    const auto schema = ini.value("compat/settingsSchema", 1).toInt();
    if (schema < 1 || schema > 2) {
        error = "Unsupported settings backup schema";
        return false;
    }
    for (const auto &key : keys)
        if (key != "startup/pendingRestore")
            values.insert(key, ini.value(key));
    return true;
}
bool otherInstance() {
    QDir folder(dataFolder() + "/sessions");
    for (const auto &f : folder.entryInfoList({"*.json"}, QDir::Files)) {
        QFile info(f.absoluteFilePath());
        if (!info.open(QIODevice::ReadOnly))
            continue;
        const auto o = QJsonDocument::fromJson(info.read(8192)).object();
        if (qint64(o.value("pid").toDouble()) == QCoreApplication::applicationPid())
            continue;
        QLockFile lock(f.absoluteFilePath() + ".lock");
        lock.setStaleLockTime(0);
        if (!lock.tryLock(0))
            return true;
    }
    return false;
}
} // namespace
bool previewSettingsBackup(const QString &path, QVariantMap &values, QString &error) {
    return readBackup(path, values, error);
}
bool queueSettingsRestore(const QString &path, QString &error, const QString &expectedDigest) {
    QVariantMap values;
    if (!readBackup(path, values, error))
        return false;
    const auto folder = dataFolder() + "/pending-restore";
    QDir().mkpath(folder);
    const auto snapshot = folder + "/" + QUuid::createUuid().toString(QUuid::Id128) + ".ini";
    if (!QFile::copy(path, snapshot)) {
        error = "Could not stage settings snapshot";
        return false;
    }
    QFile::setPermissions(snapshot, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    QFile file(snapshot);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 4 * 1024 * 1024) {
        file.close();
        error = "Could not read staged snapshot";
        QFile::remove(snapshot);
        return false;
    }
    const auto digest = QCryptographicHash::hash(file.readAll(), QCryptographicHash::Sha256).toHex();
    if (!expectedDigest.isEmpty() && QString::fromLatin1(digest) != expectedDigest) {
        file.close();
        QFile::remove(snapshot);
        error = "Backup changed after preview. Select it again and review the changes.";
        return false;
    }
    QSettings settings;
    const auto old = settings.value("startup/pendingRestore").toMap().value("path").toString();
    settings.setValue("startup/pendingRestore",
                      QVariantMap{{"path", snapshot}, {"sha256", QString::fromLatin1(digest)}});
    settings.sync();
    if (settings.status() != QSettings::NoError) {
        error = "Could not queue restore";
        QFile::remove(snapshot);
        return false;
    }
    if (QFileInfo(old).absolutePath() == QDir(folder).absolutePath())
        QFile::remove(old);
    return true;
}
bool applyPendingSettingsRestore(QString &error) {
    QSettings settings;
    const auto request = settings.value("startup/pendingRestore").toMap();
    if (request.isEmpty())
        return true;
    if (otherInstance()) {
        error = "Close other MyEd processes before applying the queued settings restore.";
        return false;
    }
    const auto path = request.value("path").toString();
    const auto folder = QDir(dataFolder() + "/pending-restore").canonicalPath();
    QFile file(path);
    if (folder.isEmpty() || QFileInfo(path).isSymLink() || QFileInfo(path).canonicalPath() != folder ||
        !file.open(QIODevice::ReadOnly) || file.size() > 4 * 1024 * 1024 ||
        QString::fromLatin1(QCryptographicHash::hash(file.readAll(), QCryptographicHash::Sha256).toHex()) !=
            request.value("sha256").toString()) {
        error = "Queued settings snapshot is missing or changed. Start with --cancel-settings-restore to "
                "cancel it.";
        return false;
    }
    QVariantMap values;
    if (!readBackup(path, values, error))
        return false;
    if (backupSettings(&error).isEmpty())
        return false;
    QVariantMap original;
    for (const auto &key : settings.allKeys())
        original.insert(key, settings.value(key));
    settings.clear();
    for (auto i = values.begin(); i != values.end(); ++i)
        settings.setValue(i.key(), i.value());
    settings.remove("startup/pendingRestore");
    settings.sync();
    if (settings.status() != QSettings::NoError) {
        settings.clear();
        for (auto i = original.begin(); i != original.end(); ++i)
            settings.setValue(i.key(), i.value());
        settings.sync();
        error = "Settings restore failed; a pre-restore backup was kept.";
        return false;
    }
    file.close();
    QFile::remove(path);
    return true;
}
void cancelSettingsRestore() {
    QSettings s;
    const auto path = s.value("startup/pendingRestore").toMap().value("path").toString();
    s.remove("startup/pendingRestore");
    s.sync();
    if (QFileInfo(path).absolutePath() == QDir(dataFolder() + "/pending-restore").absolutePath())
        QFile::remove(path);
}
} // namespace Stability
