#pragma once
#include "process_tree.hpp"
#include <QDir>
#include <QFileInfo>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QRegularExpression>
#include <QTimer>
#include <functional>
#include <memory>
namespace GitTools {
struct Result {
    int code = -1;
    QByteArray output, error;
    bool ok() const {
        return code == 0;
    }
};
inline QProcess *run(QObject *owner, const QString &root, const QStringList &args,
                     std::function<void(Result)> done, const QByteArray &input = {}, int timeout = 30000) {
    auto *p = new QProcess(owner);
    guardProcessTree(p);
    p->setWorkingDirectory(root);
    auto environment = QProcessEnvironment::systemEnvironment();
    environment.insert("GIT_TERMINAL_PROMPT", "0");
    environment.insert("GIT_PAGER", "cat");
    p->setProcessEnvironment(environment);
    auto result = std::make_shared<Result>();
    auto settled = std::make_shared<bool>(false);
    auto finish = [p, result, settled, done](int code) {
        if (*settled)
            return;
        *settled = true;
        result->code = code;
        result->output += p->readAllStandardOutput();
        result->error += p->readAllStandardError();
        p->deleteLater();
        done(*result);
    };
    QObject::connect(p, &QProcess::started, p, [p, input] {
        if (!input.isEmpty())
            p->write(input);
        p->closeWriteChannel();
    });
    QObject::connect(p, &QProcess::readyReadStandardOutput, p, [p, result] {
        result->output += p->readAllStandardOutput();
        if (result->output.size() > 16 * 1024 * 1024) {
            result->error += "Output limit reached";
            killProcessTree(p);
        }
    });
    QObject::connect(p, &QProcess::readyReadStandardError, p, [p, result] {
        result->error = (result->error + p->readAllStandardError()).right(128 * 1024);
    });
    QObject::connect(p, &QProcess::errorOccurred, owner, [finish](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart)
            finish(-1);
    });
    QObject::connect(p, &QProcess::finished, owner, [finish](int code, QProcess::ExitStatus status) {
        finish(status == QProcess::NormalExit ? code : -1);
    });
    QTimer::singleShot(timeout, p, [p, result] {
        if (p->state() != QProcess::NotRunning) {
            result->error += "\nGit command timed out";
            killProcessTree(p);
        }
    });
    p->start("git", args);
    return p;
}
struct Status {
    QString state, path, original;
};
inline QList<Status> status(const QByteArray &bytes) {
    QList<Status> result;
    const auto records = bytes.split('\0');
    for (int i = 0; i < records.size(); ++i) {
        const auto &r = records[i];
        if (r.size() < 4)
            continue;
        Status s{QString::fromLatin1(r.left(2)), QString::fromUtf8(r.mid(3)), {}};
        if (s.state.contains('R') || s.state.contains('C')) {
            if (++i >= records.size())
                break;
            s.original = QString::fromUtf8(records[i]);
        }
        result.append(s);
    }
    return result;
}
struct Hunk {
    QString header;
    QByteArray patch;
    int oldStart = 0, oldCount = 0, newStart = 0, newCount = 0;
};
inline QList<Hunk> hunks(const QByteArray &patch) {
    QList<Hunk> result;
    QByteArray fileHeader;
    Hunk current;
    bool active = false;
    const QRegularExpression header("^@@ -(\\d+)(?:,(\\d+))? \\+(\\d+)(?:,(\\d+))? @@");
    for (const auto &line : patch.split('\n')) {
        if (line.startsWith("diff --git ")) {
            if (active)
                result.append(current);
            current = {};
            active = false;
            fileHeader = line + '\n';
            continue;
        }
        const auto match = header.match(QString::fromUtf8(line));
        if (match.hasMatch()) {
            if (active)
                result.append(current);
            current = {
                QString::fromUtf8(line),   fileHeader + line + '\n',
                match.captured(1).toInt(), match.captured(2).isEmpty() ? 1 : match.captured(2).toInt(),
                match.captured(3).toInt(), match.captured(4).isEmpty() ? 1 : match.captured(4).toInt()};
            active = true;
        } else if (active) {
            if (!line.isEmpty())
                current.patch += line + '\n';
        } else
            fileHeader += line + '\n';
    }
    if (active)
        result.append(current);
    return result;
}
inline bool safeRelative(const QString &path) {
    return !path.isEmpty() && !QDir::isAbsolutePath(path) && path != ".." &&
           !QDir::cleanPath(path).startsWith("../") && !path.contains(QChar::Null);
}
} // namespace GitTools
