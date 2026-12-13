#include "index_process.hpp"
#include "settings_registry.hpp"
#include "window.hpp"
#include <QEventLoop>
#include <QTemporaryDir>
static bool waitIndex(const std::function<bool()> &done, int ms = 5000) {
    QEventLoop loop;
    QTimer timer, timeout;
    timer.setInterval(10);
    timeout.setSingleShot(true);
    QObject::connect(&timer, &QTimer::timeout, &loop, [&] {
        if (done())
            loop.quit();
    });
    QObject::connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
    timer.start();
    timeout.start(ms);
    if (!done())
        loop.exec();
    return done();
}
int verifyNextBatch(QApplication &app) {
    QVariantMap parsed;
    QString error;
    if (!parseSettings(settingsSnapshot(), parsed, error))
        return 181;
    if (parseSettings({{"schemaVersion", 1}, {"values", QJsonObject{{"index/memoryMiB", -20}}}}, parsed,
                      error))
        return 182;
    if (parseSettings({{"schemaVersion", 1}, {"values", QJsonObject{{"unknown/runCommand", "bad"}}}}, parsed,
                      error))
        return 183;
    if (!shortcutsConflict(QKeySequence("Ctrl+K"), QKeySequence("Ctrl+K, Ctrl+C")) ||
        shortcutsConflict(QKeySequence("Ctrl+K, Ctrl+C"), QKeySequence("Ctrl+K, Ctrl+U")))
        return 184;
    QTemporaryDir dir, cache;
    if (!dir.isValid() || !cache.isValid())
        return 185;
    for (const auto &name : QStringList{"one.py", "two.rs"}) {
        QFile f(dir.filePath(name));
        if (!f.open(QIODevice::WriteOnly))
            return 186;
        f.write("example_function another_symbol\n");
    }
    QJsonObject request{{"roots", dir.path()},
                        {"cache", cache.path()},
                        {"languages", QJsonObject{{"py", "Python"}, {"rs", "Rust"}}},
                        {"memoryMiB", 16},
                        {"honorGit", false}};
    IndexProcess worker(&app);
    worker.pause(true);
    if (!worker.start(request))
        return 187;
    QEventLoop delay;
    QTimer::singleShot(200, &delay, &QEventLoop::quit);
    delay.exec();
    if (worker.finished)
        return 188;
    worker.pause(false);
    if (!waitIndex([&] {
            return worker.finished;
        }) ||
        !worker.result.error.isEmpty() || worker.result.files != 2 ||
        !worker.result.words.value("Rust").contains("example_function"))
        return 189;
    IndexProcess reused(&app);
    if (!reused.start(request) || !waitIndex([&] {
            return reused.finished;
        }) ||
        reused.result.reused != 2)
        return 190;
    IndexProcess canceled(&app);
    canceled.pause(true);
    if (!canceled.start(request))
        return 191;
    QTimer::singleShot(100, &app, [&] {
        canceled.cancel();
    });
    if (!waitIndex([&] {
            return canceled.finished;
        }) ||
        !canceled.result.canceled)
        return 192;
#ifndef Q_OS_WIN
    if (QFile::link(dir.path(), dir.filePath("cycle"))) {
        auto stop = std::make_shared<std::atomic_bool>(false);
        const auto files = collectProjectFiles(dir.path(), {}, false, false, stop, true);
        if (files.size() != 2)
            return 193;
    }
#endif
    QTemporaryDir rootA, rootB, budgetCache;
    for (const auto &root : QStringList{rootA.path(), rootB.path()}) {
        QFile f(QDir(root).filePath("sample.py"));
        if (!f.open(QIODevice::WriteOnly))
            return 194;
        f.write("function_one function_two");
    }
    const auto oldBudget = indexPolicy().memoryBytes;
    indexPolicy().memoryBytes = 2500;
    auto stopped = std::make_shared<std::atomic_bool>(false);
    auto progress = std::make_shared<std::atomic_int>(0);
    const auto limited = buildWorkspaceIndex(rootA.path() + "\n" + rootB.path(), budgetCache.path(),
                                             {{"py", "Python"}}, {}, false, false, stopped, progress);
    indexPolicy().memoryBytes = oldBudget;
    if (limited.files != 1 || limited.error.isEmpty() || progress->load() != 1)
        return 195;
    return 0;
}
