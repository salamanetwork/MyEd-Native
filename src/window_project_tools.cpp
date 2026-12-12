#include "window.hpp"
#include "project_operations.hpp"
#include <QMenu>
#include <QLineEdit>
#include <QInputDialog>
#include <QFileDialog>
#include <QDialogButtonBox>
#include <QVBoxLayout>
#include <QPushButton>
#include <QMessageBox>
#include <QStatusBar>
#include <QThreadPool>
#include <QTimer>
#include <QUuid>

void Window::projectReport(int kind) {
    if (kind == 0) {
        QDialog dialog(this); dialog.setWindowTitle(tr("Modified Buffers and Git Project Files")); dialog.resize(700, 400);
        QVBoxLayout layout(&dialog); QListWidget list(&dialog); layout.addWidget(&list);
        for (int i = 0; i < tabs.count(); ++i) {
            auto *doc = static_cast<Document *>(tabs.widget(i));
            if (doc->isDirty()) { auto *item = new QListWidgetItem(tabs.tabText(i) + " · " + doc->path, &list); item->setData(Qt::UserRole, i); }
        }
        connect(&list, &QListWidget::itemActivated, &dialog, [&](QListWidgetItem *item) { tabs.setCurrentIndex(item->data(Qt::UserRole).toInt()); dialog.accept(); });
        const QPointer<QDialog> owner(&dialog);
        const auto root = activeRoot;
        if (!root.isEmpty()) {
            QThreadPool::globalInstance()->start([=, this, listPtr = &list] {
                QProcess process; process.setWorkingDirectory(root);
                process.start("git", {"status", "--porcelain=v1", "-z", "--untracked-files=normal"});
                if (!process.waitForStarted(1000) || !process.waitForFinished(5000) || process.exitCode()) return;
                const auto output = process.readAllStandardOutput();
                if (output.size() > 2 * 1024 * 1024) return;
                const auto entries = output.split('\0');
                QStringList files;
                for (int i = 0; i < entries.size() && files.size() < 5000; ++i) {
                    const auto entry = entries.at(i); if (entry.size() < 4) continue;
                    files.append(QString::fromUtf8(entry));
                    if (entry.at(0) == 'R' || entry.at(0) == 'C' || entry.at(1) == 'R' || entry.at(1) == 'C') ++i;
                }
                QMetaObject::invokeMethod(qApp, [=, this] {
                    if (!owner) return;
                    for (const auto &file : files) {
                        auto *item = new QListWidgetItem("Git · " + file, listPtr);
                        item->setData(Qt::UserRole + 1, QDir(root).filePath(file.mid(3)));
                    }
                }, Qt::QueuedConnection);
            });
        }
        disconnect(&list, &QListWidget::itemActivated, &dialog, nullptr);
        connect(&list, &QListWidget::itemActivated, &dialog, [&](QListWidgetItem *item) {
            const auto path = item->data(Qt::UserRole + 1).toString();
            if (!path.isEmpty()) { if (QFileInfo(path).isFile()) openFile(path); }
            else tabs.setCurrentIndex(item->data(Qt::UserRole).toInt());
            dialog.accept();
        });
        dialog.exec(); return;
    }
    if (activeRoot.isEmpty()) { problem(tr("Open a project or folder first.")); return; }
    auto *dialog = new QDialog(this); dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(kind == 1 ? tr("Local Import Dependencies") : tr("Broken Markdown Links")); dialog->resize(850, 550);
    auto *layout = new QVBoxLayout(dialog); auto *tree = new QTreeWidget(dialog);
    tree->setHeaderLabels({tr("File"), tr("Dependency / Link"), tr("Status")}); layout->addWidget(tree); dialog->show();
    auto *progress = new QTreeWidgetItem(tree, {tr("Scanning in background…")});
    const auto root = activeRoot;
    const auto exclusions = sharedProjectExclusions();
    const bool honor = QSettings().value("project/respectGitignore", true).toBool(), reveal = QSettings().value("project/revealExcluded", false).toBool();
    const QPointer<QDialog> owner(dialog); const auto cancel = std::make_shared<std::atomic_bool>(false);
    connect(dialog, &QObject::destroyed, this, [cancel] { cancel->store(true); });
    QThreadPool::globalInstance()->start([=] {
        QList<QStringList> rows;
        const auto paths = collectProjectFiles(root, exclusions, honor, reveal, cancel);
        QSet<QString> available(paths.cbegin(), paths.cend());
        const QRegularExpression imports(R"dep((?:#\s*include\s*|\b(?:from|import|require|include|include_once|require_once)\s*\(?\s*)["']([^"'\n]+)["'])dep");
        for (const auto &path : paths) {
            if (cancel->load() || rows.size() >= 5000) break;
            if (kind == 2 && !QStringList{"md", "markdown", "mdown"}.contains(QFileInfo(path).suffix().toLower())) continue;
            QFile input(path); if (input.size() > 2 * 1024 * 1024 || !input.open(QIODevice::ReadOnly)) continue;
            QStringDecoder decoder(QStringDecoder::Utf8); const QString text = decoder(input.readAll());
            if (decoder.hasError() || text.contains(QChar::Null)) continue;
            auto matches = (kind == 2 ? ProjectOperations::markdownLinks() : imports).globalMatch(text);
            while (matches.hasNext() && rows.size() < 5000) {
                const auto match = matches.next(); const auto reference = match.captured(1);
                auto target = ProjectOperations::localLink(path, reference);
                if (target.isEmpty()) continue;
                if (kind == 1 && !QFileInfo::exists(target)) {
                    for (const auto &suffix : {".js", ".ts", ".py", ".rb", ".h", ".hpp", "/index.js", "/index.ts"})
                        if (QFileInfo::exists(target + suffix)) { target += suffix; break; }
                }
                const bool exists = QFileInfo::exists(target);
                if (kind == 2 && exists) continue;
                rows.append({QDir(root).relativeFilePath(path), reference, exists ? "Resolved local file" : "Missing or external module", path, target});
            }
            if (kind == 1) {
                auto modules = QRegularExpression(R"(\b(?:from|import|mod|use)\s+([A-Za-z_][\w.:]*))").globalMatch(text);
                while (modules.hasNext() && rows.size() < 5000) {
                    const auto reference = modules.next().captured(1);
                    auto relative = reference; relative.replace("::", "/"); relative.replace('.', '/');
                    if (relative.startsWith("crate/")) relative.remove(0, 6);
                    QString target;
                    for (const auto &prefix : QStringList{QFileInfo(path).absolutePath(), root, root + "/src", root + "/lib", root + "/src/main/java"}) {
                        for (const auto &suffix : {".py", ".java", ".rs", ".pm", ".rb", "/__init__.py", "/mod.rs"}) {
                            const auto candidate = QDir::cleanPath(QDir(prefix).filePath(relative + suffix));
                            if (available.contains(candidate)) { target = candidate; break; }
                        }
                        if (!target.isEmpty()) break;
                    }
                    rows.append({QDir(root).relativeFilePath(path), reference, target.isEmpty() ? "Unresolved / external module" : "Resolved local file", path, target});
                }
            }
        }
        QMetaObject::invokeMethod(qApp, [=] {
            if (!owner) return;
            delete progress;
            QHash<QString, QTreeWidgetItem *> parents;
            for (const auto &row : rows) {
                if (!parents.contains(row.at(0))) parents.insert(row.at(0), new QTreeWidgetItem(tree, {row.at(0)}));
                auto *item = new QTreeWidgetItem(parents.value(row.at(0)), {QString(), row.at(1), row.at(2)});
                item->setData(0, Qt::UserRole, row.at(3)); item->setData(1, Qt::UserRole, row.at(4));
            }
            tree->expandToDepth(0);
            if (rows.isEmpty()) new QTreeWidgetItem(tree, {"No matching links/imports found."});
            if (rows.size() >= 5000) new QTreeWidgetItem(tree, {"Report limited to 5,000 edges."});
        }, Qt::QueuedConnection);
    });
    connect(tree, &QTreeWidget::itemActivated, dialog, [this](QTreeWidgetItem *item, int column) {
        const auto path = item->data(column == 1 ? 1 : 0, Qt::UserRole).toString();
        if (QFileInfo(path).isFile()) openFile(path);
    });
}

