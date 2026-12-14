#pragma once
#include <QDir>
#include <QFileInfo>
#include <QStringList>

// Bounded filesystem probes only: never launch npm or install a project dependency.
inline QString findTypeScriptRuntime(const QString &root, const QString &program,
                                     const QStringList &searchPaths, const QString &configured = {}) {
    const auto valid = [](QString path) {
        if (QFileInfo(path).isDir())
            path = QDir(path).filePath("tsserver.js");
        const QFileInfo file(path);
        return file.isFile() && file.isReadable() && file.fileName() == "tsserver.js"
                   ? file.canonicalFilePath()
                   : QString();
    };
    if (!configured.trimmed().isEmpty())
        return valid(configured.trimmed());
    QDir directory(root);
    for (int depth = 0; depth < 32; ++depth) {
        const auto path = valid(directory.filePath("node_modules/typescript/lib/tsserver.js"));
        if (!path.isEmpty())
            return path;
        if (!directory.cdUp())
            break;
    }
    QStringList bases{QFileInfo(program).absolutePath()};
    bases.append(searchPaths);
    bases.removeDuplicates();
    for (const auto &base : bases.mid(0, 256)) {
        const QDir dir(base);
        for (const auto &relative :
             {"node_modules/typescript/lib/tsserver.js", "../lib/node_modules/typescript/lib/tsserver.js",
              "../node_modules/typescript/lib/tsserver.js"}) {
            const auto path = valid(dir.filePath(relative));
            if (!path.isEmpty())
                return path;
        }
    }
    return {};
}
