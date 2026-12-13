#pragma once
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#include <QSettings>
#include <QSet>
#include <QThreadPool>
#include <atomic>
#include <memory>

inline QStringList sharedProjectExclusions() {
    return QSettings().value("project/exclusions", QSettings().value("index/excludedFolders",
        QStringList{".git", ".svn", "node_modules", ".venv", "venv", "build", "dist", "target"})).toStringList();
}
inline bool projectPathAllowed(const QString &relative, const QStringList &excluded) {
    const auto parts = relative.split('/');
    if (parts.contains(".git") || parts.contains(".svn")) return false;
    if (QDir::match(excluded, relative)) return false;
    for (const auto &part : parts) if (QDir::match(excluded, part)) return false;
    return true;
}
inline QStringList collectProjectFiles(const QString &root, const QStringList &excluded, bool honorGit,
    bool reveal, const std::shared_ptr<std::atomic_bool> &cancel, bool followSymlinks = false) {
    QStringList result;
    const auto include = [&](const QString &relative) {
        if (cancel->load() || result.size() >= 50000 || !projectPathAllowed(relative, reveal ? QStringList{} : excluded)) return;
        const QFileInfo info(QDir(root).filePath(relative));
        if (info.isFile() && (!info.isSymLink() || followSymlinks)) result.append(info.absoluteFilePath());
    };
    const auto git = QStandardPaths::findExecutable("git");
    if (honorGit && !reveal && !followSymlinks && !git.isEmpty()) {
        QProcess process;
        process.setWorkingDirectory(root);
        process.start(git, {"ls-files", "--cached", "--others", "--exclude-standard", "-z"});
        if (process.waitForStarted(1000)) {
            QByteArray output;
            int elapsed = 0;
            while (process.state() != QProcess::NotRunning && !cancel->load() && elapsed < 10000 && output.size() < 16 * 1024 * 1024) {
                process.waitForFinished(50); elapsed += 50; output += process.readAllStandardOutput();
                process.readAllStandardError();
            }
            if (process.state() != QProcess::NotRunning) { process.kill(); process.waitForFinished(200); }
            else if (process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0 && !cancel->load()) {
                output += process.readAllStandardOutput();
                QSet<QString> seen;
                for (const auto &name : output.split('\0')) {
                    if (name.isEmpty()) continue;
                    const auto relative = QString::fromUtf8(name);
                    if (!seen.contains(relative)) { seen.insert(relative); include(relative); }
                }
                result.sort(); return result;
            }
        }
    }
    QStringList pending{root};
    QSet<QString> visited;
    while (!pending.isEmpty() && !cancel->load() && result.size() < 50000) {
        QDir folder(pending.takeLast());
        const auto canonical=QFileInfo(folder.absolutePath()).canonicalFilePath();
        if(canonical.isEmpty()||visited.contains(canonical))continue;visited.insert(canonical);
        for (const auto &info : folder.entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | (followSymlinks ? QDir::Filters() : QDir::NoSymLinks) | QDir::Readable | QDir::Hidden)) {
            if (cancel->load()) break;
            if(!followSymlinks && info.isJunction())continue;
            const auto resolved=QDir(QFileInfo(root).canonicalFilePath()).relativeFilePath(info.canonicalFilePath());
            if(resolved==".."||resolved.startsWith("../")||QDir::isAbsolutePath(resolved))continue;
            const auto relative = QDir(root).relativeFilePath(info.absoluteFilePath());
            if (!projectPathAllowed(relative, reveal ? QStringList{} : excluded)) continue;
            if (info.isDir()) pending.append(info.absoluteFilePath()); else include(relative);
        }
    }
    result.sort(); return result;
}
class AsyncProjectFiles {
    struct State {
        std::atomic_bool complete{false};
        std::shared_ptr<std::atomic_bool> cancel = std::make_shared<std::atomic_bool>(false);
        QStringList files;
    };
    std::shared_ptr<State> state = std::make_shared<State>();
    qsizetype position = 0;
public:
    explicit AsyncProjectFiles(const QString &root) {
        const auto excluded = sharedProjectExclusions();
        const bool honorGit = QSettings().value("project/respectGitignore", true).toBool();
        const bool reveal = QSettings().value("project/revealExcluded", false).toBool();
        const auto captured = state;
        QThreadPool::globalInstance()->start([=] {
            captured->files = collectProjectFiles(root, excluded, honorGit, reveal, captured->cancel);
            captured->complete.store(true);
        });
    }
    ~AsyncProjectFiles() { state->cancel->store(true); }
    bool ready() const { return state->complete.load(); }
    bool hasNext() const { return ready() && position < state->files.size(); }
    QString next() { return hasNext() ? state->files.at(position++) : QString(); }
};
