#include "window.hpp"
#include "version.hpp"
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>

int runSmokeTests(QApplication &app, Window &window);

static QIcon myEdIcon() {
    QIcon icon;
    for (int size : {16, 24, 32, 48, 64, 128, 256}) {
        QPixmap pixels(size, size);
        pixels.fill(Qt::transparent);
        QPainter paint(&pixels);
        paint.setRenderHint(QPainter::Antialiasing);
        paint.scale(size / 64.0, size / 64.0);
        paint.setPen(Qt::NoPen);
        paint.setBrush(QColor("#253c63"));
        paint.drawRoundedRect(QRectF(3, 3, 58, 58), 12, 12);
        QPainterPath page;
        page.moveTo(17, 11);
        page.lineTo(39, 11);
        page.lineTo(48, 20);
        page.lineTo(48, 53);
        page.lineTo(17, 53);
        page.closeSubpath();
        paint.setBrush(QColor("#eef5ff"));
        paint.drawPath(page);
        paint.setPen(QPen(QColor("#3165a6"), 3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        paint.drawPolyline(QPolygonF(QList<QPointF>{QPointF(27, 28), QPointF(22, 33), QPointF(27, 38)}));
        paint.drawPolyline(QPolygonF(QList<QPointF>{QPointF(38, 28), QPointF(43, 33), QPointF(38, 38)}));
        paint.drawLine(QPointF(35, 26), QPointF(30, 40));
        paint.end();
        icon.addPixmap(pixels);
    }
    return icon;
}

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("MyEd Native"));
    app.setApplicationVersion(QStringLiteral(MYED_VERSION));
    app.setWindowIcon(myEdIcon());
    app.setOrganizationName(QStringLiteral("MyEd"));
    QFontDatabase::addApplicationFont(QCoreApplication::applicationDirPath() + "/fonts/FiraCode-Medium.ttf");
    loadSyntaxDefinitions();
    Window window;
    if (app.arguments().contains(QStringLiteral("--smoke"))) return runSmokeTests(app, window);
    const bool earlyLayout = QSettings().value("startup/layoutBeforeShow", true).toBool();
    if (earlyLayout) window.restoreLayout();
    window.show();
    QTimer::singleShot(0, &window, [&window, earlyLayout] {
        if (!earlyLayout) window.restoreLayout();
        window.restoreSession();
    });
    return app.exec();
}
