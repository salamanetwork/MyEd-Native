#pragma once
#include <QIcon>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>

// Line icons use the current application foreground, independent of the native widget style.
enum class ToolGlyph { New, Open, Save, Undo, Redo, Search, Compare, Settings, Tree, Warning, Terminal };

inline QIcon toolbarIcon(ToolGlyph glyph, const QColor &foreground) {
    QIcon icon;
    for (int size : {18, 24, 32, 48, 64}) {
        QPixmap pixmap(size, size);
        pixmap.fill(Qt::transparent);
        QPainter p(&pixmap);
        p.setRenderHint(QPainter::Antialiasing);
        p.scale(size / 24.0, size / 24.0);
        p.setPen(QPen(foreground, 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        const auto line = [&](int x, int y, int a, int b) { p.drawLine(x, y, a, b); };
        if (glyph == ToolGlyph::Undo || glyph == ToolGlyph::Redo) {
            if (glyph == ToolGlyph::Redo) { p.translate(24, 0); p.scale(-1, 1); }
            line(9, 5, 4, 10); line(4, 10, 9, 15);
            QPainterPath arrow;
            arrow.moveTo(4, 10); arrow.lineTo(15, 10); arrow.cubicTo(22, 10, 22, 19, 15, 19);
            p.drawPath(arrow);
        } else if (glyph == ToolGlyph::Search) {
            p.drawEllipse(QRectF(4, 4, 11, 11)); line(14, 14, 20, 20);
        } else if (glyph == ToolGlyph::New || glyph == ToolGlyph::Save) {
            p.drawRoundedRect(QRectF(5, 3, 14, 18), 2, 2);
            if (glyph == ToolGlyph::New) { line(8, 12, 16, 12); line(12, 8, 12, 16); }
            else { p.drawRect(QRectF(9, 3, 6, 6)); p.drawRect(QRectF(8, 14, 8, 7)); }
        } else if (glyph == ToolGlyph::Open) {
            p.drawRoundedRect(QRectF(3, 6, 18, 13), 2, 2); line(3, 10, 21, 10); line(4, 5, 10, 5);
        } else if (glyph == ToolGlyph::Compare) {
            p.drawRoundedRect(QRectF(3, 5, 18, 14), 2, 2); line(12, 5, 12, 19);
            line(6, 12, 9, 12); line(15, 12, 18, 12); line(16, 10, 16, 14);
        } else if (glyph == ToolGlyph::Settings) {
            for (int y : {6, 12, 18}) { const int x = y == 12 ? 16 : 8; line(4, y, x - 2, y); line(x + 2, y, 20, y); p.drawEllipse(QPointF(x, y), 2, 2); }
        } else if (glyph == ToolGlyph::Tree) {
            line(6, 4, 6, 20); line(6, 8, 12, 8); line(6, 16, 12, 16);
            p.drawRoundedRect(QRectF(13, 5, 7, 6), 1, 1); p.drawRoundedRect(QRectF(13, 13, 7, 6), 1, 1);
        } else if (glyph == ToolGlyph::Warning) {
            line(12, 4, 21, 20); line(21, 20, 3, 20); line(3, 20, 12, 4);
            line(12, 10, 12, 14); p.drawPoint(12, 17);
        } else {
            p.drawRoundedRect(QRectF(3, 5, 18, 14), 2, 2);
            line(7, 9, 10, 12); line(10, 12, 7, 15); line(13, 15, 17, 15);
        }
        p.end();
        icon.addPixmap(pixmap);
    }
    return icon;
}
