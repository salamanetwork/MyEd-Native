#pragma once
#include <QApplication>
#include <QDockWidget>
#include <QPainter>
#include <QPointer>
#include <QSettings>
#include <QWidget>

// Focus changes can arrive while Qt is constructing a combo popup or destroying
// a widget. Never re-polish the widget tree from that signal. Repaint only.
class PanelTitleBar final : public QWidget {
  public:
    explicit PanelTitleBar(QDockWidget *owner) : QWidget(owner), owner(owner) {
        setObjectName("MyEdDockTitleBar");
        connect(
            qApp, &QApplication::focusChanged, this,
            [this] {
                update();
            },
            Qt::QueuedConnection);
    }

  protected:
    void paintEvent(QPaintEvent *event) override {
        QWidget::paintEvent(event);
        const QPointer<QWidget> focused(QApplication::focusWidget());
        if (!owner || !focused || !QSettings().value("editor/focusIndicator", true).toBool() ||
            (focused.data() != owner.data() && !owner->isAncestorOf(focused)))
            return;
        QPainter painter(this);
        painter.setPen(QPen(palette().color(QPalette::Highlight), 2));
        painter.drawLine(0, height() - 1, width(), height() - 1);
    }

  private:
    QPointer<QDockWidget> owner;
};
