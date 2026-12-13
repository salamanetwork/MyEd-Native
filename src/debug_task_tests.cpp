#include "dap_client.hpp"
#include "editor_config.hpp"
#include "project_index.hpp"
#include "task_graph.hpp"
#include "uri_mapping.hpp"
#include <QApplication>
#include <QEventLoop>
#include <QTemporaryDir>
#include <iostream>
#ifdef Q_OS_WIN
#include <fcntl.h>
#include <io.h>
#endif
int runMockDebugAdapter() {
#ifdef Q_OS_WIN
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    int sequence = 0;
    const auto send = [&](QJsonObject object) {
        object.insert("seq", ++sequence);
        const auto bytes = QJsonDocument(object).toJson(QJsonDocument::Compact);
        std::cout << "Content-Length: " << bytes.size() << "\r\n\r\n";
        std::cout.write(bytes.constData(), bytes.size());
        std::cout.flush();
    };
    std::string line;
    while (std::getline(std::cin, line)) {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (line.rfind("Content-Length:", 0) != 0)
            continue;
        int size = 0;
        try {
            size = std::stoi(line.substr(15));
        } catch (...) {
            return 1;
        }
        if (size < 0 || size > 1024 * 1024)
            return 2;
        while (std::getline(std::cin, line) && line != "\r" && !line.empty()) {
        }
        std::string body(size, '\0');
        std::cin.read(body.data(), size);
        const auto message = QJsonDocument::fromJson(QByteArray::fromStdString(body)).object();
        if (message.value("type").toString() == "response") {
            send({{"type", "event"},
                  {"event", "output"},
                  {"body",
                   QJsonObject{{"output", message.value("success").toBool() ? "reverse-terminal-ok"
                                                                            : "reverse-terminal-failed"}}}});
            continue;
        }
        const auto command = message.value("command").toString();
        QJsonObject result;
        if (command == "initialize")
            result = {{"supportsConfigurationDoneRequest", true},
                      {"supportsSetVariable", true},
                      {"supportsConditionalBreakpoints", true},
                      {"supportsHitConditionalBreakpoints", true},
                      {"supportsLogPoints", true}};
        if (command == "threads")
            result = {{"threads", QJsonArray{QJsonObject{{"id", 1}, {"name", "Main"}}}}};
        if (command == "stackTrace")
            result = {{"stackFrames",
                       QJsonArray{QJsonObject{{"id", 10}, {"name", "main"}, {"line", 1}, {"column", 1}}}}};
        if (command == "scopes")
            result = {{"scopes", QJsonArray{QJsonObject{{"name", "Locals"}, {"variablesReference", 20}}}}};
        if (command == "variables")
            result = {{"variables",
                       QJsonArray{QJsonObject{
                           {"name", "value"}, {"value", "42"}, {"type", "int"}, {"variablesReference", 0}}}}};
        if (command == "evaluate" || command == "setVariable")
            result = {{"result", "43"}, {"value", "43"}, {"variablesReference", 0}};
        send({{"type", "response"},
              {"request_seq", message.value("seq")},
              {"command", command},
              {"success", true},
              {"body", result}});
        if (command == "launch")
            send({{"type", "event"}, {"event", "initialized"}, {"body", QJsonObject{}}});
        if (command == "configurationDone")
            send({{"type", "event"},
                  {"event", "stopped"},
                  {"body", QJsonObject{{"threadId", 1}, {"reason", "breakpoint"}}}});
        if (command == "myedReverseTest")
            send({{"type", "request"},
                  {"seq", 999},
                  {"command", "runInTerminal"},
                  {"arguments",
                   QJsonObject{{"args", QJsonArray{QCoreApplication::applicationFilePath(), "--mock-task"}},
                               {"cwd", QDir::tempPath()}}}});
        if (command == "disconnect")
            return 0;
    }
    return 0;
}
static bool spinDebug(const std::function<bool()> &done, int milliseconds = 5000) {
    if (done())
        return true;
    QEventLoop loop;
    QTimer timer, timeout;
    timer.setInterval(20);
    timeout.setSingleShot(true);
    QObject::connect(&timer, &QTimer::timeout, &loop, [&] {
        if (done())
            loop.quit();
    });
    QObject::connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
    timer.start();
    timeout.start(milliseconds);
    loop.exec();
    return done();
}
int verifyDebugAndTasks(QApplication &app) {
    QTemporaryDir directory;
    if (!directory.isValid())
        return 161;
    QFile config(directory.filePath(".editorconfig"));
    if (!config.open(QIODevice::WriteOnly))
        return 162;
    config.write("root = true\n[*.{py,pyi}]\nindent_size = 2\nindent_style = "
                 "space\n[tests/**/test?.py]\nindent_size = 4\n");
    config.close();
    const auto settings = EditorConfig::load(directory.filePath("module.py"));
    if (settings.values.value("indent_size") != "2" ||
        !EditorConfig::matches("tests/**/test?.py", "tests/test1.py") ||
        !EditorConfig::matches("file{1..3}.txt", "file2.txt"))
        return 163;
    const auto uri = QUrl::fromLocalFile("C:/Project/src/a.cpp").toString(QUrl::FullyEncoded);
    const auto mapped = UriMapping::translate(uri, "C:/Project", "/mnt/c/Project");
    if (!mapped.toString().contains("/mnt/c/Project/src/a.cpp") ||
        UriMapping::translate(mapped, "/mnt/c/Project", "C:/Project").toString() != uri)
        return 164;
    QMap<QString, TaskGraphs::Node> graphNodes;
    QString graphError;
    if (TaskGraphs::parse(
            {{"tasks",
              QJsonArray{QJsonObject{{"id", "a"}, {"command", "echo a"}, {"dependsOn", QJsonArray{"b"}}},
                         QJsonObject{{"id", "b"}, {"command", "echo b"}, {"dependsOn", QJsonArray{"a"}}}}}},
            graphNodes, graphError))
        return 165;
    TaskGraphRunner graph(&app);
    graph.directory = directory.path();
    bool finished = false;
    QMap<QString, QString> states;
    graph.finished = [&] {
        finished = true;
    };
    graph.changed = [&](const QString &id, const QString &state, int, qint64) {
        states[id] = state;
    };
    if (!graph.start({{"maximumParallel", 2},
                      {"tasks", QJsonArray{QJsonObject{{"id", "fail"}, {"command", "exit 7"}},
                                           QJsonObject{{"id", "blocked"},
                                                       {"command", "echo should-not-run"},
                                                       {"dependsOn", QJsonArray{"fail"}}},
                                           QJsonObject{{"id", "pass"}, {"command", "echo okay"}}}}},
                     {}, graphError) ||
        !spinDebug(
            [&] {
                return finished;
            },
            8000) ||
        states["fail"] != "failed" || states["blocked"] != "blocked" || states["pass"] != "passed")
        return 166;
    QTemporaryDir sources, cache;
    if (!sources.isValid() || !cache.isValid())
        return 171;
    QFile pythonSource(sources.filePath("sample.py")), rustSource(sources.filePath("sample.rs"));
    if (!pythonSource.open(QIODevice::WriteOnly) || !rustSource.open(QIODevice::WriteOnly))
        return 172;
    pythonSource.write("def original_python_name(): pass\n");
    rustSource.write("fn original_rust_name() {}\n");
    pythonSource.close();
    rustSource.close();
    const QHash<QString, QString> languages{{"py", "Python"}, {"rs", "Rust"}};
    const auto canceledIndex = std::make_shared<std::atomic_bool>(false);
    const auto progress = std::make_shared<std::atomic_int>(0);
    const auto cachedFile = cache.filePath("index.json");
    const auto firstIndex =
        buildProjectIndex(sources.path(), cachedFile, languages, {}, false, false, canceledIndex, progress);
    const auto reusedIndex =
        buildProjectIndex(sources.path(), cachedFile, languages, {}, false, false, canceledIndex, progress);
    if (firstIndex.files != 2 || firstIndex.reused != 0 || reusedIndex.reused != 2 ||
        !firstIndex.error.isEmpty())
        return 173;
    if (!pythonSource.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return 174;
    pythonSource.write("def changed_python_longer_name(): return 123\n");
    pythonSource.close();
    const auto changedIndex =
        buildProjectIndex(sources.path(), cachedFile, languages, {}, false, false, canceledIndex, progress);
    if (changedIndex.reused != 1 ||
        !changedIndex.words.value("Python").contains("changed_python_longer_name") ||
        changedIndex.words.value("Python").contains("original_python_name"))
        return 175;
    QFile cached(cachedFile);
    if (!cached.open(QIODevice::ReadOnly))
        return 176;
    const auto beforeCancel = cached.readAll();
    cached.close();
    canceledIndex->store(true);
    if (!buildProjectIndex(sources.path(), cachedFile, languages, {}, false, false, canceledIndex, progress)
             .canceled ||
        !cached.open(QIODevice::ReadOnly) || cached.readAll() != beforeCancel)
        return 177;
    DapClient client(&app);
    bool initialized = false, stopped = false;
    QString output;
    client.initialized = [&] {
        initialized = true;
    };
    client.event = [&](const QString &name, const QJsonObject &) {
        if (name == "initialized")
            client.request("configurationDone", {});
        if (name == "stopped")
            stopped = true;
    };
    client.output = [&](const QString &text) {
        output += text;
    };
    client.start(QCoreApplication::applicationFilePath(), {"--mock-dap"}, directory.path(),
                 QProcessEnvironment::systemEnvironment());
    if (!spinDebug([&] {
            return initialized;
        }) ||
        !client.supports("supportsSetVariable"))
        return 167;
    client.request("launch", {});
    if (!spinDebug([&] {
            return stopped;
        }))
        return 168;
    bool replied = false;
    client.request("variables", {{"variablesReference", 20}}, [&](const QJsonObject &r) {
        replied = r.value("body")
                      .toObject()
                      .value("variables")
                      .toArray()
                      .first()
                      .toObject()
                      .value("value")
                      .toString() == "42";
    });
    if (!spinDebug([&] {
            return replied;
        }))
        return 169;
    QFile input(directory.filePath("input.txt"));
    input.open(QIODevice::WriteOnly);
    input.write("debug-stdin-token");
    input.close();
    client.inputPath = input.fileName();
    client.request("myedReverseTest", {});
    if (!spinDebug([&] {
            return output.contains("debug-stdin-token") && output.contains("reverse-terminal-ok");
        }))
        return 170;
    client.disconnectSession(true);
    return 0;
}
