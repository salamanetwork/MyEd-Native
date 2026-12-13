#pragma once
#include <QApplication>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonObject>
#include <QSettings>
#include <QUrl>
#include <memory>
namespace Stability {
bool safeMode();
void setSafeMode(bool value);
QString dataFolder();
QString backupSettings(QString *error = nullptr);
QStringList previousFailures();
bool prepareSettings(QString &error);
void beginSession();
void finishSession();
void startMonitor(QObject *owner);
void metric(const QString &kind, qint64 milliseconds, const QString &detail = {});
QJsonObject performanceReport();
QJsonObject processUsage(qint64 pid);
bool resetLayout(QString &error);
int integrityWorker(const QString &root, const QString &output);
QJsonArray selectUpdates(const QJsonArray &releases, const QString &channel, const QString &current);
bool validReleaseUrl(const QUrl &url);
int crashWatch(const QStringList &args);
bool startCrashMonitor(const QString &folder, QObject *owner);
int crashFixture(const QString &folder, QObject *owner);
} // namespace Stability
