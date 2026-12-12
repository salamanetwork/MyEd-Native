#pragma once

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QSaveFile>
#include <QStringConverter>
#include <QRegularExpression>
#include <QSet>
#include <atomic>
#include <future>
#include <memory>

struct ProjectIndexResult {
    QHash<QString, QSet<QString>> words;
    int files = 0, skipped = 0;
    bool canceled = false;
    QString error;
};

inline ProjectIndexResult buildProjectIndex(const QString &root, const QString &cachePath,
    const QHash<QString, QString> &languages, const QStringList &excluded,
    const std::shared_ptr<std::atomic_bool> &cancel, const std::shared_ptr<std::atomic_int> &progress) {
    ProjectIndexResult result;
    QJsonObject old;
    QFile saved(cachePath);
    if (saved.open(QIODevice::ReadOnly) && saved.size() <= 64 * 1024 * 1024)
        old = QJsonDocument::fromJson(saved.readAll()).object();
    if (old.value("schema").toInt() != 1 || old.value("root").toString() != root) old = {};
    const auto previous = old.value("files").toObject();
    QJsonObject next;
    QStringList pending{root};
    const QRegularExpression identifier(QStringLiteral("[\\p{L}_][\\p{L}\\p{N}_]{1,127}"));
    while (!pending.isEmpty() && !cancel->load()) {
        const QDir folder(pending.takeLast());
        const auto entries = folder.entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot |
                                                   QDir::NoSymLinks | QDir::Readable, QDir::Name);
        for (const auto &info : entries) {
            if (cancel->load()) break;
            if (info.isDir()) {
                if (!QDir::match(excluded, info.fileName())) pending.append(info.absoluteFilePath());
                continue;
            }
            const auto path = info.absoluteFilePath();
            const auto language = info.fileName().compare("CMakeLists.txt", Qt::CaseInsensitive) == 0
                ? QStringLiteral("CMake") : languages.value(info.suffix().toLower());
            if (language.isEmpty() || info.size() > 8 * 1024 * 1024) { ++result.skipped; continue; }
            const auto key = QDir(root).relativeFilePath(path);
            const auto stamp = QString::number(info.lastModified().toMSecsSinceEpoch());
            auto entry = previous.value(key).toObject();
            QJsonArray words;
            if (entry.value("mtime").toString() == stamp &&
                entry.value("size").toString() == QString::number(info.size()) &&
                entry.value("language").toString() == language) {
                words = entry.value("words").toArray();
            } else {
                QFile file(path);
                if (!file.open(QIODevice::ReadOnly)) { ++result.skipped; continue; }
                const auto bytes = file.readAll();
                QStringDecoder decoder(QStringDecoder::Utf8);
                const QString text = decoder(bytes);
                if (decoder.hasError() || text.contains(QChar::Null)) { ++result.skipped; continue; }
                QSet<QString> unique;
                auto matches = identifier.globalMatch(text);
                while (matches.hasNext() && !cancel->load()) unique.insert(matches.next().captured());
                for (const auto &word : unique) words.append(word);
                entry = {{"mtime", stamp}, {"size", QString::number(info.size())},
                         {"language", language}, {"words", words}};
            }
            next.insert(key, entry);
            auto &collection = result.words[language];
            for (const auto &word : words) {
                if (collection.size() >= 100000) break;
                collection.insert(word.toString());
            }
            progress->store(++result.files);
        }
    }
    result.canceled = cancel->load();
    if (!result.canceled) {
        QDir().mkpath(QFileInfo(cachePath).absolutePath());
        QSaveFile file(cachePath);
        const auto bytes = QJsonDocument(QJsonObject{{"schema", 1}, {"root", root}, {"files", next}}).toJson(QJsonDocument::Compact);
        if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit())
            result.error = file.errorString();
    }
    return result;
}
