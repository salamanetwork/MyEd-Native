#include "window.hpp"
#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileDialog>
#include <QHeaderView>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QStyle>
#include <QTemporaryDir>
#include <QThread>
#include <QTreeWidgetItemIterator>
#include <cstdio>

namespace {
constexpr int PathRole = Qt::UserRole, KindRole = Qt::UserRole + 1, ProjectRole = Qt::UserRole + 2,
              NodeRole = Qt::UserRole + 3;
QTreeWidgetItem *node(QTreeWidgetItem *parent, const QString &name, const QString &path, const QString &kind,
                      int project) {
    static quint64 nextNode = 0;
    auto *item = new QTreeWidgetItem(parent, {name});
    item->setData(0, NodeRole, QVariant::fromValue(qulonglong(++nextNode)));
    item->setData(0, PathRole, path);
    item->setData(0, KindRole, kind);
    item->setData(0, ProjectRole, project);
    item->setToolTip(0, path);
    auto icon = kind == "Project"     ? myEdFileIcon("project.edx")
                : kind == "Workspace" ? myEdFileIcon("workspace.edw")
                                      : myEdFileIcon(path);
    if (icon.isNull() && item->treeWidget())
        icon = item->treeWidget()->style()->standardIcon(
            kind == "Folder" || kind == "Virtual Folder" ? QStyle::SP_DirIcon : QStyle::SP_FileIcon);
    item->setIcon(0, icon);
    if (kind == "Folder")
        item->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
    return item;
}
QString identity(QTreeWidgetItem *item) {
    return QString::number(item->data(0, NodeRole).toULongLong());
}
QString expansionKey(QTreeWidgetItem *item) {
    return QString::number(item->data(0, ProjectRole).toInt()) + "|" + item->data(0, KindRole).toString() +
           "|" + item->data(0, PathRole).toString() + "|" + item->text(0);
}
} // namespace

void Window::openFolderContext(const QString &input, int mode, int selected) {
    const auto path = QFileInfo(input).canonicalFilePath();
    if (!QFileInfo(path).isDir())
        return;
    if (mode < 0 && !projects.isEmpty()) {
        QMessageBox choice(QMessageBox::Question, tr("Open Folder"), tr("How should this folder be opened?"),
                           QMessageBox::NoButton, this);
        auto *separate = choice.addButton(tr("Open as Temporary Project"), QMessageBox::AcceptRole);
        auto *add = choice.addButton(tr("Add to Existing Project"), QMessageBox::ActionRole);
        choice.addButton(QMessageBox::Cancel);
        choice.exec();
        if (choice.clickedButton() == add)
            mode = 1;
        else if (choice.clickedButton() == separate)
            mode = 0;
        else
            return;
    }
    if (mode == 1 && !projects.isEmpty()) {
        if (selected < 0 && projects.size() > 1) {
            QStringList names;
            for (int i = 0; i < projects.size(); ++i)
                names.append(QString::number(i + 1) + " · " + projects[i].name + " — " + projects[i].root);
            bool ok = false;
            const auto name =
                QInputDialog::getItem(this, tr("Target Project"), tr("Add folder to which project?"), names,
                                      qMax(0, projectsView.currentRow()), false, &ok);
            if (!ok)
                return;
            selected = names.indexOf(name);
        }
        if (selected < 0)
            selected = 0;
        if (selected >= projects.size())
            return;
        {
            const QSignalBlocker block(&projectsView);
            projectsView.setCurrentRow(selected);
        }
        addFolderToProject(path);
        return;
    }
    for (int i = 0; i < projects.size(); ++i)
        if (projects[i].root == path) {
            standaloneFolder = path;
            {
                const QSignalBlocker block(&projectsView);
                projectsView.setCurrentRow(i);
            }
            updateContext();
            return;
        }
    auto next = projects;
    next.append(
        Project{{}, QFileInfo(path).fileName().isEmpty() ? path : QFileInfo(path).fileName(), path, {}, {}});
    if (!workspaceRoots.contains(path))
        workspaceRoots.append(path);
    setProjects(next, next.size() - 1);
    standaloneFolder = path;
    updateContext();
    folderDock->show();
}

