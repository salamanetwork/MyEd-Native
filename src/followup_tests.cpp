#include "index_process.hpp"
#include "stability.hpp"
#include "window.hpp"
#include <QCryptographicHash>
#include <QDialog>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QTemporaryDir>
#include <cstdio>
namespace {
bool save(const QString &path, const QByteArray &data) {
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(data) == data.size();
}
} // namespace
int verifyStabilityFollowup(QApplication &app) {
    QTemporaryDir dir;
    if (!dir.isValid())
        return 231;
    QString error;
    QSettings current;
    current.setValue("editor/indentWidth", 8);
    const auto backup = Stability::backupSettings(&error);
    if (backup.isEmpty())
        return 232;
    if (!Stability::queueSettingsRestore(backup, error))
        return 233;
    current.setValue("editor/indentWidth", 2);
    if (!Stability::applyPendingSettingsRestore(error) || current.value("editor/indentWidth").toInt() != 8 ||
        current.contains("startup/pendingRestore"))
        return 234;
    if (Stability::queueSettingsRestore(backup, error, "incorrect-preview-hash"))
        return 235;
    if (!Stability::queueSettingsRestore(backup, error))
        return 236;
    const auto staged = current.value("startup/pendingRestore").toMap().value("path").toString();
    save(staged, "changed");
    if (Stability::applyPendingSettingsRestore(error))
        return 237;
    Stability::cancelSettingsRestore();
    if (Stability::adaptiveIndexPause(89, false, 90) || !Stability::adaptiveIndexPause(95, false, 90) ||
        !Stability::adaptiveIndexPause(85, true, 90) || Stability::adaptiveIndexPause(75, true, 90) ||
        !Stability::adaptiveIndexPause(-1, true, 90))
        return 238;
    auto cancel = std::make_shared<std::atomic_bool>(false);
    auto progress = std::make_shared<std::atomic_int>(0);
    const auto source = dir.filePath("file.py"), cache = dir.filePath("cache.json");
    save(source, "original_identifier another_identifier\n");
    const QHash<QString, QString> languages{{"py", "Python"}};
    const auto initial = buildProjectIndex(dir.path(), cache, languages, {}, false, false, cancel, progress);
    if (initial.files != 1 || initial.reused != 0)
        return 239;
    auto valid = readIndexCache(dir.path(), cache);
    if (valid.status != "valid" || valid.files.size() != 1)
        return 240;
    QFile f(cache);
    f.open(QIODevice::ReadOnly);
    auto object = QJsonDocument::fromJson(f.readAll()).object();
    f.close();
    auto entries = object.value("files").toObject();
    auto entry = entries.value("file.py").toObject();
    entry.insert("words", QJsonArray{17});
    entries.insert("file.py", entry);
    object.insert("files", entries);
    save(cache, QJsonDocument(object).toJson());
    const auto invalid = readIndexCache(dir.path(), cache);
    if (invalid.invalidEntries != 1 || !invalid.files.isEmpty())
        return 241;
    const auto rebuilt = buildProjectIndex(dir.path(), cache, languages, {}, false, false, cancel, progress);
    if (rebuilt.reused != 0 || !rebuilt.words.value("Python").contains("original_identifier"))
        return 242;
    const auto reused = buildProjectIndex(dir.path(), cache, languages, {}, false, false, cancel, progress);
    if (reused.reused != 1)
        return 243;
    IndexProcess worker(&app);
    worker.pause(true);
    worker.loadPause(true);
    worker.loadPause(false);
    if (!worker.paused)
        return 244;
    worker.pause(false);
    if (worker.paused || worker.loadPaused)
        return 245;
    // Changing UI timings are exported independently of the synchronous open call.
    Stability::metric("benchmark-cached-switch-ui", 1, "fixture");
    if (Stability::performanceReport().value("samples").toArray().isEmpty())
        return 246;
    Stability::setSafeMode(true);
    {
        Window window;
        window.show();
        app.processEvents();
        if (!window.verifyMaintenanceUi(app))
            return 247;
        window.close();
    }
    Stability::setSafeMode(false);
    std::fprintf(stderr, "Follow-up checks passed: staged restore, preview tamper rejection, adaptive CPU "
                         "hysteresis, corrupt-entry rebuild, cache reuse and manual/load pause separation\n");
    return 0;
}

bool Window::verifyMaintenanceUi(QApplication &app) {
    const auto close = [this, &app](const QString &name) {
        app.processEvents();
        QPointer<QDialog> dialog = findChild<QDialog *>(name);
        if (!dialog || dialog->isModal())
            return false;
        QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QApplication::sendEvent(dialog, &escape);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        return !dialog;
    };
    localSettingsBackups();
    if (!close("SettingsBackups"))
        return false;
    indexCacheMaintenance();
    return close("IndexCacheMaintenance");
}
