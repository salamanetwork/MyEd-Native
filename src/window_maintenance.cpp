#include "index_cache.hpp"
#include "index_process.hpp"
#include "stability.hpp"
#include "window.hpp"
#include <QCheckBox>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDialogButtonBox>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QVBoxLayout>
namespace {
QString backupValue(const QString &key, const QVariant &value) {
    if (key.contains("token", Qt::CaseInsensitive) || key.contains("password", Qt::CaseInsensitive) ||
        key.contains("secret", Qt::CaseInsensitive))
        return QObject::tr("[hidden]");
    const auto type = value.metaType().id();
    if (type == QMetaType::QVariantMap || type == QMetaType::QVariantList || type == QMetaType::QStringList)
        return QString::fromUtf8(QJsonDocument(QJsonObject{{"value", QJsonValue::fromVariant(value)}})
                                     .toJson(QJsonDocument::Compact))
            .left(500);
    return value.toString().left(500);
}
} // namespace
void Window::localSettingsBackups() {
    auto *dialog = new QDialog(this);
    dialog->setObjectName("SettingsBackups");
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("Local Settings Backups — Preview Restore"));
    dialog->resize(950, 650);
    auto *layout = new QVBoxLayout(dialog);
    auto *note =
        new QLabel(tr("Choose a local backup and review every changed key. Restore is queued for the next "
                      "normal launch, including any saved tool/server commands. Save and close MyEd "
                      "yourself; no files or running session are replaced now. A fresh pre-restore backup is "
                      "kept. Other MyEd processes must be closed at application time."),
                   dialog);
    note->setWordWrap(true);
    layout->addWidget(note);
    auto *list = new QListWidget(dialog);
    layout->addWidget(list);
    const auto folder = Stability::dataFolder() + "/settings-backups";
    for (const auto &f : QDir(folder).entryInfoList({"settings-*.ini"}, QDir::Files, QDir::Time)) {
        auto *row = new QListWidgetItem(f.fileName(), list);
        row->setData(Qt::UserRole, f.absoluteFilePath());
    }
    auto *changes = new QTreeWidget(dialog);
    changes->setRootIsDecorated(false);
    changes->setHeaderLabels({tr("Setting"), tr("Current"), tr("Backup")});
    changes->setColumnWidth(0, 300);
    layout->addWidget(changes);
    auto *status = new QLabel(dialog);
    status->setWordWrap(true);
    layout->addWidget(status);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    auto *restore = buttons->addButton(tr("Queue Restore…"), QDialogButtonBox::ActionRole);
    auto *cancel = buttons->addButton(tr("Cancel Queued Restore"), QDialogButtonBox::ActionRole);
    restore->setEnabled(false);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::close);
    connect(cancel, &QPushButton::clicked, dialog, [status] {
        Stability::cancelSettingsRestore();
        status->setText(QObject::tr("Queued restore canceled. Current settings were preserved."));
    });
    connect(list, &QListWidget::currentItemChanged, dialog, [changes, status, restore](QListWidgetItem *row) {
        changes->clear();
        restore->setEnabled(false);
        if (!row)
            return;
        QFile source(row->data(Qt::UserRole).toString());
        if (!source.open(QIODevice::ReadOnly) || source.size() > 4 * 1024 * 1024) {
            status->setText(QObject::tr("Backup unreadable or exceeds 4 MiB"));
            return;
        }
        const auto before = QCryptographicHash::hash(source.readAll(), QCryptographicHash::Sha256).toHex();
        source.close();
        QVariantMap incoming;
        QString error;
        if (!Stability::previewSettingsBackup(row->data(Qt::UserRole).toString(), incoming, error)) {
            status->setText(error);
            return;
        }
        if (!source.open(QIODevice::ReadOnly) ||
            QCryptographicHash::hash(source.readAll(), QCryptographicHash::Sha256).toHex() != before) {
            status->setText(QObject::tr("Backup changed while reading. Select again."));
            return;
        }
        row->setData(Qt::UserRole + 1, QString::fromLatin1(before));
        QSettings current;
        QSet<QString> keys;
        for (const auto &k : current.allKeys())
            if (k != "startup/pendingRestore")
                keys.insert(k);
        for (auto i = incoming.begin(); i != incoming.end(); ++i)
            keys.insert(i.key());
        QStringList sorted = keys.values();
        sorted.sort();
        int count = 0;
        for (const auto &key : sorted)
            if (current.value(key) != incoming.value(key) ||
                current.contains(key) != incoming.contains(key)) {
                new QTreeWidgetItem(changes, {key,
                                              current.contains(key) ? backupValue(key, current.value(key))
                                                                    : QObject::tr("[absent]"),
                                              incoming.contains(key) ? backupValue(key, incoming.value(key))
                                                                     : QObject::tr("[removed]")});
                ++count;
            }
        status->setText(
            QObject::tr("%1 changed settings. Values with secret-related names are hidden.").arg(count));
        restore->setEnabled(true);
    });
    connect(restore, &QPushButton::clicked, dialog, [this, dialog, list, status] {
        if (!list->currentItem())
            return;
        if (windowRegistry().size() > 1) {
            problem(tr("Close other MyEd windows before queuing a complete settings restore."));
            return;
        }
        if (QMessageBox::question(dialog, tr("Restore on Next Normal Launch"),
                                  tr("Apply this complete backup at the next normal launch, including saved "
                                     "commands and session settings? The reviewed snapshot is copied now; "
                                     "edits to the original backup will not alter the queued snapshot.")) !=
            QMessageBox::Yes)
            return;
        QString error;
        if (!Stability::queueSettingsRestore(list->currentItem()->data(Qt::UserRole).toString(), error,
                                             list->currentItem()->data(Qt::UserRole + 1).toString()))
            problem(error);
        else
            status->setText(tr("Restore queued. Save your work and close MyEd when ready. Use Cancel Queued "
                               "Restore to undo this request."));
    });
    if (list->count())
        list->setCurrentRow(0);
    else
        status->setText(tr("No local backups yet. Use Backup Settings to create one."));
    dialog->show();
    list->setFocus();
}
void Window::indexCacheMaintenance() {
    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setObjectName("IndexCacheMaintenance");
    dialog->setWindowTitle(tr("Index Cache Maintenance"));
    dialog->resize(850, 550);
    auto *layout = new QVBoxLayout(dialog);
    auto *root = new QComboBox(dialog);
    QStringList roots = workspaceRoots;
    for (const auto &p : projects)
        roots.append(p.root);
    for (const auto &p : projects) roots.append(p.folders);
    if (!activeRoot.isEmpty())
        roots.prepend(activeRoot);
    roots.removeDuplicates();
    roots.removeAll(QString());
    root->addItems(roots);
    layout->addWidget(root);
    auto *note =
        new QLabel(tr("Inspection runs outside the editor. Clear removes only the selected root's hashed "
                      "cache file, never source files. Stop the current index worker before clearing."),
                   dialog);
    note->setWordWrap(true);
    layout->addWidget(note);
    auto *output = new QPlainTextEdit(dialog);
    output->setReadOnly(true);
    layout->addWidget(output);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    auto *inspect = buttons->addButton(tr("Inspect"), QDialogButtonBox::ActionRole);
    auto *clear = buttons->addButton(tr("Clear Selected Cache…"), QDialogButtonBox::ActionRole);
    auto *stop = buttons->addButton(tr("Stop Indexing"), QDialogButtonBox::ActionRole);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::close);
    const auto cache = [](const QString &r) {
        return QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/project-index/" +
               QString::fromLatin1(QCryptographicHash::hash(r.toUtf8(), QCryptographicHash::Sha256).toHex()) +
               ".json";
    };
    auto *worker = new QProcess(dialog);
    guardProcessTree(worker);
    auto temporary = std::make_shared<QTemporaryDir>();
    connect(stop, &QPushButton::clicked, dialog, [this] {
        cancelProjectIndex();
    });
    connect(inspect, &QPushButton::clicked, dialog, [root, cache, worker, temporary, output, inspect] {
        if (root->currentText().isEmpty() || !temporary->isValid() || worker->state() != QProcess::NotRunning)
            return;
        QFile::remove(temporary->filePath("cache.json"));
        inspect->setEnabled(false);
        output->setPlainText(QObject::tr("Inspecting cache in a separate process…"));
        worker->start(QCoreApplication::applicationFilePath(),
                      {"--inspect-index-cache", root->currentText(), cache(root->currentText()),
                       temporary->filePath("cache.json")});
    });
    connect(worker, &QProcess::finished, dialog, [worker, temporary, output, inspect](int code) {
        inspect->setEnabled(true);
        QFile f(temporary->filePath("cache.json"));
        output->setPlainText(
            f.open(QIODevice::ReadOnly)
                ? QString::fromUtf8(f.read(1024 * 1024))
                : QObject::tr("Cache inspection failed (%1): %2").arg(code).arg(worker->errorString()));
    });
    connect(worker, &QProcess::errorOccurred, dialog, [worker, output, inspect](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) {
            inspect->setEnabled(true);
            output->setPlainText(worker->errorString());
        }
    });
    connect(dialog, &QDialog::finished, worker, [worker] {
        killProcessTree(worker);
        worker->disconnect();
    });
    connect(clear, &QPushButton::clicked, dialog, [this, dialog, root, cache, output] {
        if (root->currentText().isEmpty())
            return;
        if (indexService && !indexService->finished) {
            problem(tr("Stop indexing, wait for it to stop, then clear the cache."));
            return;
        }
        const auto path = cache(root->currentText());
        if (QMessageBox::question(dialog, tr("Clear Selected Index Cache"),
                                  tr("Remove only this cache?\n%1\nSource files are preserved. The next "
                                     "indexing run rebuilds it.")
                                      .arg(path)) != QMessageBox::Yes)
            return;
        if (QFileInfo::exists(path) && !QFile::remove(path)) {
            problem(tr("Could not remove cache file."));
            return;
        }
        output->setPlainText(tr("Selected cache removed. Use Reindex when ready."));
        indexRoot.clear();
    });
    dialog->show();
    root->setFocus();
}