QJsonArray Window::temporaryProjectDefinitions(const QDir &anchor) const {
    QJsonArray result;
    for (const auto &project : projects)
        if (project.file.isEmpty()) {
            QJsonArray folders;
            for (const auto &path : project.folders)
                folders.append(anchor.relativeFilePath(path));
            result.append(QJsonObject{{"name", project.name},
                                      {"root", anchor.relativeFilePath(project.root)},
                                      {"folders", folders},
                                      {"virtualFolders", project.virtualFolders}});
        }
    return result;
}
void Window::restoreTemporaryProjects(const QJsonArray &definitions, const QDir &anchor) {
    auto next = projects;
    bool changed = false;
    for (const auto &value : definitions) {
        const auto data = value.toObject();
        if (!data.value("root").isString() || data.value("root").toString().isEmpty())
            continue;
        const auto root =
            QFileInfo(anchor.absoluteFilePath(data.value("root").toString())).canonicalFilePath();
        if (!QFileInfo(root).isDir())
            continue;
        Project incoming{{},
                         data.value("name").toString(QFileInfo(root).fileName()),
                         root,
                         {},
                         data.value("virtualFolders").toObject()};
        for (const auto &value : data.value("folders").toArray()) {
            const auto folder = QFileInfo(anchor.absoluteFilePath(value.toString())).canonicalFilePath();
            if (QFileInfo(folder).isDir() && folder != root && !incoming.folders.contains(folder))
                incoming.folders.append(folder);
        }
        bool duplicate = false;
        for (auto &existing : next)
            if (existing.root == root) {
                duplicate = true;
                if (existing.file.isEmpty()) {
                    existing = incoming;
                    changed = true;
                }
                break;
            }
        if (!duplicate) {
            next.append(incoming);
            changed = true;
        }
        if (!workspaceRoots.contains(root))
            workspaceRoots.append(root);
    }
    if (changed)
        setProjects(next, projectsView.currentRow() < 0 ? 0 : projectsView.currentRow());
}

