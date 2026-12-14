#include "index_process.hpp"
#include <QCoreApplication>
#include <QEventLoop>
#include <QStandardPaths>
#include <cstdio>

static bool save(const QString &path, const QByteArray &bytes) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}
static QByteArray load(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}
static int verifyIndex(QCoreApplication &app) {
    QTemporaryDir temp;
    if (!temp.isValid())
        return 1;
    const auto root = temp.filePath("project");
    QDir().mkpath(root);
    const auto py = QDir(root).filePath("sample.py"), rust = QDir(root).filePath("sample.rs");
    const auto legacy = temp.filePath("legacy.json"), cache = temp.filePath("verified.json");
    const QByteArray original = "def alpha_symbol(): pass\n", modified = "def bravo_symbol(): pass\n";
    if (original.size() != modified.size() || !save(py, original) || !save(rust, "fn rust_symbol() {}\n"))
        return 2;
    const QHash<QString, QString> languages{{"py", "Python"}, {"rs", "Rust"}};
    const auto cancel = std::make_shared<std::atomic_bool>(false);
    const auto progress = std::make_shared<std::atomic_int>(0);
    indexPolicy() = IndexPolicy{};
    const auto build = [&](const QString &path) {
        return buildProjectIndex(root, path, languages, {}, false, false, cancel, progress);
    };
    const auto first = build(legacy), second = build(legacy);
    if (first.files != 2 || first.parsed != 2 || first.hashedFiles != 0 || second.reused != 2)
        return 3;
    if (!save(cache, load(legacy)))
        return 4;
    indexPolicy().verifyContentHashes = true;
    const auto promoted = build(cache), warm = build(cache);
    if (promoted.parsed != 2 || promoted.hashedFiles != 2 || promoted.reused != 0 || warm.verified != 2 ||
        warm.reused != 2 || warm.parsed != 0)
        return 5;
    const auto stamp = QFileInfo(py).lastModified();
    if (!save(py, modified))
        return 6;
    QFile file(py);
    if (!file.open(QIODevice::ReadWrite) || !file.setFileTime(stamp, QFileDevice::FileModificationTime))
        return 7;
    file.close();
    if (QFileInfo(py).lastModified() != stamp || QFileInfo(py).size() != original.size())
        return 8;
    const auto changed = build(cache);
    if (changed.reused != 1 || changed.verified != 1 || changed.parsed != 1 ||
        !changed.words.value("Python").contains("bravo_symbol") ||
        changed.words.value("Python").contains("alpha_symbol"))
        return 9;
    const auto decoded = indexResultFromJson(indexResultJson(changed));
    if (decoded.hashedFiles != changed.hashedFiles || decoded.hashedBytes != changed.hashedBytes ||
        decoded.verified != 1 || decoded.parsed != 1)
        return 10;
    indexPolicy().verifyContentHashes = false;
    const auto legacyReuse = build(legacy);
    if (legacyReuse.reused != 2 || !legacyReuse.words.value("Python").contains("alpha_symbol"))
        return 11;
    indexPolicy().verifyContentHashes = true;
    auto object = QJsonDocument::fromJson(load(cache)).object();
    auto entries = object.value("files").toObject();
    auto e = entries.value("sample.py").toObject();
    e.insert("sha256", "not-a-digest");
    entries.insert("sample.py", e);
    object.insert("files", entries);
    if (!save(cache, QJsonDocument(object).toJson()))
        return 12;
    if (readIndexCache(root, cache).invalidEntries != 1)
        return 13;
    const auto repaired = build(cache);
    if (repaired.parsed != 1 || repaired.reused != 1)
        return 14;
    // A syntactically valid but wrong digest must also cause a cache miss.
    object = QJsonDocument::fromJson(load(cache)).object();
    entries = object.value("files").toObject();
    e = entries.value("sample.py").toObject();
    e.insert("sha256", QString(64, '0'));
    entries.insert("sample.py", e);
    object.insert("files", entries);
    if (!save(cache, QJsonDocument(object).toJson()) || build(cache).parsed != 1)
        return 15;
    if (!save(QDir(root).filePath("large.py"), QByteArray(9 * 1024 * 1024, 'x')))
        return 16;
    if (build(cache).skipped != 1)
        return 17;
    const auto before = load(cache);
    const auto pause = temp.filePath("pause");
    if (!save(pause, "paused"))
        return 18;
    const auto policy = indexPolicy();
    auto task = std::async(std::launch::async, [&, policy] {
        indexPolicy() = policy;
        indexPolicy().pausePath = pause;
        return build(cache);
    });
    const bool wasPaused = task.wait_for(std::chrono::milliseconds(100)) == std::future_status::timeout;
    cancel->store(true);
    const bool stopped = task.wait_for(std::chrono::seconds(2)) == std::future_status::ready;
    QFile::remove(pause);
    const auto stoppedResult = task.get();
    if (!wasPaused || !stopped || !stoppedResult.canceled || load(cache) != before)
        return 19;
    cancel->store(false);
    // Use the actual separate worker transport to verify policy and counters cross IPC.
    IndexProcess worker(&app);
    QJsonObject kinds{{"py", "Python"}, {"rs", "Rust"}};
    if (!worker.start({{"roots", root},
                       {"cache", temp.filePath("worker-cache")},
                       {"languages", kinds},
                       {"verifyContentHashes", true},
                       {"honorGit", false},
                       {"reveal", false},
                       {"memoryMiB", 16}}))
        return 20;
    QElapsedTimer clock;
    clock.start();
    while (!worker.finished && clock.elapsed() < 10000) {
        app.processEvents(QEventLoop::AllEvents, 20);
        QThread::msleep(5);
    }
    if (!worker.finished || !worker.result.error.isEmpty() || worker.result.files != 2 ||
        worker.result.hashedFiles != 2 || worker.result.parsed != 2 ||
        worker.summary().value("hashedFiles").toInt() != 2)
        return 21;
    const auto cacheFiles = QDir(temp.filePath("worker-cache")).entryInfoList({"*.json"}, QDir::Files);
    if (cacheFiles.size() != 1)
        return 22;
    const auto workerCache = cacheFiles.first().absoluteFilePath();
    const auto savedCache = load(workerCache);
    const auto pumpUntil = [&](auto predicate, int ms) {
        QElapsedTimer t;
        t.start();
        while (!predicate() && t.elapsed() < ms) {
            app.processEvents(QEventLoop::AllEvents, 20);
            QThread::msleep(5);
        }
        return predicate();
    };
    const QJsonObject request{{"roots", root},      {"cache", temp.filePath("worker-cache")},
                              {"languages", kinds}, {"verifyContentHashes", true},
                              {"honorGit", false},  {"reveal", false},
                              {"memoryMiB", 16}};
    QSettings().setValue("index/cancelGraceMs", 1500);
    IndexProcess paused(&app);
    paused.pause(true);
    if (!paused.start(request) || !pumpUntil(
                                      [&] {
                                          return paused.pid() != 0;
                                      },
                                      3000))
        return 23;
    paused.cancel();
    if (!pumpUntil(
            [&] {
                return paused.finished;
            },
            4000) ||
        paused.summary().value("cancelMode").toString() != "cooperative" || load(workerCache) != savedCache)
        return 24;
    QSettings().setValue("index/cancelGraceMs", 0);
    IndexProcess forced(&app);
    forced.pause(true);
    if (!forced.start(request) || !pumpUntil(
                                      [&] {
                                          return forced.pid() != 0;
                                      },
                                      3000))
        return 25;
    forced.cancel();
    if (!pumpUntil(
            [&] {
                return forced.finished;
            },
            3000) ||
        forced.summary().value("cancelMode").toString() != "forced")
        return 26;
    indexPolicy() = IndexPolicy{};
    std::fprintf(stderr, "Index consistency probe passed: metadata-preserving edits, digest validation, "
                         "cache reuse, pause cancellation and worker IPC.\n");
    return 0;
}
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    if (argc == 3 && QByteArray(argv[1]) == "--index-worker")
        return runIndexWorker(app.arguments().value(2));
    app.setOrganizationName("MyEdTests");
    app.setApplicationName("IndexConsistencyProbe");
    QStandardPaths::setTestModeEnabled(true);
    QTemporaryDir settings;
    if (!settings.isValid())
        return 254;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    QSettings::setPath(QSettings::IniFormat, QSettings::SystemScope, settings.path());
    const int result = verifyIndex(app);
    if (result)
        std::fprintf(stderr, "Index consistency failure: %d\n", result);
    return result;
}
