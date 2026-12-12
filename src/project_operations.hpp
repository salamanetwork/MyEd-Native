#pragma once
#include "project_files.hpp"
#include <QCryptographicHash>
#include <QSaveFile>
#include <QRegularExpression>
#include <QUrl>

namespace ProjectOperations {
inline bool inside(const QString &root, const QString &path) {
    const auto relative = QDir(root).relativeFilePath(QDir::cleanPath(QFileInfo(path).absoluteFilePath()));
    if (QDir::isAbsolutePath(relative) || relative == ".." || relative.startsWith("../")) return false;
    auto parent = QFileInfo(path).absolutePath();
    while (parent != QDir(root).absolutePath()) {
        if (QFileInfo(parent).isSymLink() || QDir(parent).isRoot()) return false;
        parent = QFileInfo(parent).absolutePath();
    }
    return !QFileInfo(path).isSymLink();
}
inline QByteArray digest(const QString &path) {
    QFile file(path); if (!file.open(QIODevice::ReadOnly)) return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&file)) return {};
    return hash.result();
}
inline QRegularExpression markdownLinks() {
    return QRegularExpression(R"md(!?\[[^\]\n]*\]\(([^\s)]+)(?:\s+"[^"]*")?\))md");
}
inline QString localLink(const QString &origin, const QString &reference) {
    const QUrl url(reference);
    if (!url.scheme().isEmpty() || reference.startsWith('#') || reference.startsWith("//")) return {};
    if (url.path().isEmpty()) return {};
    return QDir::cleanPath(QFileInfo(origin).dir().absoluteFilePath(url.path()));
}
inline QString relocateMarkdown(const QString &text, const QString &origin, const QString &oldPath, const QString &newPath) {
    struct Edit { int start, length; QString text; };
    QList<Edit> changes;
    auto matches = markdownLinks().globalMatch(text);
    const auto newOrigin = origin == oldPath ? newPath : origin;
    while (matches.hasNext()) {
        const auto match = matches.next();
        const auto reference = match.captured(1);
        const auto target = localLink(origin, reference);
        if (target.isEmpty()) continue;
        const auto destination = target == oldPath ? newPath : target;
        if (target != oldPath && origin != oldPath) continue;
        auto url = QUrl(reference);
        url.setPath(QFileInfo(newOrigin).dir().relativeFilePath(destination));
        changes.append({int(match.capturedStart(1)), int(match.capturedLength(1)), url.toString(QUrl::FullyEncoded)});
    }
    auto output = text;
    for (auto i = changes.crbegin(); i != changes.crend(); ++i) output.replace(i->start, i->length, i->text);
    return output;
}
struct Write { QString path; QByteArray before, after; bool existed = false; };
// Call only after the user has reviewed the complete plan. Roll back already
// written destinations on failure, and surface any rollback failure explicitly.
inline bool applyWrites(const QList<Write> &plan, QString &error) {
    for (const auto &entry : plan) {
        if (QFileInfo(entry.path).isSymLink()) { error = "Refusing a symbolic-link destination: " + entry.path; return false; }
        QFile file(entry.path);
        if (entry.existed != file.exists() || (entry.existed && (!file.open(QIODevice::ReadOnly) || file.size() != entry.before.size() || file.readAll() != entry.before))) {
            error = "File changed since preview: " + entry.path; return false;
        }
    }
    QList<Write> applied;
    for (const auto &entry : plan) {
        QSaveFile output(entry.path);
        if (!QDir().mkpath(QFileInfo(entry.path).absolutePath()) || !output.open(QIODevice::WriteOnly) ||
            output.write(entry.after) != entry.after.size() || !output.commit()) {
            error = "Could not write " + entry.path + ": " + output.errorString();
            for (auto i = applied.crbegin(); i != applied.crend(); ++i) {
                if (!i->existed) { if (!QFile::remove(i->path)) error += "\nRollback failed: " + i->path; }
                else {
                    QSaveFile rollback(i->path);
                    if (!rollback.open(QIODevice::WriteOnly) || rollback.write(i->before) != i->before.size() || !rollback.commit())
                        error += "\nRollback failed: " + i->path;
                }
            }
            return false;
        }
        applied.append(entry);
    }
    return true;
}
}