void Window::setupHierarchy() {
    projectsView.setParent(this);
    projectsView.hide();
    workspaceView.setParent(this);
    workspaceView.hide();
    propertiesView.setHeaderLabels({tr("Property"), tr("Value")});
    propertiesView.setRootIsDecorated(false);
    propertiesView.setSelectionMode(QAbstractItemView::ExtendedSelection);
    propertiesView.header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    propertiesView.header()->setStretchLastSection(true);
    propertiesDock = dock(tr("Properties"), &propertiesView, Qt::RightDockWidgetArea);
    propertiesDock->setObjectName("Properties");
    propertiesDock->hide();
    propertiesView.setContextMenuPolicy(Qt::CustomContextMenu);
    connect(&propertiesView, &QWidget::customContextMenuRequested, this, [this](const QPoint &point) {
        auto *popup = new QMenu(&propertiesView);
        connect(popup, &QMenu::aboutToHide, popup, &QObject::deleteLater);
        QMenu &menu = *popup;
        auto *item = propertiesView.itemAt(point);
        const QString value = item ? item->text(1) : QString();
        menu.addAction(tr("Copy Value"), this, [value] {
            QApplication::clipboard()->setText(value);
        });
        menu.addAction(tr("Copy All Properties"), this, [this] {
            QStringList rows;
            for (int i = 0; i < propertiesView.topLevelItemCount(); ++i) {
                const auto *row = propertiesView.topLevelItem(i);
                rows.append(row->text(0) + "\t" + row->text(1));
            }
            QApplication::clipboard()->setText(rows.join('\n'));
        });
        menu.popup(propertiesView.viewport()->mapToGlobal(point));
    });
    propertiesTimer.setSingleShot(true);
    propertiesTimer.setInterval(200);
    connect(&propertiesTimer, &QTimer::timeout, this, [this] {
        refreshProperties();
    });
    connect(tree.selectionModel(), &QItemSelectionModel::currentChanged, this,
            [this](const QModelIndex &index) {
                if (index.isValid())
                    showProperties(model.filePath(index), model.isDir(index) ? "Folder" : "File");
            });
    projectHierarchy.setObjectName("ProjectHierarchy");
    workspaceHierarchy.setObjectName("WorkspaceHierarchy");
    for (auto *view : {&projectHierarchy, &workspaceHierarchy}) {
        view->setHeaderLabels({tr("Name")});
        view->setAnimated(false);
        view->setUniformRowHeights(true);
        view->setSelectionMode(QAbstractItemView::SingleSelection);
        connect(view, &QTreeWidget::itemExpanded, this, [this](QTreeWidgetItem *item) {
            if (item->data(0, KindRole).toString() == "Folder")
                populateHierarchyFolder(item);
        });
        connect(view, &QTreeWidget::currentItemChanged, this, [this, view](QTreeWidgetItem *item) {
            if (!item)
                return;
            const auto path = item->data(0, PathRole).toString(), kind = item->data(0, KindRole).toString(),
                       token = identity(item);
            const int row = item->data(0, ProjectRole).toInt();
            showProperties(path, kind, row);
            if (row < 0 || row >= projects.size())
                return;
            const auto root = projects[row].root, file = projects[row].file;
            const QPointer<QTreeWidget> source(view);
            if (row == projectsView.currentRow() &&
                (activeRoot == root || projects[row].folders.contains(activeRoot)))
                return;
            QTimer::singleShot(0, this, [this, source, path, kind, token, row, root, file] {
                if (!source || !source->currentItem() || identity(source->currentItem()) != token ||
                    row >= projects.size() || projects[row].root != root || projects[row].file != file)
                    return;
                {
                    const QSignalBlocker block(&projectsView);
                    projectsView.setCurrentRow(row);
                }
                standaloneFolder.clear();
                updateContext();
                showProperties(path, kind, row);
            });
        });
        const auto activate = [this](QTreeWidgetItem *item, bool reveal) {
            if (!item)
                return;
            const auto path = item->data(0, PathRole).toString(), kind = item->data(0, KindRole).toString();
            const int row = item->data(0, ProjectRole).toInt();
            if (kind == "File") {
                if (row >= 0 && row < projects.size() && row != projectsView.currentRow()) {
                    {
                        const QSignalBlocker block(&projectsView);
                        projectsView.setCurrentRow(row);
                    }
                    standaloneFolder.clear();
                    updateContext();
                }
                openFile(path);
                if (reveal) {
                    standaloneFolder = QFileInfo(path).absolutePath();
                    updateContext();
                    tree.setCurrentIndex(model.index(path));
                    folderDock->show();
                    folderDock->raise();
                }
                return;
            }
            if (kind != "Folder" && kind != "Project")
                return;
            {
                const QSignalBlocker block(&projectsView);
                if (row >= 0 && row < projects.size())
                    projectsView.setCurrentRow(row);
            }
            if (kind == "Folder")
                standaloneFolder = path;
            else
                standaloneFolder.clear();
            auto *view = item->treeWidget();
            const auto key = identity(item);
            updateContext();
            if (kind == "Folder")
                for (QTreeWidgetItemIterator it(view); *it; ++it)
                    if (identity(*it) == key) {
                        (*it)->setExpanded(true);
                        populateHierarchyFolder(*it);
                        break;
                    }
            if (reveal) {
                folderDock->show();
                folderDock->raise();
            }
            showProperties(path, kind, row);
        };
        const auto dispatch = [this, view, activate](QTreeWidgetItem *item, bool reveal) {
            if (!item)
                return;
            const auto token = identity(item);
            const QPointer<QTreeWidget> target(view);
            QTimer::singleShot(0, this, [target, token, activate, reveal] {
                if (!target)
                    return;
                for (QTreeWidgetItemIterator it(target); *it; ++it)
                    if (identity(*it) == token) {
                        activate(*it, reveal);
                        return;
                    }
            });
        };
        connect(view, &QTreeWidget::itemClicked, this, [dispatch](QTreeWidgetItem *item, int) {
            if (item->data(0, KindRole).toString() == "Project")
                dispatch(item, false);
        });
        connect(view, &QTreeWidget::itemActivated, this, [dispatch](QTreeWidgetItem *item, int) {
            dispatch(item, false);
        });
        view->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(
            view, &QWidget::customContextMenuRequested, this, [this, view, dispatch](const QPoint &point) {
                auto *item = view->itemAt(point);
                auto *popup = new QMenu(view);
                connect(popup, &QMenu::aboutToHide, popup, &QObject::deleteLater);
                QMenu &menu = *popup;
                menu.addAction(tr("Open / Add Folder…"), this, [this] {
                    const auto path = QFileDialog::getExistingDirectory(this, tr("Open Folder"));
                    if (!path.isEmpty())
                        openFolderContext(path);
                });
                menu.addAction(tr("Add Project…"), this, [this] {
                    const auto path = QFileDialog::getOpenFileName(this, tr("Add Project"), activeRoot,
                                                                   tr("MyEd Project (*.edx)"));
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
                });
                if (view == &workspaceHierarchy)
                    menu.addAction(tr("Save Workspace…"), this, [this] {
                        saveWorkspace();
                    });
                if (!item) {
                    menu.popup(view->viewport()->mapToGlobal(point));
                    return;
                }
                view->setCurrentItem(item);
                const auto path = item->data(0, PathRole).toString(),
                           kind = item->data(0, KindRole).toString();
                const int project = item->data(0, ProjectRole).toInt();
                const auto key = identity(item);
                menu.addSeparator();
                menu.addAction(tr("Open / Reveal in File Explorer"), this, [view, key, dispatch] {
                    for (QTreeWidgetItemIterator it(view); *it; ++it)
                        if (identity(*it) == key) {
                            dispatch(*it, true);
                            return;
                        }
                });
                menu.addAction(tr("Copy Path"), this, [path] {
                    QApplication::clipboard()->setText(QDir::toNativeSeparators(path));
                });
                menu.addAction(tr("Properties"), this, [this, path, kind, project] {
                    showProperties(path, kind, project);
                    propertiesDock->show();
                    propertiesDock->raise();
                });
                if (kind == "Folder" || kind == "Project" || kind == "File") {
                    const auto folder = kind == "File" ? QFileInfo(path).absolutePath() : path;
                    menu.addAction(tr("New File…"), this, [this, folder] {
                        newExplorerEntry(folder, false);
                    });
                    menu.addAction(tr("New Folder…"), this, [this, folder] {
                        newExplorerEntry(folder, true);
                    });
                }
                if (project >= 0 && project < projects.size() && projects[project].folders.contains(path))
                    menu.addAction(tr("Remove Folder Reference"), this, [this, project, path] {
                        if (project >= projects.size())
                            return;
                        auto &p = projects[project];
                        auto folders = p.folders;
                        folders.removeAll(path);
                        if (!p.file.isEmpty()) {
                            auto data = loadObject(p.file);
                            QJsonArray entries;
                            for (const auto &folder : folders)
                                entries.append(QFileInfo(p.file).dir().relativeFilePath(folder));
                            data.insert("folders", entries);
                            if (!writeDefinition(p.file, data))
                                return;
                        }
                        p.folders = folders;
                        if (standaloneFolder == path || standaloneFolder.startsWith(path + "/"))
                            standaloneFolder.clear();
                        updateContext();
                    });
                if (project >= 0 && project < projects.size()) {
                    menu.addAction(tr("Add Folder to This Project…"), this, [this, project] {
                        const auto path = QFileDialog::getExistingDirectory(this, tr("Add Folder"));
                        if (!path.isEmpty())
                            openFolderContext(path, 1, project);
                    });
                    if (kind == "Project")
                        menu.addAction(tr("New Virtual Folder…"), this, [this, project] {
                            if (project >= projects.size())
                                return;
                            bool ok = false;
                            const auto name =
                                QInputDialog::getText(this, tr("Virtual Folder"), tr("Group name"),
                                                      QLineEdit::Normal, {}, &ok)
                                    .trimmed();
                            if (!ok || name.isEmpty())
                                return;
                            auto &p = projects[project];
                            auto groups = p.file.isEmpty()
                                              ? p.virtualFolders
                                              : loadObject(p.file).value("virtualFolders").toObject();
                            if (groups.contains(name)) {
                                problem(tr("Group already exists."));
                                return;
                            }
                            groups.insert(name, QJsonArray{});
                            if (!p.file.isEmpty()) {
                                auto data = loadObject(p.file);
                                data.insert("virtualFolders", groups);
                                if (!writeDefinition(p.file, data))
                                    return;
                            }
                            p.virtualFolders = groups;
                            updateContext();
                        });
                    if (kind == "Virtual Folder") {
                        const auto group = item->text(0);
                        menu.addAction(tr("Add File References…"), this, [this, project, group] {
                            if (project >= projects.size())
                                return;
                            const auto paths = QFileDialog::getOpenFileNames(this, tr("Add File References"),
                                                                             projects[project].root);
                            if (paths.isEmpty())
                                return;
                            auto &p = projects[project];
                            auto groups = p.file.isEmpty()
                                              ? p.virtualFolders
                                              : loadObject(p.file).value("virtualFolders").toObject();
                            auto entries = groups.value(group).toArray();
                            const QDir anchor(p.file.isEmpty() ? p.root : QFileInfo(p.file).absolutePath());
                            for (const auto &path : paths) {
                                const auto ref = anchor.relativeFilePath(path);
                                if (!entries.contains(ref))
                                    entries.append(ref);
                            }
                            groups.insert(group, entries);
                            if (!p.file.isEmpty()) {
                                auto data = loadObject(p.file);
                                data.insert("virtualFolders", groups);
                                if (!writeDefinition(p.file, data))
                                    return;
                            }
                            p.virtualFolders = groups;
                            updateContext();
                        });
                    }
                    if (projects[project].file.isEmpty() && kind == "Project")
                        menu.addAction(tr("Save Temporary Project As…"), this, [this, project] {
                            materializeProject(project);
                        });
                    if (!projects[project].file.isEmpty())
                        menu.addAction(tr("Edit Project Definition"), this, [this, project] {
                            if (project < projects.size())
                                openFile(projects[project].file);
                        });
                }
                menu.popup(view->viewport()->mapToGlobal(point));
            });
    }
    const auto refresh = [this](const QString &path) {
        for (auto *view : {&projectHierarchy, &workspaceHierarchy}) {
            QList<QTreeWidgetItem *> matches;
            for (QTreeWidgetItemIterator it(view); *it; ++it)
                if ((*it)->data(0, KindRole).toString() == "Folder" &&
                    (*it)->data(0, PathRole).toString() == path && (*it)->isExpanded())
                    matches.append(*it);
            for (auto *item : matches) {
                hierarchyJobs.remove(view->objectName() + "|" + identity(item));
                populateHierarchyFolder(item);
            }
        }
    };
    connect(&model, &QFileSystemModel::directoryLoaded, this, [this, refresh](const QString &path) {
        hierarchyLoaded.insert(path);
        refresh(path);
    });
    connect(&model, &QAbstractItemModel::rowsRemoved, this,
            [this, refresh](const QModelIndex &parent, int, int) {
                refresh(model.filePath(parent));
            });
    connect(&model, &QAbstractItemModel::dataChanged, this,
            [this, refresh](const QModelIndex &top, const QModelIndex &) {
                refresh(model.filePath(top.parent()));
            });
    connect(&model, &QAbstractItemModel::rowsInserted, this,
            [this, refresh](const QModelIndex &parent, int, int) {
                refresh(model.filePath(parent));
            });
}

