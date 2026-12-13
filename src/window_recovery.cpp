#include "recovery_store.hpp"
#include "window.hpp"
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QInputDialog>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStatusBar>
#include <QStringConverter>
#include <QThreadPool>
#include <QVBoxLayout>

struct DiskWatchState {
    std::atomic_bool done{false};
    QHash<QString, QString> stamps;
    QHash<QString, QByteArray> fingerprints;
};
static QString decodedSnapshot(const QJsonObject &o, QString &error) {
    if (o.contains("text"))
        return o.value("text").toString();
    const auto bytes = QByteArray::fromBase64(o.value("bytes").toString().toLatin1());
    const auto encoding = QStringConverter::encodingForData(bytes).value_or(QStringConverter::Utf8);
    QStringDecoder decode(encoding);
    auto text = QString(decode(bytes));
    if (decode.hasError() || text.contains(QChar::Null)) {
        error = "Snapshot encoding is not supported by this preview.";
        return {};
    }
    text.replace("\r\n", "\n");
    text.replace('\r', '\n');
    return text;
}
void Window::addRecoveryTools(QMenu *file, QMenu *tools) {
    auto *menu = file->addMenu(tr("Recovery and Save History"));
    menu->addAction(tr("Recovery Center…"), this, [this] {
        recoveryCenter(false);
    });
    menu->addAction(tr("Local Save History…"), this, [this] {
        recoveryCenter(true);
    });
    menu->addAction(tr("Review External Change…"), this, [this] {
        if (current())
            reviewExternalChange(current());
    });
    menu->addAction(tr("Reopen Closed File…"), this, [this] {
        const auto paths = QSettings().value("recovery/recentlyClosed").toStringList();
        bool ok;
        const auto path =
            QInputDialog::getItem(this, tr("Recently Closed"), tr("File"), paths, 0, false, &ok);
        if (ok && !path.isEmpty())
            openFile(path);
    });
    menu->addAction(tr("Recovery / History Settings…"), this, [this] {
        configureRecovery();
    });
    tools->addAction(tr("Session Browser…"), this, [this] {
        sessionBrowser();
    });
    recoverySweep.setInterval(30000);
    connect(&recoverySweep, &QTimer::timeout, this, [this] {
        for (int i = 0; i < tabs.count(); ++i) {
            auto *doc = static_cast<Document *>(tabs.widget(i));
            if (doc->lastDirty || !doc->recoveryPath.isEmpty())
                checkpoint(doc);
        }
    });
    recoverySweep.start();
    diskWatchTimer.setInterval(1000);
    connect(&diskWatchTimer, &QTimer::timeout, this, [this] {
        if (!QSettings().value("recovery/watchExternal", true).toBool())
            return;
        if (diskWatch) {
            if (!diskWatch->done.load())
                return;
            diskStamps = diskWatch->stamps;
            for (auto i = diskWatch->fingerprints.cbegin(); i != diskWatch->fingerprints.cend(); ++i)
                for (int n = 0; n < tabs.count(); ++n) {
                    auto *doc = static_cast<Document *>(tabs.widget(n));
                    if (doc->path != i.key())
                        continue;
                    if (i.value() != doc->diskFingerprint && externalChanges.value(i.key()) != i.value()) {
                        externalChanges.insert(i.key(), i.value());
                        statusBar()->showMessage(tr("Changed outside MyEd: %1 — use Review External Change")
                                                     .arg(QFileInfo(i.key()).fileName()),
                                                 10000);
                    }
                }
            diskWatch.reset();
        }
        QStringList paths;
        for (int i = 0; i < tabs.count(); ++i) {
            auto *doc = static_cast<Document *>(tabs.widget(i));
            if (!doc->path.isEmpty())
                paths.append(doc->path);
        }
        auto state = std::make_shared<DiskWatchState>();
        diskWatch = state;
        const auto previous = diskStamps;
        QThreadPool::globalInstance()->start([paths, previous, state] {
            for (const auto &path : paths) {
                const QFileInfo info(path);
                const auto stamp = QString::number(info.size()) + ':' +
                                   QString::number(info.lastModified().toMSecsSinceEpoch());
                state->stamps.insert(path, stamp);
                if (previous.value(path) == stamp)
                    continue;
                QFile input(path);
                if (info.size() <= 8 * 1024 * 1024 && input.open(QIODevice::ReadOnly))
                    state->fingerprints.insert(
                        path, QCryptographicHash::hash(input.readAll(), QCryptographicHash::Sha256));
            }
            state->done.store(true);
        });
    });
    diskWatchTimer.start();
}
void Window::rememberEditorState(Document *doc) {
    if (!doc || doc->path.isEmpty())
        return;
    const auto cursor = doc->source->textCursor();
    QSettings().setValue("editor/views/" + QString::fromUtf8(doc->path.toUtf8().toHex()),
                         QVariantMap{{"position", cursor.position()},
                                     {"anchor", cursor.anchor()},
                                     {"vertical", doc->source->verticalScrollBar()->value()},
                                     {"horizontal", doc->source->horizontalScrollBar()->value()}});
    auto paths = QSettings().value("recovery/recentlyClosed").toStringList();
    paths.removeAll(doc->path);
    paths.prepend(doc->path);
    while (paths.size() > 100)
        paths.removeLast();
    QSettings().setValue("recovery/recentlyClosed", paths);
}
void Window::restoreEditorState(Document *doc) {
    if (!doc || doc->path.isEmpty() || !QSettings().value("recovery/restorePositions", true).toBool())
        return;
    const auto state =
        QSettings().value("editor/views/" + QString::fromUtf8(doc->path.toUtf8().toHex())).toMap();
    if (state.isEmpty())
        return;
    auto cursor = doc->source->textCursor();
    const int end = doc->source->document()->characterCount() - 1;
    cursor.setPosition(qBound(0, state.value("anchor").toInt(), end));
    cursor.setPosition(qBound(0, state.value("position").toInt(), end), QTextCursor::KeepAnchor);
    doc->source->setTextCursor(cursor);
    const QPointer<Document> guard(doc);
    QTimer::singleShot(0, doc, [guard, state] {
        if (!guard)
            return;
        guard->source->verticalScrollBar()->setValue(state.value("vertical").toInt());
        guard->source->horizontalScrollBar()->setValue(state.value("horizontal").toInt());
    });
}
void Window::configureRecovery() {
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Recovery Settings"));
    QFormLayout layout(&dialog);
    QMap<QString, QCheckBox *> checks;
    for (const auto &entry : QList<QPair<QString, QString>>{
             {"recovery/enabled", "Recovery snapshots"},
             {"recovery/historyEnabled", "Local save history"},
             {"recovery/watchExternal", "Watch external changes"},
             {"recovery/restorePositions", "Restore caret, selection and scroll"},
             {"recovery/warnOtherWindow", "Warn about files open in another window"}}) {
        auto *check = new QCheckBox(entry.second, &dialog);
        check->setChecked(QSettings().value(entry.first, true).toBool());
        checks.insert(entry.first, check);
        layout.addRow(check);
    }
    QSpinBox size, count, interval;
    size.setRange(8, 512);
    size.setValue(QSettings().value("recovery/historyMiB", 64).toInt());
    count.setRange(2, 100);
    count.setValue(QSettings().value("recovery/historyVersions", 20).toInt());
    interval.setRange(1, 60);
    interval.setValue(QSettings().value("recovery/debounceSeconds", 2).toInt());
    layout.addRow(tr("History MiB"), &size);
    layout.addRow(tr("Versions per file"), &count);
    layout.addRow(tr("Snapshot debounce seconds"), &interval);
    QDialogButtonBox buttons(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    layout.addRow(&buttons);
    connect(&buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() == QDialog::Accepted) {
        for (auto i = checks.cbegin(); i != checks.cend(); ++i)
            QSettings().setValue(i.key(), i.value()->isChecked());
        QSettings().setValue("recovery/historyMiB", size.value());
        QSettings().setValue("recovery/historyVersions", count.value());
        QSettings().setValue("recovery/debounceSeconds", interval.value());
        RecoveryStore::trim();
    }
}
void Window::recoveryCenter(bool history) {
    QDialog dialog(this);
    dialog.setWindowTitle(history ? tr("Local Save History") : tr("Recovery Center"));
    dialog.resize(1050, 650);
    QVBoxLayout layout(&dialog);
    QTreeWidget rows;
    rows.setHeaderLabels({tr("File"), tr("Created"), tr("KiB")});
    rows.setSortingEnabled(true);
    layout.addWidget(&rows);
    QPlainTextEdit preview;
    preview.setReadOnly(true);
    preview.setFont(codeFont());
    layout.addWidget(&preview);
    QLabel total;
    layout.addWidget(&total);
    QDialogButtonBox buttons(QDialogButtonBox::Close);
    auto *open = buttons.addButton(tr("Open Checked as Unsaved Copies"), QDialogButtonBox::ActionRole);
    auto *compare = buttons.addButton(tr("Compare with Current"), QDialogButtonBox::ActionRole);
    auto *restore = buttons.addButton(tr("Restore Selected Part to Current"), QDialogButtonBox::ActionRole);
    auto *remove = buttons.addButton(tr("Delete Checked Snapshots"), QDialogButtonBox::ActionRole);
    layout.addWidget(&buttons);
    connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    const auto folder = RecoveryStore::root(history ? "save-history" : "recovery");
    const auto reload = [&] {
        rows.clear();
        qint64 bytes = 0;
        for (const auto &info :
             folder.entryInfoList({"*.json"}, QDir::Files | QDir::NoSymLinks, QDir::Time)) {
            bytes += info.size();
            if (rows.topLevelItemCount() >= 1000)
                continue;
            const auto o = RecoveryStore::object(info.absoluteFilePath());
            auto *row = new QTreeWidgetItem(&rows, {o.value("path").toString(),
                                                    info.lastModified().toString(Qt::ISODate),
                                                    QString::number(info.size() / 1024.0, 'f', 1)});
            row->setData(0, Qt::UserRole, info.absoluteFilePath());
            row->setCheckState(0, Qt::Unchecked);
        }
        total.setText(tr("%1 snapshots shown · %2 MiB used")
                          .arg(rows.topLevelItemCount())
                          .arg(bytes / 1048576.0, 0, 'f', 1));
    };
    connect(&rows, &QTreeWidget::currentItemChanged, &dialog, [&](QTreeWidgetItem *row) {
        if (!row)
            return;
        QString error;
        preview.setPlainText(
            decodedSnapshot(RecoveryStore::object(row->data(0, Qt::UserRole).toString()), error));
        if (!error.isEmpty())
            preview.setPlainText(error);
    });
    connect(open, &QPushButton::clicked, &dialog, [&] {
        for (int i = 0; i < rows.topLevelItemCount(); ++i) {
            auto *row = rows.topLevelItem(i);
            if (row->checkState(0) != Qt::Checked)
                continue;
            QString error;
            const auto text =
                decodedSnapshot(RecoveryStore::object(row->data(0, Qt::UserRole).toString()), error);
            if (!error.isEmpty()) {
                total.setText(error);
                continue;
            }
            addDocument({}, text);
            current()->markRecovered();
            label(current());
        }
    });
    connect(compare, &QPushButton::clicked, &dialog, [&] {
        if (current() && rows.currentItem())
            showComparison(current(), preview.toPlainText(), tr("Saved Snapshot"), false);
    });
    connect(restore, &QPushButton::clicked, &dialog, [&] {
        if (!current() || !preview.textCursor().hasSelection())
            return;
        auto after = current()->source->toPlainText();
        auto selected = preview.textCursor().selectedText();
        selected.replace(QChar::ParagraphSeparator, '\n');
        const auto cursor = current()->source->textCursor();
        after.replace(cursor.selectionStart(), cursor.selectionEnd() - cursor.selectionStart(), selected);
        previewText(current(), current()->source->toPlainText(), after, tr("Restore Snapshot Selection"));
    });
    connect(remove, &QPushButton::clicked, &dialog, [&] {
        if (QMessageBox::question(&dialog, tr("Remove Snapshots"),
                                  tr("Delete only the checked recovery/history copies?")) != QMessageBox::Yes)
            return;
        for (int i = 0; i < rows.topLevelItemCount(); ++i)
            if (rows.topLevelItem(i)->checkState(0) == Qt::Checked)
                QFile::remove(rows.topLevelItem(i)->data(0, Qt::UserRole).toString());
        reload();
    });
    reload();
    dialog.exec();
}
void Window::reviewExternalChange(Document *doc) {
    if (!doc || doc->path.isEmpty())
        return;
    QFile f(doc->path);
    if (!f.open(QIODevice::ReadOnly) || f.size() > 8 * 1024 * 1024) {
        problem(tr("Cannot read changed file: %1").arg(f.errorString()));
        return;
    }
    const auto bytes = f.readAll();
    const auto codec = QStringConverter::encodingForData(bytes).value_or(
        QStringConverter::encodingForName(doc->encodingName.toUtf8()).value_or(QStringConverter::Utf8));
    QStringDecoder decode(codec);
    auto disk = QString(decode(bytes));
    if (decode.hasError() || disk.contains(QChar::Null)) {
        problem(tr("Cannot decode external version."));
        return;
    }
    const QByteArray diskEnding = disk.contains("\r\n") ? "\r\n" : disk.contains('\r') ? "\r" : "\n";
    disk.replace("\r\n", "\n");
    disk.replace('\r', '\n');
    const QPointer<Document> guard(doc);
    QMessageBox box(QMessageBox::Question, tr("External File Version"), doc->path, QMessageBox::NoButton,
                    this);
    auto *reload = box.addButton(tr("Reload"), QMessageBox::DestructiveRole);
    auto *compare = box.addButton(tr("Compare"), QMessageBox::ActionRole);
    auto *merge = box.addButton(tr("Merge with Current"), QMessageBox::ActionRole);
    box.addButton(tr("Keep Current"), QMessageBox::RejectRole);
    box.exec();
    if (!guard)
        return;
    if (box.clickedButton() == compare)
        showComparison(doc, disk, tr("External File"), false);
    else if (box.clickedButton() == merge)
        previewText(doc, doc->source->toPlainText(),
                    RecoveryStore::merge(doc->savedContent(), doc->source->toPlainText(), disk),
                    tr("Review Three-way Merge"));
    else if (box.clickedButton() == reload) {
        if (doc->isDirty() &&
            QMessageBox::question(this, tr("Reload"),
                                  tr("Discard unsaved edits and reload the external version?")) !=
                QMessageBox::Yes)
            return;
        doc->source->setPlainText(disk);
        doc->lineEnding = diskEnding;
        doc->utf8Bom = bytes.startsWith("\xef\xbb\xbf") || bytes.startsWith("\xff\xfe") ||
                       bytes.startsWith("\xfe\xff") || bytes.startsWith(QByteArray("\x00\x00\xfe\xff", 4));
        doc->encodingName = QString::fromLatin1(QStringConverter::nameForEncoding(codec));
        doc->diskFingerprint = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
        doc->markSaved();
        label(doc);
    }
    externalChanges.remove(doc->path);
}
void Window::sessionBrowser() {
    const auto sessions = QSettings().value("workspace/namedSessions").toMap();
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Session Browser"));
    dialog.resize(800, 550);
    QVBoxLayout layout(&dialog);
    QComboBox names;
    names.addItems(sessions.keys());
    layout.addWidget(&names);
    QTreeWidget files;
    files.setHeaderLabels({tr("Saved file"), tr("Exists")});
    layout.addWidget(&files);
    QCheckBox newWindow(tr("Open in a new window"));
    layout.addWidget(&newWindow);
    QDialogButtonBox buttons(QDialogButtonBox::Open | QDialogButtonBox::Cancel);
    layout.addWidget(&buttons);
    const auto refresh = [&] {
        files.clear();
        for (const auto &path : sessions.value(names.currentText()).toMap().value("files").toStringList()) {
            auto *row = new QTreeWidgetItem(&files, {path, QFileInfo::exists(path) ? tr("Yes") : tr("No")});
            row->setCheckState(0, QFileInfo::exists(path) ? Qt::Checked : Qt::Unchecked);
        }
    };
    connect(&names, &QComboBox::currentTextChanged, &dialog, refresh);
    connect(&buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    refresh();
    if (dialog.exec() != QDialog::Accepted)
        return;
    auto state = sessions.value(names.currentText()).toMap();
    QStringList selected;
    for (int i = 0; i < files.topLevelItemCount(); ++i)
        if (files.topLevelItem(i)->checkState(0) == Qt::Checked)
            selected.append(files.topLevelItem(i)->text(0));
    state.insert("files", selected);
    Window *target = this;
    if (newWindow.isChecked()) {
        target = new Window;
        target->setAttribute(Qt::WA_DeleteOnClose);
        target->standaloneFolder = state.value("folder").toString();
        const auto definition = state.value("workspace").toString();
        if (!definition.isEmpty())
            target->loadWorkspace(definition, false);
        else {
            QList<Project> restored;
            for (const auto &path : state.value("projects").toStringList()) {
                const auto p = readProject(path);
                if (!p.root.isEmpty())
                    restored.append(p);
            }
            if (!restored.isEmpty())
                target->setProjects(restored, 0);
        }
        target->updateContext();
        target->show();
    }
    target->restoreEditors(state);
}
