#include "window.hpp"
#include <QAbstractItemView>
#include <QAction>
#include <QComboBox>
#include <QEnterEvent>
#include <QEventLoop>
#include <QLineEdit>
#include <QPointer>
#include <QSettings>
#include <QTemporaryDir>
#include <QToolButton>
#include <cstdio>

namespace {
class PanelStyleProbe : public QObject {
  public:
    int changes = 0;

  protected:
    bool eventFilter(QObject *, QEvent *event) override {
        if (event->type() == QEvent::StyleChange)
            ++changes;
        return false;
    }
};
void drainPanelEvents(QApplication &app) {
    QCoreApplication::sendPostedEvents(nullptr, QEvent::PolishRequest);
    app.processEvents(QEventLoop::AllEvents, 50);
}
} // namespace

bool Window::verifyPanelPopups(QApplication &app) {
    QTemporaryDir project;
    if (!project.isValid())
        return false;
    const auto previousRoot = activeRoot;
    QSettings settings;
    const bool hadIndicator = settings.contains("editor/focusIndicator");
    const auto previousIndicator = settings.value("editor/focusIndicator");
    activeRoot = project.path();
    QPointer<QDockWidget> testPanel;
    const auto fail = [](const char *stage) {
        std::fprintf(stderr, "Panel popup regression failed: %s\n", stage);
        return false;
    };
    const bool passed = [&] {
        if (!current())
            addDocument({}, "def sample():\n    pass\n");
        if (!current())
            return fail("editor");
        current()->markSaved();
        resize(1000, 700);
        show();
        activateWindow();
        QApplication::setActiveWindow(this);
        drainPanelEvents(app);
        auto *open = findChild<QAction *>("OpenTestExplorer");
        if (!open)
            return fail("menu command");
        open->trigger();
        drainPanelEvents(app);
        for (auto *panel : findChildren<QDockWidget *>())
            if (panel->property("myedTestRoot").toString() == activeRoot)
                testPanel = panel;
        if (!testPanel || !testPanel->isVisible())
            return fail("opening Test Explorer");
        auto *combo = testPanel->widget()->findChild<QComboBox *>();
        auto *rootEdit = testPanel->widget()->findChild<QLineEdit *>();
        if (!combo || !rootEdit)
            return fail("test controls");
        PanelStyleProbe probe;
        testPanel->installEventFilter(&probe);
        testPanel->widget()->installEventFilter(&probe);
        int focusChanges = 0;
        connect(&app, &QApplication::focusChanged, &probe, [&] {
            ++focusChanges;
        });
        for (bool indicators : {true, false}) {
            settings.setValue("editor/focusIndicator", indicators);
            drainPanelEvents(app);
            const int before = probe.changes;
            for (int i = 0; i < 12; ++i) {
                QApplication::setActiveWindow(this);
                current()->source->setFocus(Qt::OtherFocusReason);
                drainPanelEvents(app);
                combo->setFocus(Qt::OtherFocusReason);
                combo->showPopup();
                drainPanelEvents(app);
                if (!combo->view()->isVisible())
                    return fail("combo popup did not open");
                combo->view()->setFocus(Qt::OtherFocusReason);
                combo->setCurrentIndex(i % combo->count());
                drainPanelEvents(app);
                combo->hidePopup();
                rootEdit->setFocus(Qt::OtherFocusReason);
                drainPanelEvents(app);
            }
            if (probe.changes != before || !testPanel->styleSheet().isEmpty())
                return fail("focus re-polished the dock tree");
        }
        if (focusChanges < 2)
            return fail("focus path was not exercised");
        // Reopening the menu command toggles one instance; it must not allocate
        // another pane with another set of popup/focus callbacks.
        open->trigger();
        drainPanelEvents(app);
        if (testPanel->isVisible())
            return fail("toggle hide");
        open->trigger();
        drainPanelEvents(app);
        if (!testPanel->isVisible())
            return fail("toggle show");
        int count = 0;
        for (auto *panel : findChildren<QDockWidget *>())
            if (panel->property("myedTestRoot").toString() == activeRoot)
                ++count;
        if (count != 1)
            return fail("duplicate Test Explorer");
        testPanel->setFloating(true);
        testPanel->show();
        QApplication::setActiveWindow(testPanel);
        drainPanelEvents(app);
        combo->showPopup();
        drainPanelEvents(app);
        combo->hidePopup();
        testPanel->setFloating(false);
        addDockWidget(Qt::BottomDockWidgetArea, testPanel);
        drainPanelEvents(app);
        testPanel->close();
        drainPanelEvents(app);
        open->trigger();
        drainPanelEvents(app);
        if (!testPanel || !testPanel->isVisible())
            return fail("reopen after native close");
        auto *transient = dock("Transient lifecycle fixture", new QLineEdit, Qt::BottomDockWidgetArea);
        transient->show();
        drainPanelEvents(app);
        QPointer<QToolButton> rail;
        for (auto *tab : findChildren<QToolButton *>("MyEdPanelTab"))
            if (tab->text() == transient->windowTitle())
                rail = tab;
        if (!rail)
            return fail("transient rail missing");
        delete transient;
        if (rail) {
            QEnterEvent enter{QPointF(), QPointF(), QPointF()};
            QApplication::sendEvent(rail, &enter);
        }
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        drainPanelEvents(app);
        if (rail)
            return fail("orphaned rail after dock deletion");
        std::fprintf(stderr,
                     "Panel popup regression passed: 24 combo cycles, dock/float/reopen and rail teardown; "
                     "%d focus transitions\n",
                     focusChanges);
        return true;
    }();
    if (testPanel)
        delete testPanel;
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    activeRoot = previousRoot;
    if (hadIndicator)
        settings.setValue("editor/focusIndicator", previousIndicator);
    else
        settings.remove("editor/focusIndicator");
    return passed;
}