void Window::rebuildHierarchy() {
    QJsonArray definitions;
    for (const auto &p : projects)
        definitions.append(QJsonObject{
            {"name", p.name},
            {"file", p.file},
            {"root", p.root},
            {"folders", QJsonArray::fromStringList(p.folders)},
            {"virtualFolders",
             p.file.isEmpty() ? p.virtualFolders : loadObject(p.file).value("virtualFolders").toObject()}});
    const auto stamp =
        QString::fromUtf8(QJsonDocument(QJsonObject{{"workspace", workspace},
                                                    {"projects", definitions},
                                                    {"roots", QJsonArray::fromStringList(workspaceRoots)}})
                              .toJson(QJsonDocument::Compact));
    if (stamp == hierarchyStamp)
        return;
    hierarchyStamp = stamp;
    hierarchyJobs.clear();
    for (auto *view : {&projectHierarchy, &workspaceHierarchy}) {
        QSet<QString> expanded;
        for (QTreeWidgetItemIterator it(view); *it; ++it)
            if ((*it)->isExpanded())
                expanded.insert(expansionKey(*it));
        const QSignalBlocker block(view);
        view->clear();
        QTreeWidgetItem *parent = view->invisibleRootItem();
        if (view == &workspaceHierarchy &&
            (!projects.isEmpty() || !workspaceRoots.isEmpty() || !workspace.isEmpty())) {
            const auto name = workspace.isEmpty()
                                  ? (projects.isEmpty() ? QFileInfo(workspaceRoots.value(0)).fileName()
                                                        : projects.first().name) +
                                        tr(" (Temporary Workspace)")
                                  : QFileInfo(workspace).fileName();
            parent = node(parent, name,
                          workspace.isEmpty()
                              ? (projects.isEmpty() ? workspaceRoots.value(0) : projects.first().root)
                              : workspace,
                          "Workspace", -1);
            parent->setExpanded(true);
        }
        for (int i = 0; i < projects.size(); ++i) {
            const auto &p = projects[i];
            auto *project = node(parent, p.name + (p.file.isEmpty() ? tr(" (Temporary Project)") : QString()),
                                 p.root, "Project", i);
            auto *root = node(project, QFileInfo(p.root).fileName(), p.root, "Folder", i);
            for (const auto &folder : p.folders)
                node(project, QFileInfo(folder).fileName(), folder, "Folder", i);
            const auto groups = definitions[i].toObject().value("virtualFolders").toObject();
            for (auto group = groups.begin(); group != groups.end(); ++group) {
                auto *entry = node(project, group.key(), {}, "Virtual Folder", i);
                const QDir anchor(p.file.isEmpty() ? p.root : QFileInfo(p.file).absolutePath());
                for (const auto &value : group.value().toArray()) {
                    const auto path = anchor.absoluteFilePath(value.toString());
                    node(entry, QFileInfo(path).fileName(), path, "File", i);
                }
                entry->setExpanded(true);
            }
            project->setExpanded(true);
            root->setExpanded(true);
            populateHierarchyFolder(root);
        }
        for (const auto &folder : workspaceRoots) {
            bool owned = false;
            for (const auto &p : projects)
                if (p.root == folder || p.folders.contains(folder)) {
                    owned = true;
                    break;
                }
            if (!owned)
                node(parent, QFileInfo(folder).fileName(), folder, "Folder", -1);
        }
        // Restore already explored descendants without recursively reading the filesystem.
        for (QTreeWidgetItemIterator it(view); *it; ++it)
            if (expanded.contains(expansionKey(*it))) {
                (*it)->setExpanded(true);
                if ((*it)->data(0, KindRole).toString() == "Folder")
                    populateHierarchyFolder(*it);
            }
    }
}

