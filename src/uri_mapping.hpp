#pragma once
#include <QDir>
#include <QJsonArray>
#include <QJsonObject>
#include <QUrl>
namespace UriMapping {
inline QJsonValue translate(const QJsonValue &value, const QString &from, const QString &to) {
    if (from.isEmpty() || to.isEmpty())
        return value;
    if (value.isString()) {
        const auto text = value.toString();
        if (!text.startsWith("file:"))
            return value;
        const QUrl url(text);
        if (!url.isLocalFile())
            return value;
        auto path = QDir::fromNativeSeparators(url.toLocalFile()), prefix = QDir::fromNativeSeparators(from);
        while (prefix.endsWith('/'))
            prefix.chop(1);
        const auto sensitivity =
            prefix.size() > 1 && prefix[1] == ':' ? Qt::CaseInsensitive : Qt::CaseSensitive;
        if (path.compare(prefix, sensitivity) != 0 && !path.startsWith(prefix + '/', sensitivity))
            return value;
        return QUrl::fromLocalFile(to + path.mid(prefix.size())).toString(QUrl::FullyEncoded);
    }
    if (value.isArray()) {
        QJsonArray result;
        for (const auto &v : value.toArray())
            result.append(translate(v, from, to));
        return result;
    }
    if (value.isObject()) {
        auto object = value.toObject();
        for (auto i = object.begin(); i != object.end(); ++i)
            i.value() = translate(i.value(), from, to);
        return object;
    }
    return value;
}
} // namespace UriMapping
