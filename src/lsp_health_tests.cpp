#include "completion_policy.hpp"
#include "language_servers.hpp"
#include <QApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QTemporaryDir>
#include <QThread>

int verifyLspHealth(QApplication &app) {
    // Large candidate lists must stop at the cap without allocating provenance when hidden.
    QStringList many;
    many.reserve(100000);
    for (int i = 0; i < 100000; ++i)
        many.append("item" + QString::number(i));
    CompletionCandidates bounded("item", 20, false);
    bounded.append(many, "Workspace");
    if (bounded.words.size() != 20 || bounded.examined != 20 || !bounded.origins.isEmpty())
        return 214;
    CompletionCandidates ordered("item", 3, true, {"item"});
    ordered.append({"other", "itemA", "itemA", "item"}, "Server");
    ordered.append({"itemA", "ITEMB"}, "Document");
    if (ordered.words != QStringList{"itemA", "item", "ITEMB"} || ordered.origins.value("itemA") != "Server")
        return 215;
    QSettings settings;
    settings.setValue("completion/delayMs", 20);
    settings.setValue("completion/languages/Python/delayMs", 90);
    settings.setValue("completion/languages/Python/resultLimit", 50);
    if (completionDelay("Python") != 90 || completionDelay("Rust") != 20 || completionLimit("Python") != 50)
        return 201;
    settings.setValue("completion/languages/Python/resultLimit", 9999);
    if (completionLimit("Python") != 500)
        return 202;
    QTemporaryDir folder;
    if (!folder.isValid())
        return 203;
    OutlineClient client(&app);
    const auto wait = [&](auto predicate, int deadline = 5000) {
        QElapsedTimer clock;
        clock.start();
        while (!predicate() && clock.elapsed() < deadline) {
            app.processEvents(QEventLoop::AllEvents, 20);
            QThread::msleep(5);
        }
        return predicate();
    };
    client.start(QCoreApplication::applicationFilePath(), {"--mock-lsp", "health"}, folder.path());
    client.update(folder.filePath("test.py"), "python", "value = 1");
    if (!wait([&] {
            return client.initialized();
        }))
        return 204;
    if (client.goToDefinition(0, 0, true))
        return 234; // No declarationProvider: never send an unsupported method.
    quint64 sequence = 0;
    client.completions = [&](quint64 id, const QJsonValue &) {
        sequence = id;
    };
    client.requestCompletions(0, 1, 1);
    client.requestCompletions(0, 2, 2);
    if (!wait([&] {
            return sequence == 2;
        }))
        return 205;
    if (client.health().value("canceledCompletions").toInt() < 1)
        return 206;
    bool found = false;
    for (const auto &v : client.health().value("samples").toArray())
        if (v.toObject().value("method") == "textDocument/completion")
            found = true;
    if (!found)
        return 207;
    // A fresh response after metrics are disabled must not retain another timing.
    settings.setValue("lsp/metrics", false);
    const auto count = client.health().value("samples").toArray().size();
    sequence = 0;
    client.requestCompletions(0, 3, 3);
    if (!wait([&] {
            return sequence == 3;
        }))
        return 208;
    if (client.health().value("samples").toArray().size() != count)
        return 209;
    settings.setValue("lsp/requestTimeoutMs", 1000);
    bool timedOut = false;
    client.request(
        "test/noReply", {}, "",
        [&](const QJsonObject &reply) {
            timedOut = reply.contains("error");
        },
        false);
    if (!wait(
            [&] {
                return timedOut;
            },
            4000) ||
        client.health().value("timeouts").toInt() != 1)
        return 210;
    sequence = 0;
    client.requestCompletions(0, 4, 4);
    client.cancelInteractiveRequests();
    if (client.health().value("canceledCompletions").toInt() < 2)
        return 211;
    // The already sent response cannot reappear after explicit cancellation.
    bool barrier = false;
    client.request(
        "test/barrier", {}, "",
        [&](const QJsonObject &) {
            barrier = true;
        },
        false);
    if (!wait([&] {
            return barrier;
        }) ||
        sequence != 0)
        return 212;
    client.stop();
    if (client.health().value("pending").toInt() != 0 || client.running())
        return 213;
    const auto pump = [&](int ms) {
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < ms) {
            app.processEvents(QEventLoop::AllEvents, 20);
            QThread::msleep(5);
        }
    };
    const auto open = [&] {
        client.start(QCoreApplication::applicationFilePath(), {"--mock-lsp", "health"}, folder.path());
        client.update(folder.filePath("test.py"), "python", "value=1");
        return wait([&] {
            return client.initialized();
        });
    };
    settings.setValue("lsp/autoRestart", true);
    settings.setValue("lsp/restartLimit", 1);
    client.resetRetryBudget();
    if (!open())
        return 216;
    client.request("test/crash", {}, "", [](const QJsonObject &) {}, false);
    if (!wait([&] {
            return client.health().value("restartPending").toBool();
        }))
        return 217;
    settings.setValue("lsp/autoRestart", false);
    pump(1300);
    if (client.running() || client.health().value("restartPending").toBool())
        return 218;
    // A request belonging to an old document must not restart the active server.
    settings.setValue("lsp/autoRestart", true);
    settings.setValue("lsp/restartAfterTimeouts", 1);
    client.resetRetryBudget();
    if (!open())
        return 227;
    const auto activePid = client.processId();
    bool staleExpired = false;
    client.request(
        "test/noReply", {}, "",
        [&](const QJsonObject &) {
            staleExpired = true;
        },
        true);
    client.update(folder.filePath("other.py"), "python", "other=2");
    if (!wait(
            [&] {
                return staleExpired;
            },
            4000))
        return 228;
    pump(1300);
    if (client.processId() != activePid || client.health().value("restartPending").toBool())
        return 229;
    client.stop();
    // A nonresponding but still running process can be recovered only when opted in.
    settings.setValue("lsp/autoRestart", true);
    settings.setValue("lsp/restartAfterTimeouts", 1);
    client.resetRetryBudget();
    if (!open())
        return 219;
    const auto previousPid = client.processId();
    client.request("test/noReply", {}, "", [](const QJsonObject &) {}, false);
    if (!wait(
            [&] {
                return client.initialized() && client.processId() != previousPid &&
                       client.health().value("retries").toInt() == 1;
            },
            8000))
        return 220;
    const auto recoveredPid = client.processId();
    const auto timeouts = client.health().value("timeouts").toInt();
    client.request("test/noReply", {}, "", [](const QJsonObject &) {}, false);
    if (!wait(
            [&] {
                return client.health().value("timeouts").toInt() > timeouts;
            },
            4000))
        return 221;
    pump(1300);
    if (client.processId() != recoveredPid || client.health().value("restartPending").toBool())
        return 222;
    client.stop();
    settings.setValue("lsp/restartAfterTimeouts", 0);
    client.resetRetryBudget();
    if (!open())
        return 223;
    client.request("test/crash", {}, "", [](const QJsonObject &) {}, false);
    if (!wait([&] {
            return client.health().value("restartPending").toBool();
        }))
        return 224;
    client.stop();
    pump(1300);
    if (client.running() || client.health().value("restartPending").toBool())
        return 225;
    // A response followed by a crash during stalled-recovery backoff still requires recovery.
    settings.setValue("lsp/restartAfterTimeouts", 1);
    client.resetRetryBudget();
    if (!open())
        return 230;
    const auto beforeCrash = client.processId();
    client.request("test/noReply", {}, "", [](const QJsonObject &) {}, false);
    if (!wait(
            [&] {
                return client.health().value("restartPending").toBool();
            },
            4000))
        return 231;
    bool answered = false;
    client.request(
        "test/barrier", {}, "",
        [&](const QJsonObject &reply) {
            answered = reply.contains("result");
        },
        false);
    if (!wait([&] {
            return answered;
        }))
        return 232;
    client.request("test/crash", {}, "", [](const QJsonObject &) {}, false);
    if (!wait(
            [&] {
                return client.initialized() && client.processId() != beforeCrash;
            },
            6000))
        return 233;
    client.stop();
    // Failed executables must report an error state, not remain 'Starting'.
    client.resetRetryBudget();
    client.start(folder.filePath("missing-server.exe"), {}, folder.path());
    if (!wait([&] {
            return client.lastState != "Starting";
        }))
        return 226;
    settings.setValue("lsp/autoRestart", false);
    client.stop();
    const auto global = folder.filePath("node/global");
    const auto local = folder.filePath("project/node_modules/typescript/lib");
    if (!QDir().mkpath(global + "/node_modules/typescript/lib") || !QDir().mkpath(local))
        return 235;
    for (const auto &path :
         QStringList{global + "/node_modules/typescript/lib/tsserver.js", local + "/tsserver.js"}) {
        QFile output(path);
        if (!output.open(QIODevice::WriteOnly))
            return 236;
        output.write("// fixture");
    }
    const auto localScript = QFileInfo(local + "/tsserver.js").canonicalFilePath();
    if (findTypeScriptRuntime(folder.filePath("project"), global + "/typescript-language-server.exe", {}) !=
        localScript)
        return 237;
    if (findTypeScriptRuntime(folder.filePath("unrelated"), global + "/typescript-language-server.exe", {})
            .isEmpty())
        return 238;
    if (findTypeScriptRuntime(folder.path(), {}, {}, local) != localScript)
        return 239;
    if (!findTypeScriptRuntime(folder.path(), {}, {}, folder.filePath("missing")).isEmpty())
        return 240;
    client.profileKey = "typescript";
    settings.setValue("lsp/typescript/runtimePath", local);
    settings.setValue("lsp/initializeTimeoutMs", 1000);
    const int previousTimeouts = client.health().value("timeouts").toInt();
    client.start(QCoreApplication::applicationFilePath(), {"--mock-lsp", "init-error"}, folder.path());
    if (client.initializationOptions.value("tsserver").toObject().value("path").toString() != localScript)
        return 241;
    if (!wait([&] {
            return client.lastState.contains("TypeScript installation") && client.processId() == 0;
        }))
        return 242;
    QElapsedTimer rejected;
    rejected.start();
    while (rejected.elapsed() < 1200) {
        app.processEvents(QEventLoop::AllEvents, 20);
        QThread::msleep(5);
    }
    if (client.initialized() || client.health().value("timeouts").toInt() != previousTimeouts ||
        !client.lastState.contains("TypeScript installation"))
        return 243;
    settings.remove("lsp/typescript/runtimePath");
    settings.remove("lsp/initializeTimeoutMs");
    client.stop();
    return 0;
}