void Window::populateHierarchyFolder(QTreeWidgetItem *item) {
    auto *view = item->treeWidget();
    if (!view)
        return;
    const auto path = item->data(0, PathRole).toString(), itemKey = identity(item),
               jobKey = view->objectName() + "|" + itemKey;
    if (hierarchyJobs.contains(jobKey))
        return;
    const auto index = model.index(path);
    if (!index.isValid())
        return;
    if (model.canFetchMore(index))
        model.fetchMore(index);
    const auto stamp = hierarchyStamp;
    const auto serial = ++hierarchyJobSerial;
    hierarchyJobs.insert(jobKey, serial);
    struct Listing {
        int next = 0;
        QSet<QString> existing, found;
    };
    auto listing = std::make_shared<Listing>();
    for (int i = 0; i < item->childCount(); ++i)
        listing->existing.insert(item->child(i)->data(0, PathRole).toString());
    const QPointer<QTreeWidget> target(view);
    auto step = std::make_shared<std::function<void()>>();
    const std::weak_ptr<std::function<void()>> weak = step;
    *step = [this, target, path, itemKey, jobKey, stamp, serial, listing, weak] {
        if (!target || hierarchyStamp != stamp || hierarchyJobs.value(jobKey) != serial)
            return;
        QTreeWidgetItem *parent = nullptr;
        for (QTreeWidgetItemIterator it(target); *it; ++it)
            if (identity(*it) == itemKey) {
                parent = *it;
                break;
            }
        if (!parent) {
            hierarchyJobs.remove(jobKey);
            return;
        }
        const auto index = model.index(path);
        if (!index.isValid()) {
            hierarchyJobs.remove(jobKey);
            return;
        }
        QElapsedTimer budget;
        budget.start();
        int processed = 0;
        while (listing->next < model.rowCount(index) && processed < 256 && budget.elapsed() < 8) {
            const auto child = model.index(listing->next++, 0, index);
            const auto file = model.fileInfo(child);
            const auto childPath = file.absoluteFilePath();
            listing->found.insert(childPath);
            ++processed;
            if (listing->existing.contains(childPath))
                continue;
            auto *entry = node(parent, file.fileName(), childPath,
                               file.isDir() && !file.isSymLink() ? "Folder" : "File",
                               parent->data(0, ProjectRole).toInt());
            if (file.isSymLink())
                entry->setToolTip(0, tr("Symbolic link: %1").arg(childPath));
        }
        if (listing->next < model.rowCount(index)) {
            if (auto again = weak.lock())
                QTimer::singleShot(0, this, [again] {
                    (*again)();
                });
            return;
        }
        if (hierarchyLoaded.contains(path))
            for (int i = parent->childCount() - 1; i >= 0; --i)
                if (!listing->found.contains(parent->child(i)->data(0, PathRole).toString()))
                    delete parent->takeChild(i);
        hierarchyJobs.remove(jobKey);
    };
    QTimer::singleShot(0, this, [step] {
        (*step)();
    });
}

