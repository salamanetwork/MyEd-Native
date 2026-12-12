#include "window.hpp"
#include "project_operations.hpp"
#include <QDialog>
#include <QDialogButtonBox>
#include <QVBoxLayout>
#include <QFileDialog>
#include <QInputDialog>
#include <QLineEdit>
#include <QPushButton>
#include <QMessageBox>
#include <QThreadPool>
#include <QUuid>

void Window::moveLinkedFile() {
    const QPointer<Document> document = current();
    if (!document || document->path.isEmpty() || activeRoot.isEmpty()) { problem(tr("Open a saved project file first.")); return; }
    if (document->isDirty()) { problem(tr("Save the file before moving it.")); return; }
    const auto oldPath = document->path;
    const auto destination = QFileDialog::getSaveFileName(this, tr("Move File"), oldPath);
    if (destination.isEmpty() || destination == oldPath) return;
    const auto newPath = QDir::cleanPath(QFileInfo(destination).absoluteFilePath());
    if (!ProjectOperations::inside(activeRoot, oldPath) || !ProjectOperations::inside(activeRoot, newPath) || QFileInfo::exists(newPath)) {
        problem(tr("Choose a new destination inside the project, without symbolic links.")); return;
    }
    const auto root = activeRoot;
    const auto excluded = sharedProjectExclusions();
    auto *dialog = new QDialog(this); dialog->setAttribute(Qt::WA_DeleteOnClose); dialog->setWindowTitle(tr("Move and Update Markdown Links")); dialog->resize(800, 500);
    auto *layout = new QVBoxLayout(dialog); auto *preview = new QPlainTextEdit(dialog); preview->setReadOnly(true); preview->setPlainText(tr("Preparing preview in background…")); layout->addWidget(preview);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Apply | QDialogButtonBox::Cancel, dialog); layout->addWidget(buttons);
    buttons->button(QDialogButtonBox::Apply)->setEnabled(false);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    const QPointer<QDialog> owner(dialog);
    const auto cancel = std::make_shared<std::atomic_bool>(false);
    connect(dialog, &QObject::destroyed, this, [cancel] { cancel->store(true); });
    const bool honor = QSettings().value("project/respectGitignore", true).toBool();
    QThreadPool::globalInstance()->start([=, this] {
        auto plan = std::make_shared<QList<ProjectOperations::Write>>();
        QString error; qint64 total = 0;
        const auto fingerprint = ProjectOperations::digest(oldPath);
        auto files = collectProjectFiles(root, excluded, honor, false, cancel);
        if (!files.contains(oldPath)) files.append(oldPath);
        for (const auto &path : files) {
            if (cancel->load()) return;
            if (!QStringList{"md", "markdown", "mdown"}.contains(QFileInfo(path).suffix().toLower())) continue;
            QFile file(path); if (file.size() > 2 * 1024 * 1024 || !file.open(QIODevice::ReadOnly)) continue;
            const auto original = file.readAll();
            QStringDecoder decode(QStringDecoder::Utf8); const QString text = decode(original);
            if (decode.hasError()) continue;
            const auto changed = ProjectOperations::relocateMarkdown(text, path, oldPath, newPath);
            if (changed != text) {
                auto bytes = changed.toUtf8(); if (original.startsWith("\xef\xbb\xbf")) bytes.prepend("\xef\xbb\xbf");
                total += original.size() + bytes.size();
                if (total > 32 * 1024 * 1024) { error = "Link update plan exceeds 32 MiB."; break; }
                plan->append({path, original, bytes, true});
            }
        }
        QMetaObject::invokeMethod(qApp, [=, this] {
            if (!owner) return;
            if (!error.isEmpty() || fingerprint.isEmpty()) { preview->setPlainText(error.isEmpty() ? tr("Could not read the source file.") : error); return; }
            QString summary = oldPath + "\n→ " + newPath + "\n\n" + tr("Markdown files to update: %1").arg(plan->size()) + "\n";
            for (const auto &entry : *plan) summary += "\n" + QDir(root).relativeFilePath(entry.path) + "\n" + QString::fromUtf8(entry.after).left(1000) + "\n";
            preview->setPlainText(summary);
            buttons->button(QDialogButtonBox::Apply)->setEnabled(true);
            connect(buttons->button(QDialogButtonBox::Apply), &QPushButton::clicked, dialog, [=, this] {
                if (!document || document->path != oldPath || document->isDirty() || ProjectOperations::digest(oldPath) != fingerprint || QFileInfo::exists(newPath)) {
                    problem(tr("The file changed since preview. Prepare a new preview.")); return;
                }
                for (const auto &entry : *plan) if (!ProjectOperations::inside(root, entry.path)) { problem(tr("An affected path is no longer inside the project.")); return; }
                for (int i = 0; i < tabs.count(); ++i) {
                    const auto *doc = static_cast<Document *>(tabs.widget(i));
                    for (const auto &entry : *plan) if (doc->path == entry.path && doc->isDirty()) { problem(tr("Save affected open Markdown files before applying.")); return; }
                }
                if (!QDir().mkpath(QFileInfo(newPath).absolutePath()) || !QFile::rename(oldPath, newPath)) { problem(tr("Could not move the file.")); return; }
                auto writes = *plan;
                for (auto &entry : writes) if (entry.path == oldPath) entry.path = newPath;
                QString failure;
                if (!ProjectOperations::applyWrites(writes, failure)) {
                    if (!QFile::rename(newPath, oldPath)) failure += "\nCould not restore original file location: " + newPath;
                    problem(failure); return;
                }
                for (int i = 0; i < tabs.count(); ++i) {
                    auto *doc = static_cast<Document *>(tabs.widget(i));
                    if (doc->path == oldPath) {
                        doc->path = newPath; doc->setLanguage(Document::detect(newPath));
                        doc->preview->document()->setBaseUrl(QUrl::fromLocalFile(QFileInfo(newPath).absolutePath() + '/'));
                    }
                    for (const auto &entry : writes) if (doc->path == entry.path) doc->source->setPlainText(QString::fromUtf8(entry.after));
                    if (doc == document || std::any_of(writes.cbegin(), writes.cend(), [doc](const auto &entry) { return doc->path == entry.path; })) {
                        doc->diskFingerprint = ProjectOperations::digest(doc->path); doc->markSaved(); label(doc);
                    }
                }
                indexWorkspace(); dialog->accept();
            });
        }, Qt::QueuedConnection);
    });
    dialog->show();
}

