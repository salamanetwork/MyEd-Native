#include "toolbar_icons.hpp"
#include "window.hpp"
#include "stability.hpp"
#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QHideEvent>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStatusBar>
#include <QToolBar>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QWidgetAction>
#include <algorithm>

void Window::registerCommand(QAction *action, const QString &key, const QString &category,
                             const QString &title) {
    if (!action || action->isSeparator() || action->menu())
        return;
    commandCatalog.erase(std::remove_if(commandCatalog.begin(), commandCatalog.end(),
                                        [](const EditorCommand &e) {
                                            return !e.action;
                                        }),
                         commandCatalog.end());
    for (auto &entry : commandCatalog)
        if (entry.action == action) {
            if (!entry.aliases.contains(key))
                entry.aliases.append(key);
            return;
        }
    const auto rawTitle = cleanCommandText(action->text());
    const auto display = rawTitle == "With last saved" ? QString("Compare with Last Saved")
                         : title.isEmpty()
                             ? (rawTitle == "Reset" || rawTitle == "Zoom in" || rawTitle == "Zoom out"
                                    ? key.section(" / ", -2, -2) + " — " + rawTitle
                                    : rawTitle)
                             : title;
    const auto group = category.isEmpty() ? commandCategory(key) : category;
    // These entries are duplicate access paths to exactly the same existing command.
    for (auto &entry : commandCatalog)
        if (entry.action && entry.title == display && entry.category == group &&
            (display == "Preferences…" || display == "Go to Definition" || display == "Go to Declaration" ||
             display == "Find References" || display == "Rename Symbol…")) {
            entry.aliases.append(key);
            return;
        }
    EditorCommand entry{commandId(key), display, group, key, {key}, action};
    action->setProperty("myedCommandKey", key);
    action->setProperty("myedCommandId", entry.id);
    if (!action->property("myedDefaultShortcuts").isValid()) {
        QStringList defaults;
        for (const auto &s : action->shortcuts())
            defaults.append(s.toString(QKeySequence::PortableText));
        action->setProperty("myedDefaultShortcuts", defaults);
    }
    addAction(action);
    commandCatalog.append(entry);
    connect(action, &QAction::triggered, this, [this] {
        QTimer::singleShot(0, this, [this] {
            refreshCommandStates();
        });
    });
}
void Window::refreshCommandStates() {
    // Only these legacy menus contain context-state callbacks. Do not execute the
    // dynamic syntax/favorites menu builders: they replace their QAction objects.
    for (const auto &menu : commandStateMenus)
        if (menu)
            QMetaObject::invokeMethod(menu, "aboutToShow", Qt::DirectConnection);
    for (const auto &e : commandCatalog) {
        if (!e.action)
            continue;
        QSignalBlocker block(e.action);
        if(e.title=="Large File Mode"){e.action->setEnabled(current());e.action->setChecked(current()&&current()->source->property("largeFileMode").toBool());}
        if (e.title == "Undo")
            e.action->setEnabled(current() && current()->source->hasUndo());
        if (e.title == "Redo")
            e.action->setEnabled(current() && current()->source->hasRedo());
        if (e.title == "Debug Panel") {
            e.action->setCheckable(true);
            e.action->setChecked(debugDock && debugDock->isVisible());
        }
        if (e.title == "Open Test Explorer") {
            bool on = false;
            for (auto *d : findChildren<QDockWidget *>())
                if (d->property("myedTestRoot").toString() == activeRoot && !activeRoot.isEmpty())
                    on |= d->isVisible();
            e.action->setCheckable(true);
            e.action->setChecked(on);
        }
        if (e.title == "Full Screen") {
            e.action->setCheckable(true);
            e.action->setChecked(isFullScreen());
        }
        if (e.title == "Source" || e.title == "Document Preview" || e.title == "Source + Preview") {
            e.action->setCheckable(true);
            e.action->setEnabled(current() && (e.title == "Source" || current()->canPreview()));
            const bool src = current() && !current()->source->isHidden(),
                       preview = current() && !current()->preview->isHidden();
            e.action->setChecked(e.title == "Source"             ? src && !preview
                                 : e.title == "Document Preview" ? !src && preview
                                                                 : src && preview);
        }
    }
}
void Window::refineUserExperience() {
    const auto roots = menuBar()->actions();
    const auto collect = [&](auto &&self, QMenu *menu, const QString &prefix) -> void {
        if (prefix == "File" || prefix == "View" || prefix == "Tools")
            commandStateMenus.append(menu);
        for (auto *action : menu->actions()) {
            if (action->isSeparator())
                continue;
            const auto name = cleanCommandText(action->text());
            if (name.isEmpty())
                continue;
            const auto key = prefix + " / " + name;
            if (action->menu())
                self(self, action->menu(), key);
            else
                registerCommand(action, key);
        }
    };
    for (auto *root : roots)
        if (root->menu())
            collect(collect, root->menu(), cleanCommandText(root->text()));
    const auto create = [&](const QString &title, const QString &category, auto callback) {
        auto *a = new QAction(title, this);
        connect(a, &QAction::triggered, this, callback);
        registerCommand(a, category + " / " + title, category);
        return a;
    };
    auto *center = create(tr("Command Center…"), "Tools", [this] {
        commandCenter();
    });
    center->setShortcut(QKeySequence("Ctrl+Alt+K"));
    center->setProperty("myedDefaultShortcuts", QStringList{"Ctrl+Alt+K"});
    create(tr("Menus and Toolbar…"), "Settings", [this] {
        menuEditor();
    })->setObjectName("MenuEditor");
    create(tr("Panels…"), "View", [this] {
        panelSwitcher();
    });
    create(tr("Language Mode…"), "Code", [this] {
        languagePicker();
    });
    create(tr("Detect Language from File Name"), "Code", [this] {
        if (current())
            selectSyntax(Document::detect(current()->path));
    });
    create(tr("Import Syntax Definition…"), "Code", [this] {
        importSyntax();
    });
    create(tr("GitHub Connection…"), "Git", [this] {
        githubConnection();
    });
    create(tr("Repository Connection…"), "Git", [this] {
        repositoryConnection();
    });
    create(tr("Edit .gitignore…"), "Git", [this] {
        editGitIgnore();
    });
    for (const auto &op :
         QStringList{"Commit Staged",    "File History",   "Blame Current Line",   "List Branches",
                     "List Stashes",     "List Worktrees", "Stage Selected Files", "Unstage Selected Files",
                     "Stage Hunk",       "Unstage Hunk",   "Discard Hunk",         "Compare Two Refs",
                     "Resolve Conflict", "Create Branch",  "Switch Branch",        "Create Stash",
                     "Apply Stash",      "Drop Stash",     "Add Worktree",         "Remove Worktree",
                     "Ignore Reason"})
        create(op + "…", "Git", [this, op] {
            showGit(op);
        });
    create(tr("Workspace Favorites…"), "Workspace", [this] {
        const auto list = QSettings().value("explorer/favorites").toStringList();
        bool ok;
        const auto path =
            QInputDialog::getItem(this, tr("Workspace Favorites"), tr("Open favorite"), list, 0, false, &ok);
        if (!ok || path.isEmpty())
            return;
        if (QFileInfo(path).isDir()) {
            model.setRootPath(path);
            tree.setRootIndex(model.index(path));
        } else
            openFile(path);
    });
    create(tr("Remove Workspace Favorite…"), "Workspace", [this] {
        auto list = QSettings().value("explorer/favorites").toStringList();
        bool ok;
        const auto path =
            QInputDialog::getItem(this, tr("Remove Workspace Favorite"), tr("Path"), list, 0, false, &ok);
        if (ok) {
            list.removeAll(path);
            QSettings().setValue("explorer/favorites", list);
        }
    });
    addStabilityCommands();
    // Preserve older customized shortcut keys even when the command has moved.
    QSettings settings;
    auto overrides = settings.value("keyboard/shortcuts").toMap();
    for (const auto &entry : commandCatalog)
        if (!overrides.contains(entry.legacyKey))
            for (const auto &alias : entry.aliases)
                if (overrides.contains(alias)) {
                    overrides.insert(entry.legacyKey, overrides.value(alias));
                    break;
                }
    settings.setValue("keyboard/shortcuts", overrides);
    for (const auto &key : QStringList{"commands/recent", "commands/pinned"}) {
        auto list = settings.value(key).toStringList();
        for (auto &label : list)
            for (const auto &e : commandCatalog)
                if (e.aliases.contains(label) || e.legacyKey == label) {
                    label = e.category + " / " + e.title;
                    break;
                }
        list.removeDuplicates();
        settings.setValue(key, list);
    }

    commandStateTimer.setSingleShot(true);
    commandStateTimer.setInterval(0);
    connect(&commandStateTimer, &QTimer::timeout, this, [this] {
        refreshCommandStates();
    });
    catalogReady = true;
    rebuildCommandMenus();
    refreshCommandStates();
}
void Window::rebuildCommandMenus() {
    menuBar()->clear();
    for (auto *old : findChildren<QMenu *>("RefinedMenu", Qt::FindDirectChildrenOnly))
        old->deleteLater();
    const auto custom = Stability::safeMode()?QVariantMap():QSettings().value("ui/commandLayout").toMap();
    const QMap<QString, QStringList> defaults{
        {"File",
         {"New", "New Window", "Open File…", "Save", "Save As…", "Save All", "Close Tab", "Close All Tabs",
          "Quit"}},
        {"Edit",
         {"Undo", "Redo", "Cut", "Copy", "Paste", "Find…", "Find next", "Find previous",
          "Find / Replace in Workspace…"}},
        {"Selection",
         {"Select All", "Deselect", "Select Next Occurrence", "Skip to Next Occurrence", "Add Cursor Above",
          "Add Cursor Below", "Split Selection into Cursors", "Join Lines", "Uppercase", "Lowercase"}},
        {"View",
         {"Panels…", "Source", "Document Preview", "Source + Preview", "Side by side", "Above and below",
          "Close split", "Wrap Long Lines", "Code Minimap", "Show Whitespace", "Full Screen",
          "Maximize Active Editor Temporarily", "Show Menu Bar", "Editor Toolbar"}},
        {"Go", {"Quick Open…", "Go to Line…", "Go to Definition", "Go to Declaration", "Find References"}},
        {"Code",
         {"Language Mode…", "Rename Symbol…", "Signature Help", "Running Language Servers…",
          "Completion Settings by Language…", "Configure language server command…", "Restart language server", "Open Language Server Log"}},
        {"Workspace",
         {"Open Folder…", "Open Project…", "Open Workspace…", "Create Project…", "Create Workspace…",
          "Save Workspace", "Workspace Favorites…", "Indexing Progress / Pause / Resume", "Close Folder",
          "Close Project", "Close Workspace"}},
        {"Run",
         {"Run", "Build", "Configure Run…", "Configure Build…", "Open Test Explorer", "Launch Debug Session",
          "Configure Project Debug Adapter…", "Debug Panel", "Stop Task Graph"}},
        {"Git",
         {"Project Status…", "Commit Staged…", "File History…", "List Branches…", "List Stashes…",
          "List Worktrees…", "Edit .gitignore…", "Repository Connection…", "GitHub Connection…"}},
        {"Terminal",
         {"Open Terminal", "Close Terminal", "Open Task Console", "Stop Task Command",
          "Open in Windows Terminal"}},
        {"Tools",
         {"Command Palette…", "Command Center…", "Compare with Last Saved", "Regular Expression Playground…",
          "CSV Table Preview / Edit…"}},
        {"Settings",
         {"Settings Center — Search / Profiles…", "Preferences…", "Keyboard Shortcuts…", "Menus and Toolbar…",
          "Live Theme and Syntax Colors…", "Current Language Appearance…"}},
        {"Help", {"About MyEd…", "Stability and Performance…", "Updates…", "Diagnostics…"}}};
    for (const auto &entry : commandCatalog)
        if (entry.action) {
            entry.action->setProperty("uxDefaultVisible",
                                      defaults.value(entry.category).contains(entry.title));
            entry.action->setProperty("uxDefaultOrder", defaults.value(entry.category).indexOf(entry.title));
            entry.action->setProperty("uxDefaultToolbar",
                                      QStringList{"New", "Open File…", "Save", "Undo", "Redo",
                                                  "Command Palette…", "Panels…", "Project Status…"}
                                          .contains(entry.title));
        }
    auto *toolbar = findChild<QToolBar *>("PanelShortcuts");
    QAction *searchWidget = nullptr;
    if (toolbar) {
        for (auto *a : toolbar->actions())
            if (auto *widget = qobject_cast<QWidgetAction *>(a);
                widget && qobject_cast<QLineEdit *>(widget->defaultWidget()))
                searchWidget = a;
        toolbar->clear();
    }
    for (const auto &category : commandMenuNames()) {
        const QMap<QString, QString> labels{{"File", "&File"},
                                            {"Edit", "&Edit"},
                                            {"Selection", "&Selection"},
                                            {"View", "&View"},
                                            {"Go", "&Go"},
                                            {"Code", "&Code"},
                                            {"Workspace", "&Workspace"},
                                            {"Run", "&Run"},
                                            {"Git", "G&it"},
                                            {"Terminal", "&Terminal"},
                                            {"Tools", "T&ools"},
                                            {"Settings", "Setti&ngs"},
                                            {"Help", "&Help"}};
        auto *menu = new QMenu(labels.value(category, category), this);
        menu->setObjectName("RefinedMenu");
        menuBar()->addMenu(menu);
        QList<QPair<int, QAction *>> actions;
        for (const auto &entry : commandCatalog) {
            if (!entry.action)
                continue;
            const auto config = custom.value(entry.id).toMap();
            const auto target = config.value("menu", entry.category).toString();
            if (target != category)
                continue;
            const auto picks = defaults.value(category);
            const bool enabled = config.value("visible", picks.contains(entry.title)).toBool();
            if (!enabled)
                continue;
            const int order =
                config.value("order", picks.contains(entry.title) ? picks.indexOf(entry.title) : 999).toInt();
            actions.append({order, entry.action});
        }
        std::stable_sort(actions.begin(), actions.end(), [](const auto &a, const auto &b) {
            return a.first < b.first;
        });
        int count = 0;
        for (const auto &item : actions) {
            if (count++ >= 16)
                break;
            menu->addAction(item.second);
        }
        menu->addSeparator();
        menu->addAction(tr("All %1 Commands…").arg(category), this, [this, category] {
            commandCenter(category);
        });
        connect(menu, &QMenu::aboutToShow, this, [this] {
            refreshCommandStates();
        });
    }
    if (toolbar) {
        const QStringList primary{"New",  "Open File…",       "Save",    "Undo",
                                  "Redo", "Command Palette…", "Panels…", "Project Status…"};
        for (const auto &entry : commandCatalog) {
            if (!entry.action)
                continue;
            const auto cfg = custom.value(entry.id).toMap();
            if (!cfg.value("toolbar", primary.contains(entry.title)).toBool())
                continue;
            ToolGlyph glyph = entry.title == "New"                ? ToolGlyph::New
                              : entry.title == "Open File…"       ? ToolGlyph::Open
                              : entry.title == "Save"             ? ToolGlyph::Save
                              : entry.title == "Undo"             ? ToolGlyph::Undo
                              : entry.title == "Redo"             ? ToolGlyph::Redo
                              : entry.title == "Command Palette…" ? ToolGlyph::Search
                                                                  : ToolGlyph::Tree;
            entry.action->setIcon(toolbarIcon(glyph, palette().color(QPalette::WindowText)));
            toolbar->addAction(entry.action);
            if (!entry.action->property("uxTintTracked").toBool()) {
                entry.action->setProperty("uxTintTracked", true);
                connect(qApp, &QApplication::paletteChanged, entry.action,
                        [action = entry.action, glyph](const QPalette &p) {
                            if (action)
                                action->setIcon(toolbarIcon(glyph, p.color(QPalette::WindowText)));
                        });
            }
        }
        if (searchWidget) {
            auto *spacer = toolbar->findChild<QWidget *>("GlobalSearchSpacer");
            if (!spacer) { spacer = new QWidget(toolbar); spacer->setObjectName("GlobalSearchSpacer"); }
            spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
            toolbar->addWidget(spacer);
            toolbar->addAction(searchWidget);
        }
    }
}
void Window::commandCenter(const QString &initialCategory) {
    refreshCommandStates();
    if (auto *existing = findChild<QDialog *>("CommandCenter")) {
        if (auto *categories = existing->findChild<QComboBox *>("CommandCategory"))
            categories->setCurrentIndex(qMax(0, categories->findData(initialCategory)));
        if (auto *search = existing->findChild<QLineEdit *>("CommandSearch"))
            search->clear();
        existing->show();
        existing->raise();
        return;
    }
    auto *dialog = new QDialog(this);
    dialog->setObjectName("CommandCenter");
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("Command Center"));
    dialog->resize(1000, 650);
    auto *layout = new QVBoxLayout(dialog);
    auto *filter = new QLineEdit(dialog);
    filter->setObjectName("CommandSearch");
    filter->setPlaceholderText(tr("Search every feature by name, category, old menu path or shortcut…"));
    layout->addWidget(filter);
    auto *category = new QComboBox(dialog);
    category->setObjectName("CommandCategory");
    category->addItem(tr("All categories"), QString());
    for (const auto &name : commandMenuNames())
        category->addItem(name, name);
    category->setCurrentIndex(qMax(0, category->findData(initialCategory)));
    layout->addWidget(category);
    auto *rows = new QTreeWidget(dialog);
    rows->setHeaderLabels({tr("Command"), tr("Category"), tr("Shortcut"), tr("State")});
    rows->setRootIsDecorated(false);
    rows->setColumnWidth(0, 370);
    layout->addWidget(rows);
    auto *detail = new QLabel(dialog);
    detail->setWordWrap(true);
    layout->addWidget(detail);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    auto *run = buttons->addButton(tr("Run / Toggle"), QDialogButtonBox::ActionRole);
    auto *pin = buttons->addButton(tr("Pin / Unpin"), QDialogButtonBox::ActionRole);
    auto *edit = buttons->addButton(tr("Customize Menus…"), QDialogButtonBox::ActionRole);
    layout->addWidget(buttons);
    const auto refresh = [this, filter, category, rows] {
        const auto selected =
            rows->currentItem() ? rows->currentItem()->data(0, Qt::UserRole).toString() : QString();
        rows->clear();
        for (const auto &entry : commandCatalog) {
            if (!entry.action || (!category->currentData().toString().isEmpty() &&
                                  entry.category != category->currentData().toString()))
                continue;
            const auto search = entry.title + " " + entry.category + " " + entry.legacyKey + " " +
                                entry.action->shortcut().toString();
            if (!search.contains(filter->text(), Qt::CaseInsensitive))
                continue;
            auto *row = new QTreeWidgetItem(
                rows, {entry.title, entry.category, entry.action->shortcut().toString(),
                       entry.action->isCheckable()
                           ? (entry.action->isChecked() ? QObject::tr("On") : QObject::tr("Off"))
                       : entry.action->isEnabled() ? QObject::tr("Available")
                                                   : QObject::tr("Unavailable")});
            row->setData(0, Qt::UserRole, entry.id);
            if (entry.id == selected)
                rows->setCurrentItem(row);
        }
        if (!rows->currentItem() && rows->topLevelItemCount())
            rows->setCurrentItem(rows->topLevelItem(0));
    };
    connect(filter, &QLineEdit::textChanged, dialog, refresh);
    connect(category, &QComboBox::currentIndexChanged, dialog, refresh);
    const auto selected = [this, rows]() -> QAction * {
        if (!rows->currentItem())
            return nullptr;
        const auto id = rows->currentItem()->data(0, Qt::UserRole).toString();
        for (const auto &entry : commandCatalog)
            if (entry.id == id)
                return entry.action;
        return nullptr;
    };
    connect(rows, &QTreeWidget::currentItemChanged, dialog, [selected, detail, run] {
        auto *action = selected();
        run->setEnabled(action && action->isEnabled());
        detail->setText(!action               ? QString()
                        : action->isEnabled() ? action->toolTip()
                        : action->statusTip().isEmpty()
                            ? QObject::tr("Unavailable for the current file or workspace. Select a "
                                          "compatible document or open a project.")
                            : action->statusTip());
    });
    const auto execute = [this, owner = QPointer<QDialog>(dialog), selected, refresh] {
        QPointer<QAction> a = selected();
        if (!a || !a->isEnabled())
            return;
        a->trigger();
        if (owner && owner->isVisible()) {
            refreshCommandStates();
            refresh();
        }
    };
    connect(run, &QPushButton::clicked, dialog, execute);
    connect(rows, &QTreeWidget::itemActivated, dialog, [execute] {
        execute();
    });
    connect(pin, &QPushButton::clicked, dialog, [this, selected] {
        auto *a = selected();
        if (!a)
            return;
        auto list = QSettings().value("commands/pinned").toStringList();
        QString label;
        for (const auto &e : commandCatalog)
            if (e.action == a) {
                label = e.category + " / " + e.title;
                break;
            }
        if (label.isEmpty())
            return;
        if (!list.removeOne(label))
            list.append(label);
        QSettings().setValue("commands/pinned", list);
    });
    connect(edit, &QPushButton::clicked, dialog, [this] {
        menuEditor();
    });
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::close);
    refresh();
    dialog->show();
    filter->setFocus();
}
void Window::menuEditor() {
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Menus and Toolbar"));
    dialog.resize(1000, 650);
    QVBoxLayout layout(&dialog);
    QLabel intro(tr("Choose the commands shown in each flat menu and toolbar. All commands remain "
                    "searchable. Each menu shows up to 16 commands; the rest remain in Command Center."));
    intro.setWordWrap(true);
    layout.addWidget(&intro);
    QLineEdit search;
    search.setPlaceholderText(tr("Find a command to place or remove…"));
    layout.addWidget(&search);
    QTreeWidget rows;
    rows.setHeaderLabels({tr("Command"), tr("Menu"), tr("Show"), tr("Order"), tr("Toolbar")});
    rows.setRootIsDecorated(false);
    rows.setColumnWidth(0, 370);
    layout.addWidget(&rows);
    auto draft = QSettings().value("ui/commandLayout").toMap();
    QComboBox target;
    target.addItems(commandMenuNames());
    QSpinBox order;
    order.setRange(0, 999);
    QCheckBox visible(tr("Show in menu")), toolbar(tr("Show in toolbar"));
    QFormLayout form;
    form.addRow(tr("Menu"), &target);
    form.addRow(tr("Order"), &order);
    form.addRow(&visible);
    form.addRow(&toolbar);
    layout.addLayout(&form);
    QPushButton assign(tr("Apply to Selected")), reset(tr("Restore Default Layout"));
    layout.addWidget(&assign);
    layout.addWidget(&reset);
    const auto refresh = [&] {
        rows.clear();
        for (const auto &entry : commandCatalog) {
            if (!entry.action ||
                !(entry.title + " " + entry.legacyKey).contains(search.text(), Qt::CaseInsensitive))
                continue;
            const auto cfg = draft.value(entry.id).toMap();
            auto *row = new QTreeWidgetItem(
                &rows, {entry.title, cfg.value("menu", entry.category).toString(),
                        cfg.contains("visible")
                            ? (cfg.value("visible").toBool() ? tr("Yes") : tr("No"))
                            : (entry.action->property("uxDefaultVisible").toBool() ? tr("Yes") : tr("No")),
                        cfg.value("order", entry.action->property("uxDefaultOrder")).toString(),
                        cfg.contains("toolbar")
                            ? (cfg.value("toolbar").toBool() ? tr("Yes") : tr("No"))
                            : (entry.action->property("uxDefaultToolbar").toBool() ? tr("Yes") : tr("No"))});
            row->setData(0, Qt::UserRole, entry.id);
        }
    };
    connect(&search, &QLineEdit::textChanged, &dialog, refresh);
    connect(&rows, &QTreeWidget::currentItemChanged, &dialog, [&](QTreeWidgetItem *row) {
        if (!row)
            return;
        const auto cfg = draft.value(row->data(0, Qt::UserRole).toString()).toMap();
        target.setCurrentText(row->text(1));
        order.setValue(row->text(3).toInt() < 0 ? 999 : row->text(3).toInt());
        visible.setChecked(cfg.value("visible", row->text(2) == tr("Yes")).toBool());
        toolbar.setChecked(cfg.value("toolbar", row->text(4) == tr("Yes")).toBool());
    });
    connect(&assign, &QPushButton::clicked, &dialog, [&] {
        if (!rows.currentItem())
            return;
        draft[rows.currentItem()->data(0, Qt::UserRole).toString()] =
            QVariantMap{{"menu", target.currentText()},
                        {"order", order.value()},
                        {"visible", visible.isChecked()},
                        {"toolbar", toolbar.isChecked()}};
        refresh();
    });
    connect(&reset, &QPushButton::clicked, &dialog, [&] {
        draft.clear();
        refresh();
    });
    QDialogButtonBox buttons(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    layout.addWidget(&buttons);
    connect(&buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    refresh();
    if (dialog.exec() != QDialog::Accepted)
        return;
    QSettings().setValue("ui/commandLayout", draft);
    rebuildCommandMenus();
    configureShortcuts(false);
}
namespace {
class PanelPickerPopup final : public QDialog {
  public:
    explicit PanelPickerPopup(QWidget *p) : QDialog(p, Qt::Popup) {}

  protected:
    void hideEvent(QHideEvent *event) override {
        QDialog::hideEvent(event);
        deleteLater();
    }
};
} // namespace
void Window::panelSwitcher() {
    auto *popup = new PanelPickerPopup(this);
    popup->setObjectName("PanelPicker");
    popup->setWindowTitle(tr("Panels"));
    popup->resize(420, 420);
    auto *layout = new QVBoxLayout(popup);
    auto *filter = new QLineEdit(popup);
    filter->setPlaceholderText(tr("Find a panel…"));
    layout->addWidget(filter);
    auto *rows = new QListWidget(popup);
    layout->addWidget(rows);
    auto panels = std::make_shared<QHash<QListWidgetItem *, QPointer<QDockWidget>>>();
    for (auto *panel : findChildren<QDockWidget *>()) {
        auto *item = new QListWidgetItem(panel->windowTitle(), rows);
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(panel->isVisible() ? Qt::Checked : Qt::Unchecked);
        panels->insert(item, panel);
        connect(panel, &QDockWidget::visibilityChanged, popup, [rows, item](bool on) {
            QSignalBlocker block(rows);
            item->setCheckState(on ? Qt::Checked : Qt::Unchecked);
        });
        connect(panel, &QObject::destroyed, popup, [rows, item] {
            QSignalBlocker block(rows);
            item->setFlags(Qt::NoItemFlags);
            item->setCheckState(Qt::Unchecked);
        });
    }
    connect(rows, &QListWidget::itemChanged, popup, [panels](QListWidgetItem *item) {
        auto panel = panels->value(item);
        if (!panel)
            return;
        const bool wanted = item->checkState() == Qt::Checked;
        if (panel->isVisible() != wanted)
            panel->toggleViewAction()->trigger();
    });
    connect(filter, &QLineEdit::textChanged, popup, [rows](const QString &text) {
        for (int i = 0; i < rows->count(); ++i)
            rows->item(i)->setHidden(!rows->item(i)->text().contains(text, Qt::CaseInsensitive));
    });
    popup->move(mapToGlobal(QPoint(width() / 2 - 210, menuBar()->height() + 20)));
    popup->show();
    filter->setFocus();
}
void Window::languagePicker() {
    QStringList names{"Text", "Git Ignore", "Markdown", "JSON", "XML", "C/C++", "Python", "Perl", "PHP"};
    for (const auto &d : additionalBuiltInSyntax())
        names.append(d.name);
    names.append(syntaxDefinitions().keys());
    names.removeDuplicates();
    names.sort();
    bool ok;
    const auto language =
        QInputDialog::getItem(this, tr("Language Mode"), tr("Type to find a language"), names,
                              current() ? qMax(0, names.indexOf(current()->language)) : 0, true, &ok);
    if (ok && names.contains(language))
        selectSyntax(language);
}