void Window::showProperties(const QString &path, const QString &kind, int project) {
    propertiesPath = path;
    propertiesKind = kind;
    propertiesProject = project;
    propertiesProjectRoot = project >= 0 && project < projects.size() ? projects[project].root : QString();
    refreshProperties();
}
void Window::refreshProperties() {
    if (!propertiesDock)
        return;
    const QFileInfo info(propertiesPath);
    int row = -1;
    for (int i = 0; i < projects.size(); ++i)
        if (!propertiesProjectRoot.isEmpty() && projects[i].root == propertiesProjectRoot) {
            row = i;
            break;
        }
    if (propertiesPath.isEmpty() && propertiesKind == "File")
        row = projectsView.currentRow();
    if (row < 0 || row >= projects.size()) {
        row = -1;
        const auto root = rootForFile(propertiesPath);
        for (int i = 0; i < projects.size(); ++i)
            if (projects[i].root == root || projects[i].folders.contains(root) ||
                (!propertiesPath.isEmpty() && projects[i].file == propertiesPath)) {
                row = i;
                break;
            }
    }
    const QSignalBlocker block(&propertiesView);
    propertiesView.clear();
    const auto add = [this](const QString &name, const QString &value) {
        auto *item = new QTreeWidgetItem(&propertiesView, {name, value});
        item->setToolTip(1, value);
    };
    if (propertiesKind == "Workspace")
        row = -1;
    add(tr("Name"), propertiesPath.isEmpty() && propertiesKind == "File" ? tr("Untitled") : info.fileName());
    add(tr("Kind"), propertiesKind);
    add(tr("Path"), propertiesPath);
    add(tr("Workspace"), workspace.isEmpty() ? tr("Temporary Workspace") : workspace);
    add(tr("Project"), row >= 0 ? projects[row].name : tr("Not assigned"));
    add(tr("Project definition"),
        row >= 0 ? (projects[row].file.isEmpty() ? tr("Temporary — no .edx file") : projects[row].file)
                 : QString());
    add(tr("Root"), propertiesKind == "Workspace" ? (info.isDir() ? propertiesPath : info.absolutePath())
                    : row >= 0                    ? projects[row].root
                                                  : activeRoot);
    add(tr("Projects in workspace"), QString::number(projects.size()));
    if (info.exists()) {
        add(tr("Exists"), tr("Yes"));
        add(tr("Disk bytes"), QString::number(info.size()));
        add(tr("Modified"), info.lastModified().toString(Qt::ISODate));
        add(tr("Readable"), info.isReadable() ? tr("Yes") : tr("No"));
        add(tr("Writable"), info.isWritable() ? tr("Yes") : tr("No"));
    }
    if (info.isFile())
        add(tr("Language"), Document::detect(propertiesPath));
    for (int i = 0; i < tabs.count(); ++i) {
        auto *doc = static_cast<Document *>(tabs.widget(i));
        if (doc->path != propertiesPath || (propertiesPath.isEmpty() && doc != current()))
            continue;
        add(tr("Lines (buffer)"), QString::number(doc->source->document()->blockCount()));
        add(tr("Characters (buffer)"),
            QString::number(qMax(0, doc->source->document()->characterCount() - 1)));
        add(tr("Unsaved changes"), doc->isDirty() ? tr("Yes") : tr("No"));
        add(tr("Encoding"), doc->encodingName);
        break;
    }
    if (info.isDir()) {
        const auto index = model.index(propertiesPath);
        add(tr("Loaded directory entries"), QString::number(model.rowCount(index)));
    }
    if (row >= 0) {
        add(tr("Project folders"), QString::number(projects[row].folders.size() + 1));
    }
}

