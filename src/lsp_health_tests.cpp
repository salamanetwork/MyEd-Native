#include "completion_policy.hpp"
#include "language_servers.hpp"
#include <QApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QTemporaryDir>
#include <QThread>

int verifyLspHealth(QApplication &app) {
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
    return 0;
}
