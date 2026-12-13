#pragma once
#include "process_tree.hpp"
#include <QDateTime>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QMap>
#include <QObject>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QTimer>
#include <functional>
namespace TaskGraphs {
struct Node {
    QString id, command;
    QStringList dependencies;
};
inline bool parse(const QJsonObject &object, QMap<QString, Node> &nodes, QString &error) {
    nodes.clear();
    const auto tasks = object.value("tasks").toArray();
    if (tasks.isEmpty() || tasks.size() > 100) {
        error = "Provide 1–100 tasks.";
        return false;
    }
    const QRegularExpression identifier("^[A-Za-z0-9_.-]{1,80}$");
    for (const auto &v : tasks) {
        const auto o = v.toObject();
        Node n{o.value("id").toString(), o.value("command").toString(), {}};
        if (!identifier.match(n.id).hasMatch() || n.command.trimmed().isEmpty() || n.command.size() > 16384 ||
            nodes.contains(n.id)) {
            error = "Invalid or duplicate task.";
            return false;
        }
        for (const auto &d : o.value("dependsOn").toArray())
            n.dependencies.append(d.toString());
        nodes.insert(n.id, n);
    }
    QHash<QString, int> color;
    const auto visit = [&](auto &&self, const QString &id) -> bool {
        if (!nodes.contains(id) || color[id] == 1)
            return false;
        if (color[id] == 2)
            return true;
        color[id] = 1;
        for (const auto &d : nodes[id].dependencies)
            if (!self(self, d))
                return false;
        color[id] = 2;
        return true;
    };
    for (const auto &id : nodes.keys())
        if (!visit(visit, id)) {
            error = "Missing dependency or dependency cycle.";
            return false;
        }
    return true;
}
} // namespace TaskGraphs
class TaskGraphRunner : public QObject {
  public:
    explicit TaskGraphRunner(QObject *parent) : QObject(parent) {}
    ~TaskGraphRunner() override {
        for (auto *p : processes) {
            p->disconnect();
            killProcessTree(p);
        }
    }
    bool start(const QJsonObject &graph, const QString &target, QString &error) {
        if (running()) {
            error = "A graph is already running.";
            return false;
        }
        QMap<QString, TaskGraphs::Node> next;
        if (!TaskGraphs::parse(graph, next, error))
            return false;
        nodes = next;
        states.clear();
        starts.clear();
        stopping = false;
        announced = false;
        maximum = qBound(1, graph.value("maximumParallel").toInt(2), 8);
        QSet<QString> wanted;
        const auto add = [&](auto &&self, const QString &id) -> void {
            if (wanted.contains(id))
                return;
            wanted.insert(id);
            for (const auto &d : nodes[id].dependencies)
                self(self, d);
        };
        if (target.isEmpty())
            for (const auto &id : nodes.keys())
                add(add, id);
        else {
            if (!nodes.contains(target)) {
                error = "Unknown target.";
                return false;
            }
            add(add, target);
        }
        for (const auto &id : wanted)
            states.insert(id, "pending");
        schedule();
        return true;
    }
    bool running() const {
        for (const auto &state : states)
            if (state == "pending" || state == "running")
                return true;
        return false;
    }
    void stop() {
        stopping = true;
        for (auto *p : processes)
            killProcessTree(p);
        for (auto i = states.begin(); i != states.end(); ++i)
            if (i.value() == "pending")
                i.value() = "canceled";
    }
    QString directory;
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    std::function<void(const QString &, const QString &)> output = [](const QString &, const QString &) {};
    std::function<void(const QString &, const QString &, int, qint64)> changed =
        [](const QString &, const QString &, int, qint64) {};
    std::function<void()> finished = [] {};

  private:
    QMap<QString, TaskGraphs::Node> nodes;
    QHash<QString, QString> states;
    QHash<QString, QProcess *> processes;
    QHash<QString, qint64> starts;
    int maximum = 2;
    bool stopping = false, announced = false;
    void schedule() {
        for (const auto &id : states.keys())
            if (states[id] == "pending") {
                bool waiting = false, blocked = false;
                for (const auto &d : nodes[id].dependencies) {
                    waiting |= states.value(d) == "pending" || states.value(d) == "running";
                    blocked |= states.value(d) == "failed" || states.value(d) == "blocked" ||
                               states.value(d) == "canceled";
                }
                if (blocked) {
                    states[id] = "blocked";
                    changed(id, "blocked", -1, 0);
                    continue;
                }
                if (waiting || processes.size() >= maximum || stopping)
                    continue;
                auto *p = new QProcess(this);
                guardProcessTree(p);
                processes.insert(id, p);
                states[id] = "running";
                starts[id] = QDateTime::currentMSecsSinceEpoch();
                changed(id, "running", 0, 0);
                p->setWorkingDirectory(directory);
                p->setProcessEnvironment(environment);
                p->setProcessChannelMode(QProcess::MergedChannels);
                connect(p, &QProcess::readyRead, this, [this, id, p] {
                    output(id, QString::fromUtf8(p->readAll()).left(65536));
                });
                auto settle = [this, id, p](int code) {
                    if (!processes.contains(id))
                        return;
                    output(id, QString::fromUtf8(p->readAll()).left(65536));
                    states[id] = stopping ? "canceled" : code == 0 ? "passed" : "failed";
                    processes.remove(id);
                    changed(id, states[id], code, QDateTime::currentMSecsSinceEpoch() - starts[id]);
                    p->deleteLater();
                    schedule();
                };
                connect(p, &QProcess::finished, this, [settle](int code, QProcess::ExitStatus status) {
                    settle(status == QProcess::NormalExit ? code : -1);
                });
                connect(p, &QProcess::errorOccurred, this, [settle](QProcess::ProcessError e) {
                    if (e == QProcess::FailedToStart)
                        settle(-1);
                });
#ifdef Q_OS_WIN
                if (!environment.value("MYED_WSL_ROOT").isEmpty()) {
                    QStringList args;
                    const auto distro = environment.value("MYED_WSL_DISTRO");
                    if (!distro.isEmpty())
                        args << "--distribution" << distro;
                    args << "--cd" << environment.value("MYED_WSL_ROOT") << "--exec" << "/bin/sh" << "-lc"
                         << nodes[id].command;
                    p->start("wsl.exe", args);
                } else
                    p->start("powershell.exe",
                             {"-NoProfile", "-NonInteractive", "-Command", nodes[id].command});
#else
                p->start("/bin/sh", {"-c", nodes[id].command});
#endif
            }
        if (processes.isEmpty() && running()) {
            for (auto i = states.begin(); i != states.end(); ++i)
                if (i.value() == "pending") {
                    i.value() = "blocked";
                    changed(i.key(), "blocked", -1, 0);
                }
        }
        if (!running() && !announced) {
            announced = true;
            finished();
        }
    }
};
