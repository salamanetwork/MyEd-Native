#pragma once
#include <QTextDocument>
#include <QAbstractTextDocumentLayout>
#include <QPagedPaintDevice>
#include <QPainter>
#include <QDateTime>
#include <cmath>

namespace PrintTools {
inline bool render(QTextDocument *document, QPagedPaintDevice *device, const QString &filename,
    const QString &headerTemplate, QString &error) {
    const qreal scale = device->logicalDpiY() / 96.0;
    const QSizeF page(device->width() / scale, device->height() / scale);
    const qreal headerHeight = headerTemplate.isEmpty() ? 0 : 28;
    const qreal contentHeight = page.height() - headerHeight;
    if (page.width() < 40 || contentHeight < 40) { error = "Printable area is too small."; return false; }
    document->setPageSize(QSizeF(page.width(), contentHeight));
    const int pages = qMax(1, int(std::ceil(document->documentLayout()->documentSize().height() / contentHeight)));
    if (pages > 1000) { error = "Printing is limited to 1,000 pages."; return false; }
    QPainter painter;
    if (!painter.begin(device)) { error = "Could not start printing."; return false; }
    for (int index = 0; index < pages; ++index) {
        if (index && !device->newPage()) { painter.end(); error = "Could not create the next page."; return false; }
        painter.save(); painter.scale(scale, scale);
        if (headerHeight) {
            auto header = headerTemplate;
            header.replace("${FILE_NAME}", filename).replace("${DATE}", QDate::currentDate().toString(Qt::ISODate));
            header.replace("${PAGE}", QString::number(index + 1)).replace("${PAGES}", QString::number(pages));
            painter.setFont(QFont("Sans Serif", 9)); painter.setPen(Qt::black);
            painter.drawText(QRectF(0, 0, page.width(), headerHeight - 4), Qt::AlignLeft | Qt::AlignVCenter, header);
        }
        painter.translate(0, headerHeight); painter.setClipRect(QRectF(0, 0, page.width(), contentHeight));
        painter.translate(0, -index * contentHeight);
        document->drawContents(&painter, QRectF(0, index * contentHeight, page.width(), contentHeight));
        painter.restore();
    }
    painter.end(); error.clear(); return true;
}
inline QString numbered(const QString &text, int firstLine) {
    auto lines = text.split('\n');
    const int width = QString::number(firstLine + lines.size()).size();
    for (int i = 0; i < lines.size(); ++i) lines[i] = QString::number(firstLine + i).rightJustified(width, ' ') + "  " + lines.at(i);
    return lines.join('\n');
}
}
