#include "window.hpp"
#include <QAction>
#include <QComboBox>
#include <QDialog>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QSet>
#include <QTextBlock>
#include <cstdio>
bool Window::verifyRefinedUx(QApplication &app) {
    if (!catalogReady || commandCatalog.size() < 100)
        return false;
    QSet<QString> ids;
    QSet<QAction *> actions;
    QAction *selection = nullptr, *gitignore = nullptr, *preferences = nullptr;
    int preferenceCount = 0;
    for (const auto &e : commandCatalog) {
        if (!e.action)
            continue;
        if (ids.contains(e.id) || actions.contains(e.action))
            return false;
        ids.insert(e.id);
        actions.insert(e.action);
        if (e.title == "Uppercase")
            selection = e.action;
        if (e.title == "Edit .gitignore…")
            gitignore = e.action;
        if (e.title == "Preferences…") {
            ++preferenceCount;
            preferences = e.action;
        }
        if (!this->actions().contains(e.action))
            return false;
        if (e.title == "Command Center…") {
            if (e.action->shortcut() != QKeySequence("Ctrl+Alt+K") ||
                !e.action->property("myedDefaultShortcuts").toStringList().contains("Ctrl+Alt+K"))
                return false;
            for (const auto &other : commandCatalog)
                if (other.action && other.action != e.action &&
                    other.action->shortcuts().contains(e.action->shortcut()))
                    return false;
        }
        if (e.action->property("myedCommandKey").toString() != e.legacyKey)
            return false;
    }
    if (!selection || !gitignore || !preferences || preferenceCount != 1)
        return false;
    int maximum = 0;
    for (auto *top : menuBar()->actions()) {
        auto *menu = top->menu();
        if (!menu)
            return false;
        int count = 0;
        for (auto *a : menu->actions()) {
            if (a->menu())
                return false;
            if (!a->isSeparator())
                ++count;
        }
        maximum = qMax(maximum, count);
        if (count > 17)
            return false;
    }
    const auto oldLayout = QSettings().value("ui/commandLayout");
    const bool hadLayout = QSettings().contains("ui/commandLayout");
    auto layout = oldLayout.toMap();
    QString selectedId;
    for (const auto &e : commandCatalog)
        if (e.action == selection)
            selectedId = e.id;
    layout[selectedId] =
        QVariantMap{{"menu", "Selection"}, {"visible", true}, {"order", 0}, {"toolbar", true}};
    QSettings().setValue("ui/commandLayout", layout);
    rebuildCommandMenus();
    bool found = false;
    for (auto *top : menuBar()->actions())
        if (cleanCommandText(top->text()) == "Selection")
            found = top->menu()->actions().contains(selection);
    if (hadLayout)
        QSettings().setValue("ui/commandLayout", oldLayout);
    else
        QSettings().remove("ui/commandLayout");
    rebuildCommandMenus();
    configureShortcuts(false);
    if (!found)
        return false;
    if (Document::detect(".gitignore") != "Git Ignore")
        return false;
    // Reopening a category must update the existing modeless Command Center.
    commandCenter("Git");
    auto *center = findChild<QDialog *>("CommandCenter");
    if (!center || center->isModal())
        return false;
    auto *category = center->findChild<QComboBox *>("CommandCategory");
    auto *search = center->findChild<QLineEdit *>("CommandSearch");
    if (!category || !search || category->currentData().toString() != "Git")
        return false;
    search->setText("gitignore");
    commandCenter("Selection");
    if (category->currentData().toString() != "Selection" || !search->text().isEmpty())
        return false;
    center->close();
    // Panel chooser is a dismissible popup, and its checkbox toggles the native panel action.
    panelSwitcher();
    auto *picker = findChild<QDialog *>("PanelPicker");
    auto *panels = picker ? picker->findChild<QListWidget *>() : nullptr;
    if (!picker || !(picker->windowFlags() & Qt::Popup) || !panels || !panels->count())
        return false;
    auto *row = panels->item(0);
    const auto previous = row->checkState();
    row->setCheckState(previous == Qt::Checked ? Qt::Unchecked : Qt::Checked);
    if (row->checkState() == previous)
        return false;
    row->setCheckState(previous);
    QPointer<QDialog> guard = picker;
    picker->hide();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    if (guard)
        return false;
    QTextDocument text;
    Syntax syntax(&text);
    syntax.setLanguage("Git Ignore");
    text.setPlainText("# comment\n!keep.log\n\\#literal\n*.log\n");
    syntax.rehighlight();
    const auto comment = text.firstBlock().layout()->formats();
    if (comment.isEmpty() || comment.first().length != 9)
        return false;
    const auto escaped = text.findBlockByNumber(2).layout()->formats();
    for (const auto &f : escaped)
        if (f.length > 2)
            return false;
    app.processEvents();
    std::fprintf(stderr,
                 "UX catalog validated: %d commands, unique IDs/actions, flat menus max%d, menu remapping, "
                 "legacy shortcut keys and gitignore highlighting\n",
                 int(ids.size()), maximum);
    return true;
}
