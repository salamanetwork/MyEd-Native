#include "index_process.hpp"
#include "project_operations.hpp"
#include "window.hpp"
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QStatusBar>
#include <QVBoxLayout>

void Window::showIndexStatus() {
    if (indexStatus) {
        auto *p = qobject_cast<QDockWidget *>(indexStatus->parentWidget()->parentWidget());
        if (p) {
            p->setVisible(!p->isVisible());
            return;
        }
    }
    auto *container = new QWidget;
    auto *layout = new QVBoxLayout(container);
    auto *controls = new QHBoxLayout;
    layout->addLayout(controls);
    auto *pause = new QPushButton(tr("Pause / Resume"), container);
    auto *cancel = new QPushButton(tr("Cancel"), container);
    auto *restart = new QPushButton(tr("Reindex"), container);
    controls->addWidget(pause);
    controls->addWidget(cancel);
    controls->addWidget(restart);
    auto *summary = new QLabel(container);
    layout->addWidget(summary);
    indexStatus = new QPlainTextEdit(container);
    indexStatus->setReadOnly(true);
    indexStatus->setPlainText(indexEvents.join("\n"));
    indexStatus->document()->setMaximumBlockCount(1000);
    layout->addWidget(indexStatus);
    auto *panel = dock(tr("Indexing Progress and Errors"), container, Qt::BottomDockWidgetArea);
    panel->setObjectName("IndexProgress");
    auto *timer = new QTimer(container);
    timer->setInterval(300);
    connect(timer, &QTimer::timeout, container, [this, summary] {
        summary->setText(
            indexService && !indexService->finished
                ? tr("%1 · %2 files processed · worker budget %3MiB")
                      .arg(indexService->paused ? tr("Paused") : tr("Indexing in separate process"))
                      .arg(indexService->progress)
                      .arg(QSettings().value("index/memoryMiB", 128).toInt())
                : tr("No active index worker"));
    });
    timer->start();
    connect(pause, &QPushButton::clicked, container, [this] {
        if (indexService && !indexService->finished)
            indexService->pause(!indexService->paused);
    });
    connect(cancel, &QPushButton::clicked, container, [this] {
        cancelProjectIndex();
    });
    connect(restart, &QPushButton::clicked, container, [this] {
        indexRoot.clear();
        indexWorkspace();
    });
    panel->show();
}
void Window::explorerOperations() {
    const auto selected = tree.currentIndex();
    if (!selected.isValid())
        return;
    const auto path = model.filePath(selected);
    QFileInfo original(path);
    if (activeRoot.isEmpty() || QFileInfo(activeRoot).canonicalFilePath() == original.canonicalFilePath()) {
        problem(tr("Choose a file or subfolder, not the project root."));
        return;
    }
    bool ok;
    const auto action =
        QInputDialog::getItem(this, tr("Explorer Operation"), path,
                              {tr("Move / Rename with Preview"), tr("Move to Recycle Bin")}, 0, false, &ok);
    if (!ok)
        return;
    for (int i = 0; i < tabs.count(); ++i) {
        const auto p = static_cast<Document *>(tabs.widget(i))->path;
        if (p == original.canonicalFilePath() || p.startsWith(original.canonicalFilePath() + "/")) {
            problem(tr("Close affected open files before moving or recycling them."));
            return;
        }
    }
    if (action == tr("Move to Recycle Bin")) {
        if (QMessageBox::question(
                this, tr("Move to Recycle Bin"),
                tr("Recycle this item and its contents?\n%1\nNo permanent-delete fallback is used.")
                    .arg(path)) != QMessageBox::Yes)
            return;
        QString trashed;
        if (!QFile::moveToTrash(path, &trashed))
            problem(tr("The operating system could not recycle this item. It was not permanently deleted."));
        else {
            statusBar()->showMessage(tr("Moved to Recycle Bin: %1").arg(trashed), 6000);
            indexRoot.clear();
            indexWorkspace();
        }
        return;
    }
    const auto destination =
        QInputDialog::getText(this, tr("Destination"), tr("New absolute path"), QLineEdit::Normal, path, &ok);
    if (!ok || destination == path)
        return;
    const auto target = QDir::cleanPath(destination);
    if (!QDir::isAbsolutePath(target) || !ProjectOperations::inside(activeRoot, path) ||
        !ProjectOperations::inside(activeRoot, target) || target.startsWith(path + "/")) {
        problem(tr(
            "Use a new path inside the active root, outside the source subtree and without symbolic links."));
        return;
    }
    QDialog review(this);
    review.setWindowTitle(tr("Move Plan and Conflicts"));
    QVBoxLayout layout(&review);
    QTreeWidget rows;
    rows.setHeaderLabels({tr("Source"), tr("Destination"), tr("Conflict")});
    new QTreeWidgetItem(&rows, {path, target,
                                QFileInfo::exists(target) ? tr("Destination exists — choose another path")
                                                          : tr("No conflict")});
    layout.addWidget(&rows);
    QDialogButtonBox buttons(QDialogButtonBox::Apply | QDialogButtonBox::Cancel);
    buttons.button(QDialogButtonBox::Apply)->setEnabled(!QFileInfo::exists(target));
    layout.addWidget(&buttons);
    connect(buttons.button(QDialogButtonBox::Apply), &QPushButton::clicked, &review, &QDialog::accept);
    connect(&buttons, &QDialogButtonBox::rejected, &review, &QDialog::reject);
    if (review.exec() != QDialog::Accepted)
        return;
    if (QFileInfo::exists(target) || QFileInfo(path).lastModified() != original.lastModified() ||
        QFileInfo(path).size() != original.size()) {
        problem(tr("The source or destination changed since preview. Review again."));
        return;
    }
    if (!QDir().mkpath(QFileInfo(target).absolutePath()) || !QDir().rename(path, target)) {
        problem(tr("Move failed. Cross-filesystem copy/delete is not attempted."));
        return;
    }
    indexRoot.clear();
    indexWorkspace();
}
void Window::addNextBatchTools(QMenu *settings, QMenu *tools) {
    settings->addAction(tr("Settings Center — Search / Profiles…"), this, [this] {
        settingsCenter();
    });
    settings->addAction(tr("Live Theme and Syntax Colors…"), this, [this] {
        themeEditor();
    });
    settings->addAction(tr("Current Language Appearance…"), this, [this] {
        languageAppearance();
    });
    tools->addAction(tr("Indexing Progress / Pause / Resume"), this, [this] {
        showIndexStatus();
    });
    auto *explorer = tools->addMenu(tr("Explorer Tools"));
    explorer->addAction(tr("Move / Recycle Selected Item…"), this, [this] {
        explorerOperations();
    });
    explorer->addAction(tr("Show Sizes and Sort by Size"), this, [this] {
        tree.setColumnHidden(1, false);
        tree.sortByColumn(1, Qt::DescendingOrder);
        QSettings().setValue("explorer/showSize", true);
        QSettings().setValue("explorer/sortColumn", 1);
        QSettings().setValue("explorer/sortDescending", true);
    });
    explorer->addAction(tr("Generated Folder Exclusions…"), this, [this] {
        if (activeRoot.isEmpty())
            return;
        QDialog dialog(this);
        dialog.setWindowTitle(tr("Generated Folders — Review Exclusions"));
        QVBoxLayout l(&dialog);
        QListWidget list;
        auto exclusions = sharedProjectExclusions();
        for (const auto &name :
             QStringList{"node_modules", "vendor", "build", "dist", "target", "out", "coverage", ".cache",
                         ".next", ".nuxt", "__pycache__", ".gradle", "bin", "obj", "generated"}) {
            if (!QFileInfo(QDir(activeRoot).filePath(name)).isDir())
                continue;
            auto *item = new QListWidgetItem(name, &list);
            item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
            item->setCheckState(exclusions.contains(name) ? Qt::Checked : Qt::Unchecked);
        }
        l.addWidget(&list);
        QDialogButtonBox b(QDialogButtonBox::Apply | QDialogButtonBox::Cancel);
        l.addWidget(&b);
        connect(b.button(QDialogButtonBox::Apply), &QPushButton::clicked, &dialog, &QDialog::accept);
        connect(&b, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        if (dialog.exec() != QDialog::Accepted)
            return;
        for (int i = 0; i < list.count(); ++i) {
            const auto *item = list.item(i);
            exclusions.removeAll(item->text());
            if (item->checkState() == Qt::Checked)
                exclusions.append(item->text());
        }
        QSettings().setValue("project/exclusions", exclusions);
        indexRoot.clear();
        indexWorkspace();
    });
    auto *favorites = explorer->addMenu(tr("Workspace Favorites"));
    favorites->addAction(tr("Add Current File / Folder"), this, [this] {
        const auto path = tree.currentIndex().isValid() ? model.filePath(tree.currentIndex()) : activeRoot;
        if (path.isEmpty())
            return;
        auto list = QSettings().value("explorer/favorites").toStringList();
        list.removeAll(path);
        list.prepend(path);
        list = list.mid(0, 100);
        QSettings().setValue("explorer/favorites", list);
    });
    connect(favorites, &QMenu::aboutToShow, this, [this, favorites] {
        while (favorites->actions().size() > 1) {
            auto *a = favorites->actions().last();
            favorites->removeAction(a);
            delete a;
        }
        for (const auto &path : QSettings().value("explorer/favorites").toStringList())
            favorites->addAction(path, this, [this, path] {
                if (!QFileInfo::exists(path)) {
                    problem(tr("Favorite path no longer exists."));
                    return;
                }
                if (QFileInfo(path).isDir()) {
                    model.setRootPath(path);
                    tree.setRootIndex(model.index(path));
                } else
                    openFile(path);
            });
        favorites->addAction(tr("Remove Favorite…"), this, [this] {
            auto list = QSettings().value("explorer/favorites").toStringList();
            bool ok;
            const auto value =
                QInputDialog::getItem(this, tr("Remove Favorite"), tr("Path"), list, 0, false, &ok);
            if (ok) {
                list.removeAll(value);
                QSettings().setValue("explorer/favorites", list);
            }
        });
    });
    tools->addAction(tr("Toggle Editor Focus Mode"), this, [this] {
        toggleFocusEditor(!editorMaximized);
    });
    tree.setSortingEnabled(true);
    tree.setColumnHidden(1, !QSettings().value("explorer/showSize", true).toBool());
    tree.sortByColumn(qBound(0, QSettings().value("explorer/sortColumn", 0).toInt(), 3),
                      QSettings().value("explorer/sortDescending", false).toBool() ? Qt::DescendingOrder
                                                                                   : Qt::AscendingOrder);
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget *, QWidget *now) {
        for (auto *panel : findChildren<QDockWidget *>()) {
            const bool active = QSettings().value("editor/focusIndicator", true).toBool() && now &&
                                (panel == now || panel->isAncestorOf(now));
            panel->setStyleSheet(
                active ? "QDockWidget::title { border-bottom: 2px solid palette(highlight); }" : QString());
        }
    });
}
