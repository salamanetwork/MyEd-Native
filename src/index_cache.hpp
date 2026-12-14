#pragma once
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
struct IndexCacheRead {
    QJsonObject files;
    QString status;
    int invalidEntries = 0;
};
inline IndexCacheRead readIndexCache(const QString &root, const QString &path) {
    IndexCacheRead result;
    QFile file(path);
    if (!file.exists()) {
        result.status = "missing";
        return result;
    }
    if (!file.open(QIODevice::ReadOnly) || file.size() > 64LL * 1024 * 1024) {
        result.status = "unreadable or oversized";
        return result;
    }
    QJsonParseError error;
    const auto data = file.read(qBound<qint64>(0, file.size(), 64LL * 1024 * 1024) + 1);
    if (data.size() > 64LL * 1024 * 1024) {
        result.status = "oversized";
        return result;
    }
    const auto doc = QJsonDocument::fromJson(data, &error);
    const auto object = doc.object();
    if (error.error != QJsonParseError::NoError || !doc.isObject() || object.value("schema").toInt() != 1 ||
        object.value("root").toString() != root || !object.value("files").isObject()) {
        result.status = "invalid schema, root or JSON";
        return result;
    }
    const auto entries = object.value("files").toObject();
    for (auto i = entries.begin(); i != entries.end(); ++i) {
        const auto e = i.value().toObject();
        bool stamp = false, size = false;
        e.value("mtime").toString().toLongLong(&stamp);
        const auto bytes = e.value("size").toString().toLongLong(&size);
        bool valid = i.value().isObject() && stamp && size && bytes >= 0 && e.value("language").isString() &&
                     !e.value("language").toString().isEmpty() && e.value("words").isArray();
        if (e.contains("sha256")) {
            const auto digest = e.value("sha256").toString().toLower();
            valid = valid && e.value("sha256").isString() && digest.size() == 64;
            for (const auto c : digest)
                if (!(c >= '0' && c <= '9') && !(c >= 'a' && c <= 'f'))
                    valid = false;
        }
        const auto words = e.value("words").toArray();
        valid = valid && words.size() <= 4 * 1024 * 1024;
        if (valid)
            for (const auto &w : words)
                if (!w.isString() || w.toString().size() > 256 || w.toString().size() < 2) {
                    valid = false;
                    break;
                }
        if (valid)
            result.files.insert(i.key(), e);
        else
            ++result.invalidEntries;
    }
    result.status = result.invalidEntries ? "invalid entries removed; rebuild affected files" : "valid";
    return result;
}
