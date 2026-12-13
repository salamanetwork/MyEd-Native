#pragma once
#include "process_tree.hpp"
#include <QDateTime>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QProcessEnvironment>
#include <QTimer>
#include <functional>

class DapClient : public QObject {
  public:
    explicit DapClient(QObject *parent) : QObject(parent) {
        guardProcessTree(&adapter);
        connect(&adapter, &QProcess::readyReadStandardOutput, this, [this] {
            read();
        });
        connect(&adapter, &QProcess::readyReadStandardError, this, [this] {
            output(QString::fromUtf8(adapter.readAllStandardError()));
        });
        connect(&adapter, &QProcess::finished, this, [this](int code) {
            ready = false;
            pending.clear();
            status(QString("Debug adapter exited (%1)").arg(code));
            event("terminated", {});
        });
        connect(&adapter, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
            if (e == QProcess::FailedToStart) {
                status(adapter.errorString());
                event("terminated", {});
            }
        });
        connect(&adapter, &QProcess::started, this, [this] {
            request("initialize",
                    {{"clientID", "myed"},
                     {"clientName", "MyEd Native"},
                     {"adapterID", "myed-configured"},
                     {"pathFormat", "path"},
                     {"linesStartAt1", true},
                     {"columnsStartAt1", true},
                     {"supportsVariableType", true},
                     {"supportsRunInTerminalRequest", true},
                     {"supportsInvalidatedEvent", true}},
                    [this](const QJsonObject &r) {
                        if (!r.value("success").toBool()) {
                            status(r.value("message").toString());
                            return;
                        }
                        capabilities = r.value("body").toObject();
                        ready = true;
                        initialized();
                    });
        });
        deadline.setInterval(1000);
        connect(&deadline, &QTimer::timeout, this, [this] {
            const auto now = QDateTime::currentMSecsSinceEpoch();
            for (int id : pending.keys())
                if (now - pending.value(id).started > 30000) {
                    auto p = pending.take(id);
                    p.callback({{"success", false}, {"message", "DAP request timed out: " + p.command}});
                }
        });
        deadline.start();
    }
    ~DapClient() override {
        pending.clear();
        adapter.disconnect(this);
        killProcessTree(&adapter);
        for (const auto &p : terminals)
            if (p)
                killProcessTree(p);
    }
    void start(const QString &program, const QStringList &arguments, const QString &root,
               const QProcessEnvironment &environment) {
        pending.clear();
        if (adapter.state() != QProcess::NotRunning) {
            status("Stop the current debug adapter before starting another.");
            return;
        }
        buffer.clear();
        ready = false;
        capabilities = {};
        adapter.setWorkingDirectory(root);
        adapter.setProcessEnvironment(environment);
        sessionEnvironment = environment;
        sessionRoot = root;
        adapter.start(program, arguments, QIODevice::ReadWrite);
    }
    int request(
        const QString &command, const QJsonObject &arguments,
        std::function<void(const QJsonObject &)> callback = [](const QJsonObject &) {}) {
        if (adapter.state() == QProcess::NotRunning) {
            callback({{"success", false}, {"message", "Debug adapter is not running."}});
            return 0;
        }
        if (pending.size() >= 128) {
            callback({{"success", false}, {"message", "Too many pending DAP requests."}});
            return 0;
        }
        const int seq = ++sequence;
        pending.insert(seq, {command, QDateTime::currentMSecsSinceEpoch(), std::move(callback)});
        write({{"seq", seq}, {"type", "request"}, {"command", command}, {"arguments", arguments}});
        return seq;
    }
    void disconnectSession(bool terminate) {
        if (adapter.state() == QProcess::NotRunning)
            return;
        request("disconnect", {{"restart", false}, {"terminateDebuggee", terminate}},
                [this, terminate](const QJsonObject &) {
                    if (terminate)
                        for (const auto &p : terminals)
                            if (p)
                                killProcessTree(p);
                    adapter.terminate();
                });
        QTimer::singleShot(1500, this, [this, terminate] {
            if (terminate)
                for (const auto &p : terminals)
                    if (p)
                        killProcessTree(p);
            if (adapter.state() != QProcess::NotRunning)
                adapter.kill();
        });
    }
    void sendInput(const QByteArray &bytes) {
        if (!terminals.isEmpty() && terminals.last())
            terminals.last()->write(bytes);
    }
    bool running() const {
        return adapter.state() != QProcess::NotRunning;
    }
    bool supports(const QString &key) const {
        return capabilities.value(key).toBool();
    }
    bool ready = false;
    QJsonObject capabilities;
    QString inputPath;
    std::function<void()> initialized = [] {};
    std::function<void(const QString &, const QJsonObject &)> event = [](const QString &,
                                                                         const QJsonObject &) {};
    std::function<void(const QString &)> output = [](const QString &) {}, status = [](const QString &) {};

  private:
    struct Pending {
        QString command;
        qint64 started;
        std::function<void(const QJsonObject &)> callback;
    };
    QProcess adapter;
    QTimer deadline;
    QByteArray buffer;
    int sequence = 0;
    QHash<int, Pending> pending;
    QList<QPointer<QProcess>> terminals;
    QProcessEnvironment sessionEnvironment;
    QString sessionRoot;
    void write(const QJsonObject &object) {
        const auto bytes = QJsonDocument(object).toJson(QJsonDocument::Compact);
        adapter.write("Content-Length: " + QByteArray::number(bytes.size()) + "\r\n\r\n" + bytes);
    }
    void reverse(const QJsonObject &message) {
        const auto command = message.value("command").toString();
        QJsonObject reply{{"seq", ++sequence},
                          {"type", "response"},
                          {"request_seq", message.value("seq")},
                          {"command", command},
                          {"success", false}};
        if (command != "runInTerminal") {
            reply.insert("message", "Unsupported reverse request");
            write(reply);
            return;
        }
        const auto args = message.value("arguments").toObject();
        const auto argv = args.value("args").toArray();
        if (argv.isEmpty() || argv.size() > 256) {
            reply.insert("message", "Invalid terminal launch");
            write(reply);
            return;
        }
        QStringList arguments;
        for (const auto &arg : argv) {
            if (!arg.isString() || arg.toString().size() > 16384) {
                reply.insert("message", "Invalid terminal argument");
                write(reply);
                return;
            }
            arguments.append(arg.toString());
        }
        const auto program = arguments.takeFirst();
        auto environment = sessionEnvironment;
        const auto overrides = args.value("env").toObject();
        for (auto i = overrides.constBegin(); i != overrides.constEnd(); ++i) {
            if (i.value().isNull())
                environment.remove(i.key());
            else
                environment.insert(i.key(), i.value().toString());
        }
        auto *process = new QProcess(this);
        guardProcessTree(process);
        terminals.append(process);
        process->setProcessEnvironment(environment);
        process->setWorkingDirectory(args.value("cwd").toString(sessionRoot));
        connect(process, &QProcess::readyReadStandardOutput, this, [this, process] {
            output(QString::fromUtf8(process->readAllStandardOutput()));
        });
        connect(process, &QProcess::readyReadStandardError, this, [this, process] {
            output(QString::fromUtf8(process->readAllStandardError()));
        });
        connect(process, &QProcess::started, this, [this, process, reply]() mutable {
            reply.insert("success", true);
            reply.insert("body", QJsonObject{{"processId", double(process->processId())},
                                             {"shellProcessId", double(process->processId())}});
            write(reply);
            if (!inputPath.isEmpty()) {
                QFile input(inputPath);
                if (input.size() <= 8 * 1024 * 1024 && input.open(QIODevice::ReadOnly))
                    process->write(input.readAll());
                process->closeWriteChannel();
            }
        });
        connect(process, &QProcess::errorOccurred, this, [this, reply](QProcess::ProcessError e) mutable {
            if (e == QProcess::FailedToStart) {
                reply.insert("message", "Could not launch debuggee console process.");
                write(reply);
            }
        });
        process->start(program, arguments, QIODevice::ReadWrite);
    }
    void read() {
        buffer += adapter.readAllStandardOutput();
        if (buffer.size() > 16 * 1024 * 1024) {
            status("DAP output limit exceeded");
            adapter.kill();
            buffer.clear();
            return;
        }
        while (true) {
            const int delimiter = buffer.indexOf("\r\n\r\n");
            if (delimiter < 0) {
                if (buffer.size() > 8192) {
                    status("Invalid DAP framing");
                    adapter.kill();
                    buffer.clear();
                }
                return;
            }
            int size = -1;
            for (const auto &header : buffer.left(delimiter).split('\n'))
                if (header.toLower().startsWith("content-length:")) {
                    bool ok;
                    size = header.mid(15).trimmed().toInt(&ok);
                    if (!ok)
                        size = -1;
                }
            if (size < 0 || size > 8 * 1024 * 1024) {
                status("Invalid DAP message size");
                adapter.kill();
                buffer.clear();
                return;
            }
            if (buffer.size() < delimiter + 4 + size)
                return;
            QJsonParseError error;
            const auto doc = QJsonDocument::fromJson(buffer.mid(delimiter + 4, size), &error);
            buffer.remove(0, delimiter + 4 + size);
            if (error.error != QJsonParseError::NoError || !doc.isObject()) {
                status("Invalid DAP JSON");
                adapter.kill();
                return;
            }
            const auto m = doc.object();
            const auto type = m.value("type").toString();
            if (type == "response") {
                const int id = m.value("request_seq").toInt();
                if (pending.contains(id)) {
                    auto p = pending.take(id);
                    p.callback(m);
                }
            } else if (type == "event") {
                const auto name = m.value("event").toString();
                const auto body = m.value("body").toObject();
                if (name == "output")
                    output(body.value("output").toString());
                if (name == "capabilities") {
                    const auto extra = body.value("capabilities").toObject();
                    for (auto i = extra.constBegin(); i != extra.constEnd(); ++i)
                        capabilities.insert(i.key(), i.value());
                }
                event(name, body);
            } else if (type == "request")
                reverse(m);
        }
    }
};
