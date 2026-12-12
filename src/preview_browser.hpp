#pragma once
#include "markdown_tools.hpp"
#include <QTextBrowser>
#include <QMenu>
#include <QContextMenuEvent>
#include <QGraphicsView>
#include <QGraphicsScene>
#include <QDialog>
#include <QVBoxLayout>
#include <QSlider>
#include <QLabel>
#include <QMouseEvent>
#include <functional>

class PreviewBrowser : public QTextBrowser {
public:
    explicit PreviewBrowser(QWidget *parent) : QTextBrowser(parent) {}
    std::function<void(int)> headingActivated;
protected:
    void mouseDoubleClickEvent(QMouseEvent *event) override {
        const auto cursor = cursorForPosition(event->position().toPoint());
        const auto line = cursor.blockFormat().property(MarkdownTools::SourceLineProperty);
        if (line.isValid() && headingActivated) { headingActivated(line.toInt()); event->accept(); return; }
        if (cursor.charFormat().isImageFormat()) { zoomImage(cursor.charFormat().toImageFormat().name()); event->accept(); return; }
        QTextBrowser::mouseDoubleClickEvent(event);
    }
    void contextMenuEvent(QContextMenuEvent *event) override {
        auto *menu = createStandardContextMenu();
        const auto cursor = cursorForPosition(event->pos());
        if (cursor.charFormat().isImageFormat()) {
            const auto name = cursor.charFormat().toImageFormat().name();
            menu->addAction(tr("Zoom Image…"), this, [this, name] { zoomImage(name); });
        }
        const auto line = cursor.blockFormat().property(MarkdownTools::SourceLineProperty);
        if (line.isValid() && headingActivated) menu->addAction(tr("Go to Heading in Source"), this, [this, line] { headingActivated(line.toInt()); });
        menu->exec(event->globalPos()); delete menu;
    }
private:
    void zoomImage(const QString &name) {
        const auto url = document()->baseUrl().resolved(QUrl(name));
        const auto resource = document()->resource(QTextDocument::ImageResource, url);
        auto image = resource.value<QImage>();
        if (image.isNull() && resource.canConvert<QPixmap>()) image = resource.value<QPixmap>().toImage();
        if (image.isNull() || qint64(image.width()) * image.height() > 16 * 1024 * 1024) return;
        auto *dialog = new QDialog(this); dialog->setAttribute(Qt::WA_DeleteOnClose); dialog->setWindowTitle(tr("Image Zoom")); dialog->resize(850, 600);
        auto *layout = new QVBoxLayout(dialog); auto *view = new QGraphicsView(dialog); auto *scene = new QGraphicsScene(view);
        scene->addPixmap(QPixmap::fromImage(image)); view->setScene(scene); layout->addWidget(view);
        auto *label = new QLabel("100%", dialog); layout->addWidget(label);
        auto *zoom = new QSlider(Qt::Horizontal, dialog); zoom->setRange(10, 800); zoom->setValue(100); layout->addWidget(zoom);
        connect(zoom, &QSlider::valueChanged, dialog, [view, label](int value) { view->setTransform(QTransform::fromScale(value / 100.0, value / 100.0)); label->setText(QString::number(value) + "%"); });
        dialog->show();
    }
};