bool Window::verifyHierarchy(QApplication &app) {
    QTemporaryDir fixture;
    QDir dir(fixture.path());
    if (!fixture.isValid() || !dir.mkdir("one") || !dir.mkdir("two") || !dir.mkdir("extra") ||
        !dir.mkdir("one/sub"))
        return false;
    QFile file(dir.filePath("one/sub/test.py"));
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.write("print('test')\n");
    file.close();
    const auto savedProjects = projects;
    const auto savedRoots = workspaceRoots;
    const auto savedWorkspace = workspace;
    const auto savedFolder = standaloneFolder;
    const int savedRow = projectsView.currentRow();
    workspace.clear();
    workspaceRoots.clear();
    standaloneFolder.clear();
    setProjects({});
    openFolderContext(dir.filePath("one"), 0);
    openFolderContext(dir.filePath("two"), 0);
    openFolderContext(dir.filePath("extra"), 1, 0);
    bool valid = projects.size() == 2 && projects[0].file.isEmpty() &&
                 projects[0].folders.contains(dir.filePath("extra")) && projects[1].folders.isEmpty() &&
                 !QFileInfo::exists(dir.filePath("one/project.edx"));
    openFolderContext(dir.filePath("two"), 1, 0);
    closeFolder();
    valid = valid && projects.size() == 2 && projects[1].root == dir.filePath("two");
    closeWorkspace();
    valid = valid && projects.isEmpty() && workspaceRoots.isEmpty() &&
            projectHierarchy.topLevelItemCount() == 0 && workspaceHierarchy.topLevelItemCount() == 0;
    openFolderContext(dir.filePath("one"), 0);
    openFolderContext(dir.filePath("two"), 0);
    openFolderContext(dir.filePath("extra"), 1, 0);
    projects[0].virtualFolders.insert("Shared", QJsonArray{"sub/test.py"});
    const auto definitions = temporaryProjectDefinitions(dir);
    if (!writeDefinition(dir.filePath("saved.edw"), QJsonObject{{"schemaVersion", 1},
                                                                {"projects", QJsonArray{}},
                                                                {"temporaryProjects", definitions}}))
        return false;
    if (!loadWorkspace(dir.filePath("saved.edw"), false))
        return false;
    valid = valid && projects.size() == 2 && projects[0].virtualFolders.contains("Shared");
    auto sessionDefinitions = definitions;
    auto sessionProject = sessionDefinitions[0].toObject();
    sessionProject.insert("name", "Session override");
    sessionProject.insert("folders", QJsonArray{"two"});
    sessionDefinitions[0] = sessionProject;
    restoreTemporaryProjects(sessionDefinitions, dir);
    valid = valid && projects.size() == 2 && projects[0].name == "Session override" &&
            projects[0].folders == QStringList{dir.filePath("two")};
    restoreTemporaryProjects(definitions, dir);
    projects.clear();
    projectsView.clear();
    restoreTemporaryProjects(definitions, dir);
    valid = valid && projects.size() == 2 && projectHierarchy.topLevelItemCount() == 2 &&
            workspaceHierarchy.topLevelItemCount() == 1;
    QElapsedTimer wait;
    wait.start();
    bool found = false;
    while (!found && wait.elapsed() < 5000) {
        app.processEvents(QEventLoop::AllEvents, 20);
        for (QTreeWidgetItemIterator it(&projectHierarchy); *it; ++it) {
            if ((*it)->data(0, PathRole).toString() == dir.filePath("one/sub")) {
                (*it)->setExpanded(true);
                populateHierarchyFolder(*it);
            }
            if ((*it)->data(0, PathRole).toString() == file.fileName() && (*it)->parent() &&
                (*it)->parent()->data(0, KindRole).toString() == "Folder")
                found = true;
        }
        QThread::msleep(5);
    }
    valid = valid && found;
    for (QTreeWidgetItemIterator it(&projectHierarchy); *it; ++it)
        if ((*it)->data(0, PathRole).toString() == dir.filePath("one/sub")) {
            projectHierarchy.itemActivated(*it, 0);
            app.processEvents(QEventLoop::AllEvents, 20);
            valid = valid && activeRoot == projects[0].root && model.rootPath() == dir.filePath("one/sub");
            break;
        }
    if (projectHierarchy.topLevelItemCount() > 1) {
        projectHierarchy.itemClicked(projectHierarchy.topLevelItem(1), 0);
        app.processEvents(QEventLoop::AllEvents, 20);
        valid = valid && activeRoot == projects[1].root;
    }
    projects[0].folders.append(dir.filePath("one/sub"));
    updateContext();
    QElapsedTimer duplicates;
    duplicates.start();
    int copies = 0;
    while (duplicates.elapsed() < 5000) {
        app.processEvents(QEventLoop::AllEvents, 20);
        copies = 0;
        for (QTreeWidgetItemIterator it(&projectHierarchy); *it; ++it) {
            if ((*it)->data(0, PathRole).toString() == dir.filePath("one/sub")) {
                (*it)->setExpanded(true);
                populateHierarchyFolder(*it);
            }
            if ((*it)->data(0, PathRole).toString() == file.fileName() && (*it)->parent() &&
                (*it)->parent()->data(0, KindRole).toString() == "Folder")
                ++copies;
        }
        if (copies >= 2)
            break;
        QThread::msleep(5);
    }
    valid = valid && copies == 2;
    for (QTreeWidgetItemIterator it(&projectHierarchy); *it; ++it)
        if ((*it)->data(0, PathRole).toString() == file.fileName()) {
            projectHierarchy.setCurrentItem(*it);
            break;
        }
    app.processEvents(QEventLoop::AllEvents, 20);
    valid = valid && projectsView.currentRow() == 0;
    showProperties(file.fileName(), "File", 0);
    valid = valid && propertiesView.topLevelItemCount() > 5;
    const auto ownerName = projects[0].name;
    projects.swapItemsAt(0, 1);
    setProjects(projects, 0);
    bool ownerMatches = false;
    for (int i = 0; i < propertiesView.topLevelItemCount(); ++i) {
        const auto *item = propertiesView.topLevelItem(i);
        if (item->text(0) == tr("Project") && item->text(1) == ownerName)
            ownerMatches = true;
    }
    valid = valid && ownerMatches;
    if (!valid)
        std::fprintf(stderr, "Hierarchy regression failed: projects=%d tree=%d found=%d properties=%d\n",
                     int(projects.size()), projectHierarchy.topLevelItemCount(), int(found),
                     propertiesView.topLevelItemCount());
    workspace = savedWorkspace;
    workspaceRoots = savedRoots;
    standaloneFolder = savedFolder;
    setProjects(savedProjects, savedRow);
    standaloneFolder = savedFolder;
    updateContext();
    return valid;
}

void Window::materializeProject(int row) {
    if (row < 0 || row >= projects.size())
        return;
    const auto project = projects[row];
    const auto path = QFileDialog::getSaveFileName(
        this, tr("Save Project"), QDir(project.root).filePath("project.edx"), tr("MyEd Project (*.edx)"));
    if (path.isEmpty())
        return;
    const QDir anchor(QFileInfo(path).absolutePath());
    QJsonArray folders;
    for (const auto &folder : project.folders)
        folders.append(anchor.relativeFilePath(folder));
    QJsonObject groups;
    for (auto group = project.virtualFolders.begin(); group != project.virtualFolders.end(); ++group) {
        QJsonArray files;
        for (const auto &file : group.value().toArray())
            files.append(anchor.relativeFilePath(QDir(project.root).absoluteFilePath(file.toString())));
        groups.insert(group.key(), files);
    }
    if (!writeDefinition(path, {{"schemaVersion", 1},
                                {"name", project.name},
                                {"root", anchor.relativeFilePath(project.root)},
                                {"folders", folders},
                                {"virtualFolders", groups}}))
        return;
    auto next = projects;
    next[row] = readProject(path);
    setProjects(next, row);
}
