#pragma once
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <atomic>
#include <memory>

struct IndexInput {
    QByteArray bytes;
    QString reason;
    bool usable = false, changed = false;
};
inline IndexInput readIndexInput(const QString &path, const std::shared_ptr<std::atomic_bool> &cancel) {
    IndexInput input;
    const QFileInfo before(path);
    constexpr qint64 limit = 8LL * 1024 * 1024;
    if (cancel->load()) {
        input.reason = "canceled";
        return input;
    }
    if (!before.isFile() || before.size() > limit) {
        input.reason = "missing or oversized";
        return input;
    }
    const auto canonicalBefore = before.canonicalFilePath();
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        input.reason = "unreadable";
        return input;
    }
    input.bytes = file.read(qBound<qint64>(0, file.size(), limit) + 1);
    if (file.error() != QFileDevice::NoError) {
        input.reason = "read error";
        return input;
    }
    const QFileInfo after(path);
    input.changed = !after.isFile() || before.size() != after.size() ||
                    before.lastModified() != after.lastModified() ||
                    canonicalBefore != after.canonicalFilePath() || input.bytes.size() != before.size();
    if (input.bytes.size() > limit || input.changed) {
        input.reason = "changed while reading or oversized";
        return input;
    }
    if (cancel->load()) {
        input.reason = "canceled";
        return input;
    }
    input.usable = true;
    return input;
}
