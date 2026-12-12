#pragma once
#include <QPlainTextEdit>
#include <QTextLayout>
#include <QTextBlock>
#include <QtMath>

// QPlainTextEdit does not use QTextBlockFormat::lineHeight. Keep its scalable,
// lazy block layout and adjust only the geometry of blocks being measured.
class SpacedPlainLayout : public QPlainTextDocumentLayout {
public:
    explicit SpacedPlainLayout(QTextDocument *document) : QPlainTextDocumentLayout(document) {}
    void setHeightPercent(int value) {
        value = qBound(100, value, 250);
        if (percent == value) return;
        percent = value; requestUpdate(); emit documentSizeChanged(documentSize());
    }
    QRectF blockBoundingRect(const QTextBlock &block) const override {
        auto rectangle = QPlainTextDocumentLayout::blockBoundingRect(block);
        if (!block.isValid() || !block.isVisible()) return rectangle;
        auto *layout = block.layout(); qreal height = 0;
        for (int i = 0; i < layout->lineCount(); ++i) {
            auto line = layout->lineAt(i);
            const qreal natural = line.height() + qMin<qreal>(0, qCeil(line.leading()));
            const qreal extra = natural * (percent - 100) / 100.0;
            line.setPosition(QPointF(line.x(), height + extra / 2)); height += natural + extra;
        }
        if (!block.next().isValid()) height += document()->documentMargin();
        rectangle.setHeight(height); return rectangle;
    }
private:
    int percent = 100;
};
