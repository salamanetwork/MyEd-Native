#pragma once
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QUuid>
#ifdef Q_OS_WIN
#include <windows.h>
#else
#include <sys/stat.h>
#endif
namespace RecoveryStore {
inline QDir root(const QString &kind) {
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + '/' + kind);
}
inline QString identity(const QString &path) {
#ifdef Q_OS_WIN
    const auto wide = QDir::toNativeSeparators(path).toStdWString();
    HANDLE h = CreateFileW(wide.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    BY_HANDLE_FILE_INFORMATION info{};
    const bool ok = h != INVALID_HANDLE_VALUE && GetFileInformationByHandle(h, &info);
    if (h != INVALID_HANDLE_VALUE)
        CloseHandle(h);
    if (ok)
        return QString("%1:%2:%3")
            .arg(info.dwVolumeSerialNumber)
            .arg(info.nFileIndexHigh)
            .arg(info.nFileIndexLow);
#else
    struct stat info {};
    if (::stat(QFile::encodeName(path).constData(), &info) == 0)
        return QString::number(info.st_dev) + ':' + QString::number(info.st_ino);
#endif
    return QFileInfo(path).canonicalFilePath();
}
inline QJsonObject object(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly) || f.size() > 16 * 1024 * 1024)
        return {};
    return QJsonDocument::fromJson(f.readAll()).object();
}
inline bool write(const QString &path, const QByteArray &bytes, QString &error) {
    QSaveFile f(path);
    if (!QDir().mkpath(QFileInfo(path).absolutePath()) || !f.open(QIODevice::WriteOnly) ||
        f.write(bytes) != bytes.size() || !f.commit()) {
        error = f.errorString();
        return false;
    }
    return true;
}
inline void trim() {
    const auto directory = root("save-history");
    const auto all = directory.entryInfoList({"*.json"}, QDir::Files | QDir::NoSymLinks, QDir::Time);
    qint64 bytes = 0;
    const auto maximum =
        qint64(qBound(8, QSettings().value("recovery/historyMiB", 64).toInt(), 512)) * 1024 * 1024;
    QHash<QString, int> counts;
    const int versions = qBound(2, QSettings().value("recovery/historyVersions", 20).toInt(), 100);
    for (const auto &f : all) {
        const auto o = object(f.absoluteFilePath());
        const auto key = o.value("path").toString();
        bytes += f.size();
        if (++counts[key] > versions || bytes > maximum)
            QFile::remove(f.absoluteFilePath());
    }
}
inline bool remember(const QString &path, const QByteArray &bytes, QString &error) {
    if (!QSettings().value("recovery/historyEnabled", true).toBool() || path.isEmpty() ||
        bytes.size() > 8 * 1024 * 1024)
        return true;
    const auto hash = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
    const auto directory = root("save-history");
    const auto pathHash = QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Sha256).toHex();
    for (const auto &name : directory.entryList({QString::fromLatin1(pathHash) + "_*.json"}, QDir::Files))
        if (object(directory.filePath(name)).value("hash").toString() == QString::fromLatin1(hash))
            return true;
    const auto name = QString::fromLatin1(pathHash) + '_' +
                      QString::number(QDateTime::currentMSecsSinceEpoch()) + '_' +
                      QUuid::createUuid().toString(QUuid::Id128).left(6) + ".json";
    const auto data =
        QJsonDocument(QJsonObject{{"path", path},
                                  {"hash", QString::fromLatin1(hash)},
                                  {"time", QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
                                  {"bytes", QString::fromLatin1(bytes.toBase64())}})
            .toJson(QJsonDocument::Compact);
    if (!write(directory.filePath(name), data, error))
        return false;
    trim();
    return true;
}
inline QString merge(const QString &base, const QString &local, const QString &external) {
    if (local == base)
        return external;
    if (external == base || local == external)
        return local;
    const auto b = base.split('\n'), l = local.split('\n'), e = external.split('\n');
    if (b.size() == l.size() && b.size() == e.size()) {
        QStringList output;
        for (int i = 0; i < b.size(); ++i) {
            if (l[i] == e[i] || e[i] == b[i])
                output.append(l[i]);
            else if (l[i] == b[i])
                output.append(e[i]);
            else
                output.append("<<<<<<< CURRENT\n" + l[i] + "\n||||||| BASE\n" + b[i] + "\n=======\n" + e[i] +
                              "\n>>>>>>> EXTERNAL");
        }
        return output.join('\n');
    }
    return "<<<<<<< CURRENT\n" + local + "\n||||||| BASE\n" + base + "\n=======\n" + external +
           "\n>>>>>>> EXTERNAL\n";
}
} // namespace RecoveryStore
