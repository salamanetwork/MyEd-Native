#pragma once
#include <QSettings>
inline QVariant completionOption(const QString &name, const QString &language, const QVariant &fallback) {
    QSettings s;
    return s.value("completion/languages/" + language + "/" + name, s.value("completion/" + name, fallback));
}
inline int completionDelay(const QString &language) {
    return qBound(0, completionOption("delayMs", language, 20).toInt(), 1000);
}
inline int completionLimit(const QString &language) {
    return qBound(20, completionOption("resultLimit", language, 100).toInt(), 500);
}
