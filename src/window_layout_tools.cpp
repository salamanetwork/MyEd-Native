#include "window.hpp"
#include <QMenu>
#include <QMenuBar>
#include <QToolBar>
#include <QTabBar>
#include <QInputDialog>
#include <QLineEdit>
#include <QColorDialog>
#include <QMessageBox>
#include <QScreen>
#include <QCryptographicHash>
#include <QShortcut>
#include <QStatusBar>

QList<QPointer<Window>> &Window::windowRegistry() {
    static QList<QPointer<Window>> values;
    values.removeIf([](const QPointer<Window> &window) { return !window; });
    return values;
}
QString Window::displayProfileKey() const {
    QStringList screens;
    for (auto *screen : QGuiApplication::screens()) {
        const auto rect = screen->geometry();
        screens.append(screen->name() + QString(":%1,%2,%3,%4@%5").arg(rect.x()).arg(rect.y()).arg(rect.width()).arg(rect.height()).arg(screen->devicePixelRatio()));
    }
    screens.sort();
    return "displayLayouts/" + QString::fromLatin1(QCryptographicHash::hash(screens.join('|').toUtf8(), QCryptographicHash::Sha256).toHex());
}
void Window::applyTabGroup(const QString &group) {
    activeTabGroup = group;
    for (int i = 0; i < tabs.count(); ++i) {
        auto *doc = static_cast<Document *>(tabs.widget(i));
        tabs.setTabVisible(i, group == "*" || doc->property("tabGroup").toString() == group);
        const auto color = doc->property("tabGroupColor").value<QColor>();
        tabs.tabBar()->setTabTextColor(i, color.isValid() ? color : palette().color(QPalette::Text));
    }
}
bool Window::transferTab(Document *doc, Window *target) {
    if (!doc || target == this) return false;
    if (!target) {
        target = new Window; target->setAttribute(Qt::WA_DeleteOnClose);
        if (!activeRoot.isEmpty()) { target->standaloneFolder = activeRoot; target->updateContext(); }
        target->show();
    }
    for (int i = 0; i < target->tabs.count(); ++i) if (!doc->path.isEmpty() && static_cast<Document *>(target->tabs.widget(i))->path == doc->path) {
        problem(tr("The destination window already has this file open.")); return false;
    }
    const auto cursor = doc->source->textCursor();
    const int scroll = doc->source->verticalScrollBar()->value();
    const auto split = doc->codeSplitState();
    target->addDocument(doc->path, doc->source->toPlainText());
    auto *copy = target->current(); copy->adoptState(*doc);
    for (const auto *name : {"scratch", "tabGroup", "tabGroupColor", "myedPinnedTab", "suggestedFilename"}) copy->setProperty(name, doc->property(name));
    copy->recoveryPath = doc->recoveryPath; doc->recoveryPath.clear();
    auto movedCursor = copy->source->textCursor(); movedCursor.setPosition(cursor.anchor()); movedCursor.setPosition(cursor.position(), QTextCursor::KeepAnchor);
    copy->source->setTextCursor(movedCursor); copy->source->verticalScrollBar()->setValue(scroll);
    copy->restoreCodeSplit(split); target->label(copy); target->applyTabGroup("*");
    closeTab(tabs.indexOf(doc), false);
    target->show(); target->raise(); target->activateWindow();
    return true;
}
void Window::toggleFocusEditor(bool enabled) {
    if (enabled == editorMaximized) return;
    if (enabled) {
        focusLayout = saveState(1); focusedDocument = current();
        focusPanels.clear();
        for (auto *panel : findChildren<QDockWidget *>()) { focusPanels.insert(panel, panel->isVisible()); panel->hide(); }
        if (focusedDocument) focusedDocument->focusSinglePane(true);
    } else {
        if (focusedDocument) focusedDocument->focusSinglePane(false);
        restoreState(focusLayout, 1);
        for (auto i = focusPanels.cbegin(); i != focusPanels.cend(); ++i) i.key()->setVisible(i.value());
        focusedDocument.clear();
    }
    editorMaximized = enabled;
}
void Window::togglePresentation(bool enabled) {
    if (enabled == presentationMode) return;
    if (enabled) {
        presentationLayout = saveState(1); presentationMenu = menuBar()->isVisible();
        presentationToolbars.clear();
        for (auto *bar : findChildren<QToolBar *>()) { presentationToolbars.insert(bar, bar->isVisible()); bar->hide(); }
        presentationPanels.clear();
        for (auto *panel : findChildren<QDockWidget *>()) { presentationPanels.insert(panel, panel->isVisible()); panel->hide(); }
        menuBar()->hide();
        for (int i = 0; i < tabs.count(); ++i) {
            auto *doc = static_cast<Document *>(tabs.widget(i)); auto font = codeFont(); font.setPointSize(qMax(24, font.pointSize())); doc->source->applyFont(font); doc->syncViewFonts();
        }
    } else {
        restoreState(presentationLayout, 1); menuBar()->setVisible(presentationMenu);
        for (auto i = presentationPanels.cbegin(); i != presentationPanels.cend(); ++i) i.key()->setVisible(i.value());
        for (auto i = presentationToolbars.cbegin(); i != presentationToolbars.cend(); ++i) if (i.key()) i.key()->setVisible(i.value());
        for (int i = 0; i < tabs.count(); ++i) { auto *doc = static_cast<Document *>(tabs.widget(i)); doc->source->applyFont(codeFont()); doc->syncViewFonts(); }
    }
    presentationMode = enabled;
}
void Window::addLayoutTools(QMenu *file, QMenu *view) {
    windowRegistry().append(this);
    file->addAction(tr("New Window"), QKeySequence("Ctrl+Shift+N"), this, [] {
        auto *window = new Window; window->setAttribute(Qt::WA_DeleteOnClose); window->show();
    });
    file->addAction(tr("Move Current Tab to New Window"), this, [this] { transferTab(current(), nullptr); });
    file->addAction(tr("Move Current Tab to Another Window…"), this, [this] {
        QList<Window *> windows; QStringList names;
        for (auto window : windowRegistry()) if (window && window != this) { windows.append(window); names.append(QString::number(windows.size()) + " · " + window->windowTitle()); }
        if (windows.isEmpty()) { transferTab(current(), nullptr); return; }
        bool ok = false; const auto selected = QInputDialog::getItem(this, tr("Move Tab"), tr("Destination window"), names, 0, false, &ok);
        if (ok) transferTab(current(), windows.value(names.indexOf(selected)));
    });
    auto *groups = view->addMenu(tr("Tab Groups"));
    groups->addAction(tr("Create / Configure Group…"), this, [this] {
        bool ok = false;
        const auto name = QInputDialog::getText(this, tr("Tab Group"), tr("Group name"), QLineEdit::Normal, {}, &ok).trimmed();
        if (!ok || name.isEmpty() || name == "*") return;
        const auto color = QColorDialog::getColor(Qt::cyan, this, tr("Group Color"));
        if (!color.isValid()) return;
        QSettings settings; auto values = settings.value("tabs/groups").toMap(); values.insert(name, color); settings.setValue("tabs/groups", values);
        if (current()) { current()->setProperty("tabGroup", name); current()->setProperty("tabGroupColor", color); }
        applyTabGroup(name);
    });
    groups->addAction(tr("Show Group…"), this, [this] {
        auto names = QSettings().value("tabs/groups").toMap().keys(); names.prepend(tr("All Tabs"));
        bool ok = false; const auto name = QInputDialog::getItem(this, tr("Show Tab Group"), tr("Group"), names, 0, false, &ok);
        if (ok) applyTabGroup(name == tr("All Tabs") ? "*" : name);
    });
    groups->addAction(tr("Move Current Tab to Group…"), this, [this] {
        if (!current()) return;
        const auto values = QSettings().value("tabs/groups").toMap();
        auto names = values.keys(); names.prepend(tr("Ungrouped"));
        bool ok = false; const auto name = QInputDialog::getItem(this, tr("Move Tab to Group"), tr("Group"), names, 0, false, &ok);
        if (!ok) return;
        current()->setProperty("tabGroup", name == tr("Ungrouped") ? QString() : name);
        current()->setProperty("tabGroupColor", values.value(name)); applyTabGroup(activeTabGroup);
    });
    auto *scroll = view->addAction(tr("Synchronize Split Scrolling")); scroll->setCheckable(true);
    scroll->setChecked(QSettings().value("editor/syncScroll", false).toBool());
    connect(scroll, &QAction::toggled, this, [this](bool enabled) {
        QSettings().setValue("editor/syncScroll", enabled);
        for (int i = 0; i < tabs.count(); ++i) static_cast<Document *>(tabs.widget(i))->setSynchronizedScrolling(enabled);
    });
    auto *reading = view->addAction(tr("Comfortable Reading Width")); reading->setCheckable(true);
    reading->setChecked(QSettings().value("editor/readingMode", false).toBool());
    connect(reading, &QAction::toggled, this, [this](bool enabled) {
        QSettings().setValue("editor/readingMode", enabled);
        for (int i = 0; i < tabs.count(); ++i) static_cast<Document *>(tabs.widget(i))->source->setReadingMode(enabled);
    });
    view->addAction(tr("Configure Reading Width…"), this, [this] {
        bool ok = false; const int width = QInputDialog::getInt(this, tr("Reading Width"), tr("Columns"), QSettings().value("editor/readingColumns", 90).toInt(), 40, 160, 1, &ok);
        if (ok) { QSettings().setValue("editor/readingColumns", width); for (int i = 0; i < tabs.count(); ++i) static_cast<Document *>(tabs.widget(i))->source->applyIndentSettings(); }
    });
    auto *presentation = view->addAction(tr("Presentation Mode")); presentation->setCheckable(true); presentation->setShortcut(QKeySequence("Ctrl+Alt+P"));
    connect(presentation, &QAction::toggled, this, [this](bool enabled) { togglePresentation(enabled); });
    auto *maximize = view->addAction(tr("Maximize Active Editor Temporarily")); maximize->setCheckable(true); maximize->setShortcut(QKeySequence("Ctrl+Alt+M"));
    connect(maximize, &QAction::toggled, this, [this](bool enabled) { toggleFocusEditor(enabled); });
    auto *escape = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    connect(escape, &QShortcut::activated, this, [this, presentation, maximize] {
        if (presentation->isChecked()) presentation->setChecked(false);
        else if (maximize->isChecked()) maximize->setChecked(false);
    });
    escape->setEnabled(false);
    connect(presentation, &QAction::toggled, escape, [=](bool) { escape->setEnabled(presentation->isChecked() || maximize->isChecked()); });
    connect(maximize, &QAction::toggled, escape, [=](bool) { escape->setEnabled(presentation->isChecked() || maximize->isChecked()); });
    auto *contrast = view->addAction(tr("High Contrast")); contrast->setCheckable(true); contrast->setChecked(QSettings().value("preferences/highContrast", false).toBool());
    connect(contrast, &QAction::toggled, this, [this](bool enabled) { QSettings().setValue("preferences/highContrast", enabled); applyAppearance(); });
    view->addAction(tr("Configure High Contrast Colors…"), this, [this] {
        const auto foreground = QColorDialog::getColor(QSettings().value("preferences/contrastText", QColor(Qt::white)).value<QColor>(), this, tr("High Contrast Text"));
        if (!foreground.isValid()) return;
        const auto background = QColorDialog::getColor(QSettings().value("preferences/contrastBase", QColor(Qt::black)).value<QColor>(), this, tr("High Contrast Background"));
        if (!background.isValid() || background == foreground) return;
        QSettings().setValue("preferences/contrastText", foreground); QSettings().setValue("preferences/contrastBase", background); applyAppearance();
    });
    auto *spotlight = view->addAction(tr("Caret Spotlight")); spotlight->setCheckable(true); spotlight->setChecked(QSettings().value("editor/caretSpotlight", false).toBool());
    connect(spotlight, &QAction::toggled, this, [this](bool enabled) {
        QSettings().setValue("editor/caretSpotlight", enabled); for (int i = 0; i < tabs.count(); ++i) static_cast<Document *>(tabs.widget(i))->source->applyIndentSettings();
    });
    view->addAction(tr("Configure Caret Width and Blinking…"), this, [this] {
        bool ok = false; const int width = QInputDialog::getInt(this, tr("Caret Width"), tr("Pixels"), QSettings().value("editor/caretWidth", 1).toInt(), 1, 8, 1, &ok);
        if (!ok) return;
        const int blink = QInputDialog::getInt(this, tr("Caret Blinking"), tr("Cycle in milliseconds. 0 disables blinking application-wide."), QSettings().value("editor/caretBlink", 1000).toInt(), 0, 3000, 100, &ok);
        if (!ok) return;
        QSettings().setValue("editor/caretWidth", width); QSettings().setValue("editor/caretBlink", blink); qApp->setCursorFlashTime(blink);
        for (int i = 0; i < tabs.count(); ++i) static_cast<Document *>(tabs.widget(i))->source->applyIndentSettings();
    });
}

bool Window::verifyWindowTools() {
    Window destination;
    addDocument({}, "baseline");
    auto *original = current(); original->source->moveCursor(QTextCursor::End); original->source->insertPlainText(" changed");
    original->setProperty("tabGroup", "Test Group");
    if (!transferTab(original, &destination)) return false;
    auto *copy = destination.current();
    if (!copy || !copy->isDirty() || copy->source->toPlainText() != "baseline changed" || copy->property("tabGroup").toString() != "Test Group") return false;
    copy->source->undo();
    if (copy->isDirty() || copy->source->toPlainText() != "baseline") return false;
    destination.togglePresentation(true); destination.togglePresentation(false);
    destination.toggleFocusEditor(true); destination.toggleFocusEditor(false);
    return !destination.presentationMode && !destination.editorMaximized;
}
