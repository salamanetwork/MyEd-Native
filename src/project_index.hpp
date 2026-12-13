#pragma once

#include <QDir>
#include "project_files.hpp"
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
#include <QCryptographicHash>
#include <atomic>
#include <future>
#include <memory>
#include <QThread>
#include <QElapsedTimer>
#include <algorithm>
struct IndexPolicy { qint64 memoryBytes=128LL*1024*1024;QString pausePath;bool followSymlinks=false;int progressOffset=0;QVariantList priority;int throttleMs=0; };
inline IndexPolicy &indexPolicy(){static thread_local IndexPolicy p;return p;}
inline void indexPausePoint(){while(!indexPolicy().pausePath.isEmpty()&&QFileInfo::exists(indexPolicy().pausePath))QThread::msleep(30);}

struct ProjectIndexResult {
    QHash<QString, QSet<QString>> words;
    int files = 0, skipped = 0, reused = 0;
    qint64 estimatedBytes=0;
    QJsonArray roots;
    QStringList reasons;
    QSet<QString> directories;
    QStringList watchedFiles;
    bool canceled = false;
    QString error;
};

inline ProjectIndexResult buildProjectIndex(const QString &root, const QString &cachePath,
    const QHash<QString, QString> &languages, const QStringList &excluded, bool honorGit, bool reveal,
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
    auto paths = collectProjectFiles(root, excluded, honorGit, reveal, cancel,indexPolicy().followSymlinks);
    QSet<QString> priority;for(const auto &v:indexPolicy().priority)priority.insert(QFileInfo(v.toString()).canonicalFilePath());
    std::stable_sort(paths.begin(),paths.end(),[&](const QString&a,const QString&b){return priority.contains(a)>priority.contains(b);});
    qint64 budgetUsed=0;bool budgetReached=false;
    result.directories.insert(root);
    for (const auto &filename : paths) {
            indexPausePoint();
            if(indexPolicy().throttleMs)QThread::msleep(indexPolicy().throttleMs);
            if (cancel->load()) break;
            const QFileInfo info(filename);
            const auto path = info.absoluteFilePath();
            const auto language = info.fileName().compare("CMakeLists.txt", Qt::CaseInsensitive) == 0
                ? QStringLiteral("CMake") : languages.value(info.suffix().toLower());
            if (language.isEmpty() || info.size() > 8 * 1024 * 1024) { ++result.skipped; continue; }
            result.directories.insert(info.absolutePath());result.watchedFiles.append(path);
            const auto key = QDir(root).relativeFilePath(path);
            const auto stamp = QString::number(info.lastModified().toMSecsSinceEpoch());
            auto entry = previous.value(key).toObject();
            QJsonArray words;
            if (entry.value("mtime").toString() == stamp &&
                entry.value("size").toString() == QString::number(info.size()) &&
                entry.value("language").toString() == language) {
                words = entry.value("words").toArray(); ++result.reused;
            } else {
                if(result.reasons.size()<100)result.reasons.append(key+": "+(entry.isEmpty()?QString("new, missing or invalid cache entry"):QString("mtime, size or language changed")));
                QFile file(path);
                if (!file.open(QIODevice::ReadOnly)) { ++result.skipped; continue; }
                const auto bytes = file.readAll();
                QStringDecoder decoder(QStringDecoder::Utf8);
                const QString text = decoder(bytes);
                if (decoder.hasError() || text.contains(QChar::Null)) { ++result.skipped; continue; }
                QSet<QString> unique;
                auto matches = identifier.globalMatch(text);
                while (matches.hasNext() && !cancel->load()) {unique.insert(matches.next().captured());if(unique.size()*qint64(256)>indexPolicy().memoryBytes){budgetReached=true;result.error="Index memory budget reached while analyzing "+path;break;}}
                if(budgetReached)break;
                for (const auto &word : unique) words.append(word);
                entry = {{"mtime", stamp}, {"size", QString::number(info.size())},
                         {"language", language}, {"words", words}};
            }
            budgetUsed+=words.size()*qint64(256)+path.size()*2+1024;
            if(budgetUsed>indexPolicy().memoryBytes){budgetReached=true;result.error="Index memory budget reached; increase the budget or exclude generated folders.";break;}
            next.insert(key, entry);
            auto &collection = result.words[language];
            for (const auto &word : words) {
                if (collection.size() >= 100000) break;
                collection.insert(word.toString());
            }
            progress->store(indexPolicy().progressOffset + ++result.files);
    }
    result.estimatedBytes=budgetUsed;
    result.canceled = cancel->load();
    if (!result.canceled && !budgetReached) {
        QDir().mkpath(QFileInfo(cachePath).absolutePath());
        QSaveFile file(cachePath);
        const auto bytes = QJsonDocument(QJsonObject{{"schema", 1}, {"root", root}, {"files", next}}).toJson(QJsonDocument::Compact);
        if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit())
            result.error = file.errorString();
    }
    return result;
}

inline ProjectIndexResult buildWorkspaceIndex(const QString &joinedRoots,const QString &cacheFolder,
    const QHash<QString,QString> &languages,const QStringList &excluded,bool honorGit,bool reveal,
    const std::shared_ptr<std::atomic_bool> &cancel,const std::shared_ptr<std::atomic_int> &progress) {
    ProjectIndexResult combined;
    const auto totalBudget=indexPolicy().memoryBytes;
    for(const auto &root:joinedRoots.split('\n',Qt::SkipEmptyParts)) {
        if(cancel->load())break;if(QDir(root).isRoot()||QDir(root)==QDir::home())continue;
        const auto digest=QCryptographicHash::hash(root.toUtf8(),QCryptographicHash::Sha256).toHex();
        indexPolicy().memoryBytes=qMax<qint64>(0,totalBudget-combined.estimatedBytes);indexPolicy().progressOffset=combined.files;
        if(indexPolicy().memoryBytes<=0){combined.error+="Workspace index memory budget reached";break;}
        QElapsedTimer timing;timing.start();
        auto result=buildProjectIndex(root,QDir(cacheFolder).filePath(QString::fromLatin1(digest)+".json"),languages,excluded,honorGit,reveal,cancel,progress);
        combined.roots.append(QJsonObject{{"root",root},{"files",result.files},{"reused",result.reused},{"estimatedBytes",double(result.estimatedBytes)},{"ms",double(timing.elapsed())},{"error",result.error}});
        combined.reasons+=result.reasons;combined.reasons=combined.reasons.mid(0,100);
        combined.estimatedBytes+=result.estimatedBytes;
        combined.files+=result.files;combined.skipped+=result.skipped;combined.directories.unite(result.directories);combined.watchedFiles+=result.watchedFiles;combined.reused+=result.reused;
        for(auto i=result.words.cbegin();i!=result.words.cend();++i){auto &words=combined.words[i.key()];for(const auto &word:i.value()){if(words.size()>=100000)break;words.insert(word);}}
        if(!result.error.isEmpty())combined.error+=root+": "+result.error+'\n';
    }
    indexPolicy().memoryBytes=totalBudget;indexPolicy().progressOffset=0;
    combined.canceled=cancel->load();return combined;
}