void Window::addProjectTools(QMenu *file, QMenu *tools) {
    auto *project = tools->addMenu(tr("Project Files"));
    project->addAction(tr("Modified Project Files…"), this, [this] { projectReport(0); });
    project->addAction(tr("Local Import Dependency Tree…"), this, [this] { projectReport(1); });
    project->addAction(tr("Find Broken Markdown Links…"), this, [this] { projectReport(2); });
    project->addAction(tr("Move File and Update Markdown Links…"), this, [this] { moveLinkedFile(); });
    project->addAction(tr("Create Nested File or Folder…"), this, [this] {
        if (activeRoot.isEmpty()) { problem(tr("Open a project first.")); return; }
        bool ok = false;
        const auto relative = QInputDialog::getText(this, tr("Create Nested Path"), tr("Relative path. End with / for a folder."), QLineEdit::Normal, {}, &ok).trimmed();
        if (!ok || relative.isEmpty() || QDir::isAbsolutePath(relative)) return;
        const auto path = QDir(activeRoot).absoluteFilePath(relative);
        if (!ProjectOperations::inside(activeRoot, path) || QFileInfo::exists(path)) { problem(tr("Choose a new path inside the project without symbolic links.")); return; }
        if (relative.endsWith('/') || relative.endsWith('\\')) {
            if (!QDir().mkpath(path)) problem(tr("Could not create folder."));
        } else {
            if (!QDir().mkpath(QFileInfo(path).absolutePath())) { problem(tr("Could not create parent folders.")); return; }
            QFile output(path); if (!output.open(QIODevice::WriteOnly | QIODevice::NewOnly)) { problem(output.errorString()); return; }
            output.close(); openFile(path);
        }
    });
    project->addAction(tr("Batch Rename Selected Files…"), this, [this] { batchRenameFiles(); });
    project->addAction(tr("Compare / Synchronize Folders…"), this, [this] { compareFolders(); });
    project->addAction(tr("Shared Search / Index Exclusions…"), this, [this] {
        bool ok = false;
        const auto patterns = QInputDialog::getText(this, tr("Project Exclusions"), tr("Semicolon-separated folder names or wildcard paths"), QLineEdit::Normal,
            sharedProjectExclusions().join(';'), &ok);
        if (ok) { QSettings().setValue("project/exclusions", patterns.split(';', Qt::SkipEmptyParts)); indexWorkspace(); }
    });
    for (const auto &entry : QList<QPair<QString, QString>>{{tr("Respect .gitignore (Git required)"), "project/respectGitignore"}, {tr("Reveal Excluded Files in Search and Index"), "project/revealExcluded"}}) {
        auto *action = project->addAction(entry.first); action->setCheckable(true);
        action->setChecked(QSettings().value(entry.second, entry.second.endsWith("respectGitignore")).toBool());
        connect(action, &QAction::toggled, this, [this, entry](bool enabled) { QSettings().setValue(entry.second, enabled); indexWorkspace(); });
    }
    file->addAction(tr("New Scratch Buffer"), this, [this] { addDocument({}, {}); current()->setProperty("scratch", true); label(current()); });
}
