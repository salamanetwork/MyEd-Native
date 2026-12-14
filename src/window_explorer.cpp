#include "window.hpp"
#include <QApplication>
#include <QClipboard>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QHeaderView>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonObject>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QSettings>
#include <QUrl>
#include <QVBoxLayout>

void Window::addFolderToProject(const QString &path) {
    const int row = projectsView.currentRow();
    if (row < 0 || row >= projects.size()) {
        problem(tr("Select a project first."));
        return;
    }
    const auto folder = QFileInfo(path).canonicalFilePath();
    if (!QFileInfo(folder).isDir())
        return;
    auto project = projects[row];
    if (folder == project.root || project.folders.contains(folder))
        return;
    auto data = loadObject(project.file);
    if (data.isEmpty()) {
        problem(tr("Invalid project definition."));
        return;
    }
    auto entries = data.value("folders").toArray();
    entries.append(QFileInfo(project.file).dir().relativeFilePath(folder));
    data.insert("folders", entries);
    if (!writeDefinition(project.file, data))
        return;
    project.folders.append(folder);
    projects[row] = project;
    standaloneFolder = folder;
    updateContext();
}

void Window::setupExplorerActions() {
    tree.header()->setStretchLastSection(false);
    tree.header()->setSectionResizeMode(QHeaderView::Interactive);
    const auto saved = QSettings().value("explorer/header").toByteArray();
    if (!saved.isEmpty())
        tree.header()->restoreState(saved);
    else {
        tree.setColumnWidth(0, 360);
        tree.setColumnWidth(1, 85);
    }
    connect(tree.header(), &QHeaderView::sectionResized, this, [this] {
        QSettings().setValue("explorer/header", tree.header()->saveState());
    });
    tree.setContextMenuPolicy(Qt::CustomContextMenu);
    connect(&tree, &QWidget::customContextMenuRequested, this, [this](const QPoint &point) {
        const auto index = tree.indexAt(point);
        if (index.isValid())
            tree.setCurrentIndex(index);
        const auto path = index.isValid() ? model.filePath(index) : activeRoot;
        const QFileInfo info(path);
        const auto folder = info.isDir() ? path : info.absolutePath();
        if (!QFileInfo(folder).isDir())
            return;
        QMenu menu(&tree);
        if (info.isFile())
            menu.addAction(tr("Open"), this, [this, path] {
                openFile(path);
            });
        menu.addAction(tr("New File…"), this, [this, folder] {
            bool ok = false;
            const auto name =
                QInputDialog::getText(this, tr("New File"), tr("File name"), QLineEdit::Normal, {}, &ok);
            if (!ok || name.isEmpty() || QFileInfo(name).fileName() != name || name == "." || name == "..")
                return;
            const auto output = QDir(folder).filePath(name);
            QFile file(output);
            if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
                problem(tr("Cannot create file; it may already exist."));
                return;
            }
            file.close();
            openFile(output);
        });
        menu.addAction(tr("New Folder…"), this, [this, folder] {
            bool ok = false;
            const auto name =
                QInputDialog::getText(this, tr("New Folder"), tr("Folder name"), QLineEdit::Normal, {}, &ok);
            if (!ok || name.isEmpty() || QFileInfo(name).fileName() != name || name == "." || name == "..")
                return;
            if (QFileInfo::exists(QDir(folder).filePath(name)) || !QDir(folder).mkdir(name))
                problem(tr("Cannot create folder."));
        });
        menu.addSeparator();
        menu.addAction(tr("Copy Path"), this, [path] {
            QApplication::clipboard()->setText(QDir::toNativeSeparators(path));
        });
        if (info.isFile())
            menu.addAction(tr("Copy File"), this, [path] {
                auto *mime = new QMimeData;
                mime->setUrls({QUrl::fromLocalFile(path)});
                QApplication::clipboard()->setMimeData(mime);
            });
        auto *paste = menu.addAction(tr("Paste Files"), this, [this, folder] {
            for (const auto &url : QApplication::clipboard()->mimeData()->urls()) {
                if (!url.isLocalFile() || !QFileInfo(url.toLocalFile()).isFile())
                    continue;
                const auto source = url.toLocalFile();
                if (!QFile::copy(source, QDir(folder).filePath(QFileInfo(source).fileName()))) {
                    problem(tr("Could not copy %1. Existing files are preserved.").arg(source));
                    return;
                }
            }
        });
        paste->setEnabled(QApplication::clipboard()->mimeData()->hasUrls());
        if (info.isDir())
            menu.addAction(tr("Add Folder to Selected Project"), this, [this, path] {
                addFolderToProject(path);
            });
        if (info.isDir())
            menu.addAction(tr("Create Project from This Folder…"), this, [this, path] {
                const auto output = QFileDialog::getSaveFileName(this, tr("Create Project"),
                                                                 QDir(path).filePath("project.edx"),
                                                                 tr("MyEd Project (*.edx)"));
                if (output.isEmpty())
                    return;
                if (!writeDefinition(output, {{"schemaVersion", 1},
                                              {"name", QFileInfo(path).fileName()},
                                              {"root", QFileInfo(output).dir().relativeFilePath(path)}}))
                    return;
                auto next = projects;
                next.append(readProject(output));
                setProjects(next, next.size() - 1);
            });
        if (index.isValid()) {
            const auto canChange = [this, path] {
                for (int i = 0; i < tabs.count(); ++i) {
                    const auto *doc = static_cast<Document *>(tabs.widget(i));
                    const auto relative = QDir(path).relativeFilePath(doc->path);
                    if (doc->path == path || (QFileInfo(path).isDir() && !relative.startsWith("../") &&
                                              !QDir::isAbsolutePath(relative))) {
                        problem(tr("Close files in this location before renaming or moving it."));
                        return false;
                    }
                }
                return true;
            };
            menu.addAction(tr("Rename…"), this, [this, path, canChange] {
                if (!canChange())
                    return;
                bool ok = false;
                const auto name = QInputDialog::getText(this, tr("Rename"), tr("New name"), QLineEdit::Normal,
                                                        QFileInfo(path).fileName(), &ok);
                if (!ok || name.isEmpty() || name == "." || name == ".." ||
                    QFileInfo(name).fileName() != name)
                    return;
                const auto target = QFileInfo(path).dir().filePath(name);
                if (QFileInfo::exists(target) || !QDir().rename(path, target))
                    problem(tr("Cannot rename this entry."));
            });
            menu.addAction(tr("Move to Trash…"), this, [this, path, canChange] {
                if (!canChange())
                    return;
                if (QMessageBox::question(this, tr("Move to Trash"),
                                          tr("Move %1 to the system trash?").arg(path)) != QMessageBox::Yes)
                    return;
                if (!QFile::moveToTrash(path))
                    problem(tr("Could not move to trash. No permanent deletion was attempted."));
            });
        }
        menu.addAction(tr("Properties"), this, [this, path] {
            const QFileInfo file(path);
            auto *dialog = new QDialog(this);
            dialog->setAttribute(Qt::WA_DeleteOnClose);
            dialog->setWindowTitle(tr("Properties"));
            dialog->resize(620, 300);
            auto *layout = new QVBoxLayout(dialog);
            auto *text = new QPlainTextEdit(dialog);
            text->setReadOnly(true);
            text->setPlainText(tr("Name: %1\nPath: %2\nType: %3\nSize: %4 bytes\nReadable: %5\nWritable: %6")
                                   .arg(file.fileName(), file.absoluteFilePath(),
                                        file.isDir() ? tr("Folder") : file.suffix())
                                   .arg(file.size())
                                   .arg(file.isReadable())
                                   .arg(file.isWritable()));
            layout->addWidget(text);
            auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
            layout->addWidget(buttons);
            connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::close);
            dialog->show();
        });
        menu.exec(tree.viewport()->mapToGlobal(point));
    });
    projectsView.setContextMenuPolicy(Qt::CustomContextMenu);
    connect(&projectsView, &QWidget::customContextMenuRequested, this, [this](const QPoint &point) {
        if (auto *item = projectsView.itemAt(point))
            projectsView.setCurrentItem(item);
        QMenu menu(&projectsView);
        menu.addAction(tr("Add Folder to Project…"), this, [this] {
            const auto path = QFileDialog::getExistingDirectory(this, tr("Add Folder to Project"));
            if (!path.isEmpty())
                addFolderToProject(path);
        });
        menu.addAction(tr("New Virtual Folder…"), this, [this] {
            const int row = projectsView.currentRow();
            if (row < 0 || row >= projects.size())
                return;
            bool ok = false;
            const auto name = QInputDialog::getText(this, tr("Virtual Folder"),
                                                    tr("Group name (no disk folder is created)"),
                                                    QLineEdit::Normal, {}, &ok)
                                  .trimmed();
            if (!ok || name.isEmpty())
                return;
            auto data = loadObject(projects[row].file);
            auto groups = data.value("virtualFolders").toObject();
            if (groups.contains(name)) {
                problem(tr("A virtual folder with this name exists."));
                return;
            }
            groups.insert(name, QJsonArray{});
            data.insert("virtualFolders", groups);
            if (writeDefinition(projects[row].file, data))
                updateContext();
        });
        menu.addAction(tr("Edit Project Definition"), this, [this] {
            const int row = projectsView.currentRow();
            if (row >= 0 && row < projects.size())
                openFile(projects[row].file);
        });
        menu.exec(projectsView.viewport()->mapToGlobal(point));
    });
    workspaceView.setContextMenuPolicy(Qt::CustomContextMenu);
    connect(&workspaceView, &QWidget::customContextMenuRequested, this, [this](const QPoint &point) {
        auto *item = workspaceView.itemAt(point);
        if (item)
            workspaceView.setCurrentItem(item);
        QMenu menu(&workspaceView);
        menu.addAction(tr("Add Project to Workspace…"), this, [this] {
            const auto path =
                QFileDialog::getOpenFileName(this, tr("Add Project"), activeRoot, tr("MyEd Project (*.edx)"));
            if (path.isEmpty())
                return;
            const auto project = readProject(path);
            if (project.root.isEmpty()) {
                problem(tr("Invalid project."));
                return;
            }
            for (int i = 0; i < projects.size(); ++i)
                if (projects[i].file == project.file) {
                    projectsView.setCurrentRow(i);
                    return;
                }
            auto next = projects;
            next.append(project);
            setProjects(next, next.size() - 1);
            if (!workspace.isEmpty())
                saveWorkspace();
        });
        menu.addAction(tr("Add Folder to Workspace…"), this, [this] {
            const auto path = QFileDialog::getExistingDirectory(this, tr("Add Folder"));
            if (path.isEmpty())
                return;
            if (!workspaceRoots.contains(path))
                workspaceRoots.append(path);
            standaloneFolder = path;
            updateContext();
            if (!workspace.isEmpty())
                saveWorkspace();
        });
        if (item) {
            const auto group = item->data(Qt::UserRole + 3).toString();
            const int project = item->data(Qt::UserRole + 4).toInt();
            if (!group.isEmpty() && project >= 0 && project < projects.size()) {
                menu.addAction(tr("Add Files to Virtual Folder…"), this, [this, group, project] {
                    const auto paths = QFileDialog::getOpenFileNames(this, tr("Add File References"),
                                                                     projects[project].root);
                    if (paths.isEmpty())
                        return;
                    auto data = loadObject(projects[project].file);
                    auto groups = data.value("virtualFolders").toObject();
                    auto entries = groups.value(group).toArray();
                    for (const auto &path : paths) {
                        const auto relative = QFileInfo(projects[project].file).dir().relativeFilePath(path);
                        if (!entries.contains(relative))
                            entries.append(relative);
                    }
                    groups.insert(group, entries);
                    data.insert("virtualFolders", groups);
                    if (writeDefinition(projects[project].file, data))
                        updateContext();
                });
            }
            const auto root = item->data(Qt::UserRole + 2).toString();
            const int owner =
                item->data(Qt::UserRole + 4).isValid() ? item->data(Qt::UserRole + 4).toInt() : -1;
            if (!root.isEmpty())
                menu.addAction(tr("Remove Folder Reference"), this, [this, root, owner] {
                    if (owner < 0)
                        workspaceRoots.removeAll(root);
                    for (int i = 0; i < projects.size(); ++i) {
                        auto &project = projects[i];
                        if (i == owner && project.folders.contains(root)) {
                            auto data = loadObject(project.file);
                            QJsonArray entries;
                            for (const auto &entry : project.folders)
                                if (entry != root)
                                    entries.append(QFileInfo(project.file).dir().relativeFilePath(entry));
                            data.insert("folders", entries);
                            if (!writeDefinition(project.file, data))
                                return;
                            project.folders.removeAll(root);
                        }
                    }
                    if (standaloneFolder == root)
                        standaloneFolder.clear();
                    updateContext();
                    if (!workspace.isEmpty())
                        saveWorkspace();
                });
        }
        menu.exec(workspaceView.viewport()->mapToGlobal(point));
    });
    taskView.setContextMenuPolicy(Qt::CustomContextMenu);
    connect(&taskView, &QWidget::customContextMenuRequested, this, [this](const QPoint &point) {
        auto *item = taskView.itemAt(point);
        if (item)
            taskView.setCurrentItem(item);
        QMenu menu(&taskView);
        if (item) {
            const auto snapshot = std::make_shared<QListWidgetItem>(*item);
            menu.addAction(tr("Run Task"), this, [this, snapshot] {
                runNamedTask(snapshot.get());
            });
            menu.addAction(tr("Copy Task Name"), this, [snapshot] {
                QApplication::clipboard()->setText(snapshot->text());
            });
        }
        menu.exec(taskView.viewport()->mapToGlobal(point));
    });
    for (auto *view : {&symbols, &problems}) {
        view->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(view, &QWidget::customContextMenuRequested, this, [this, view](const QPoint &point) {
            auto *item = view->itemAt(point);
            if (item)
                view->setCurrentItem(item);
            QMenu menu(view);
            if (item) {
                const auto snapshot = std::make_shared<QTreeWidgetItem>();
                for (int role = Qt::UserRole; role <= Qt::UserRole + 2; ++role)
                    snapshot->setData(0, role, item->data(0, role));
                if (snapshot->data(0, Qt::UserRole + 2).toString().isEmpty() && current() &&
                    !current()->path.isEmpty())
                    snapshot->setData(0, Qt::UserRole + 2, QUrl::fromLocalFile(current()->path).toString());
                QStringList cells;
                for (int i = 0; i < item->columnCount(); ++i)
                    cells.append(item->text(i));
                menu.addAction(tr("Go To"), this, [this, snapshot] {
                    navigateSymbol(snapshot.get());
                });
                menu.addAction(tr("Copy Row"), this, [cells] {
                    QApplication::clipboard()->setText(cells.join("\t"));
                });
            }
            menu.addAction(tr("Expand All"), view, &QTreeWidget::expandAll);
            menu.addAction(tr("Collapse All"), view, &QTreeWidget::collapseAll);
            menu.exec(view->viewport()->mapToGlobal(point));
        });
    }
}