void Window::batchRenameFiles() {
    const auto files = QFileDialog::getOpenFileNames(this, tr("Select Files to Rename"), activeRoot);
    if (files.isEmpty()) return;
    if (files.size() > 100) { problem(tr("Select at most 100 files per rename.")); return; }
    bool ok = false;
    const auto find = QInputDialog::getText(this, tr("Batch Rename"), tr("Literal text in filenames to replace"), QLineEdit::Normal, {}, &ok);
    if (!ok || find.isEmpty()) return;
    const auto replacement = QInputDialog::getText(this, tr("Batch Rename"), tr("Replacement"), QLineEdit::Normal, {}, &ok);
    if (!ok || replacement.contains('/') || replacement.contains('\\')) return;
    QList<QPair<QString, QString>> plan;
    QSet<QString> destinations;
    QString summary;
    for (const auto &source : files) {
        const QFileInfo info(source);
        auto name = info.fileName(); name.replace(find, replacement);
        const auto destination = info.dir().filePath(name);
        if (destination == source) continue;
        if (name.isEmpty() || name == "." || name == ".." || name.contains('/') || name.contains('\\') || info.isSymLink() ||
            destinations.contains(destination.toCaseFolded()) || QFileInfo::exists(destination)) { problem(tr("Rename has a collision or invalid filename: %1").arg(destination)); return; }
        destinations.insert(destination.toCaseFolded()); plan.append({source, destination}); summary += source + "\n→ " + destination + "\n\n";
    }
    if (plan.isEmpty()) return;
    if (QMessageBox::question(this, tr("Review Batch Rename"), summary + tr("Rename these files?"), QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes) return;
    QList<QPair<QString, QString>> applied;
    for (const auto &entry : plan) {
        if (!QFile::rename(entry.first, entry.second)) {
            QString error = tr("Rename failed: %1").arg(entry.first);
            for (auto i = applied.crbegin(); i != applied.crend(); ++i) if (!QFile::rename(i->second, i->first)) error += "\nRollback failed: " + i->second;
            problem(error); return;
        }
        applied.append(entry);
    }
    for (int i = 0; i < tabs.count(); ++i) {
        auto *doc = static_cast<Document *>(tabs.widget(i));
        for (const auto &entry : applied) if (doc->path == entry.first) {
                doc->path = entry.second; doc->setLanguage(Document::detect(entry.second));
                doc->preview->document()->setBaseUrl(QUrl::fromLocalFile(QFileInfo(entry.second).absolutePath() + '/'));
                label(doc);
            }
    }
    indexWorkspace();
}

void Window::compareFolders() {
    const auto left = QFileDialog::getExistingDirectory(this, tr("Left / Source Folder"), activeRoot);
    if (left.isEmpty()) return;
    const auto right = QFileDialog::getExistingDirectory(this, tr("Right / Destination Folder"), left);
    if (right.isEmpty() || right == left) return;
    auto *dialog = new QDialog(this); dialog->setAttribute(Qt::WA_DeleteOnClose); dialog->setWindowTitle(tr("Folder Comparison — Selected Copies Go Left → Right")); dialog->resize(850, 550);
    auto *layout = new QVBoxLayout(dialog); auto *rows = new QTreeWidget(dialog); rows->setHeaderLabels({tr("Relative Path"), tr("Comparison")}); layout->addWidget(rows);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Apply | QDialogButtonBox::Close, dialog); layout->addWidget(buttons); buttons->button(QDialogButtonBox::Apply)->setEnabled(false);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    const auto cancel = std::make_shared<std::atomic_bool>(false); const QPointer<QDialog> owner(dialog);
    connect(dialog, &QObject::destroyed, this, [cancel] { cancel->store(true); });
    const auto excluded = sharedProjectExclusions();
    const bool honor = QSettings().value("project/respectGitignore", true).toBool();
    QThreadPool::globalInstance()->start([=, this] {
        QMap<QString, QPair<QByteArray, QByteArray>> hashes;
        for (const auto &path : collectProjectFiles(left, excluded, honor, false, cancel)) {
            if (cancel->load()) return; hashes[QDir(left).relativeFilePath(path)].first = ProjectOperations::digest(path);
        }
        for (const auto &path : collectProjectFiles(right, excluded, honor, false, cancel)) {
            if (cancel->load()) return; hashes[QDir(right).relativeFilePath(path)].second = ProjectOperations::digest(path);
        }
        QMetaObject::invokeMethod(qApp, [=, this] {
            if (!owner) return;
            int count = 0;
            for (auto i = hashes.cbegin(); i != hashes.cend() && count < 5000; ++i, ++count) {
                const auto &a = i.value().first, &b = i.value().second;
                auto *item = new QTreeWidgetItem(rows, {i.key(), a.isEmpty() ? "Right only / source unreadable" : b.isEmpty() ? "Left only / destination unreadable" : a == b ? "Same" : "Different"});
                item->setData(0, Qt::UserRole, a); item->setData(1, Qt::UserRole, b);
                if (!a.isEmpty() && a != b) item->setCheckState(0, Qt::Unchecked);
            }
            buttons->button(QDialogButtonBox::Apply)->setEnabled(true);
        }, Qt::QueuedConnection);
    });
    connect(buttons->button(QDialogButtonBox::Apply), &QPushButton::clicked, dialog, [=, this] {
        QList<ProjectOperations::Write> plan; qint64 total = 0;
        for (int row = 0; row < rows->topLevelItemCount(); ++row) {
            const auto *item = rows->topLevelItem(row); if (item->checkState(0) != Qt::Checked) continue;
            const auto from = QDir(left).filePath(item->text(0)), to = QDir(right).filePath(item->text(0));
            if (!ProjectOperations::inside(left, from) || !ProjectOperations::inside(right, to)) { problem(tr("Unsafe path or symbolic link.")); return; }
            for (int i = 0; i < tabs.count(); ++i) if (static_cast<Document *>(tabs.widget(i))->path == to) { problem(tr("Close destination files in MyEd before synchronizing.")); return; }
            if (ProjectOperations::digest(from) != item->data(0, Qt::UserRole).toByteArray() ||
                ProjectOperations::digest(to) != item->data(1, Qt::UserRole).toByteArray()) { problem(tr("A file changed since comparison. Compare again.")); return; }
            QFile source(from), destination(to);
            if (source.size() > 8 * 1024 * 1024 || !source.open(QIODevice::ReadOnly)) { problem(tr("Selected source is unreadable or exceeds 8 MiB.")); return; }
            ProjectOperations::Write entry; entry.path = to; entry.after = source.readAll(); entry.existed = destination.exists();
            if (entry.existed) {
                if (destination.size() > 8 * 1024 * 1024 || !destination.open(QIODevice::ReadOnly)) { problem(tr("Destination is unreadable or exceeds 8 MiB.")); return; }
                entry.before = destination.readAll();
            }
            total += entry.before.size() + entry.after.size();
            if (total > 32 * 1024 * 1024) { problem(tr("Selected copy plan exceeds 32 MiB.")); return; }
            plan.append(entry);
        }
        if (plan.isEmpty()) return;
        if (QMessageBox::question(dialog, tr("Review Selected Copies"), tr("Copy %1 selected files from left to right? Existing destination files will be replaced. No files will be deleted.").arg(plan.size()),
            QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes) return;
        QString error; if (!ProjectOperations::applyWrites(plan, error)) { problem(error); return; }
        dialog->accept(); indexWorkspace();
    });
    dialog->show();
}
