#pragma once
#include <QTextDocument>
#include <QPixmap>
#include <algorithm>
#include <QTextBlock>
#include <QTextDocumentFragment>
#include <QRegularExpression>
#include <QJsonObject>
#include <QJsonArray>
#include <QImage>
#include <QBuffer>
#include <QUrl>
#include <QFileInfo>

namespace MarkdownTools {
constexpr int SourceLineProperty = QTextFormat::UserProperty + 76;
struct Heading { QString title; int line, level; };
inline QList<Heading> headings(const QString &text) {
    const auto lines = text.split('\n');
    QList<Heading> result;
    QChar fence;
    int fenceWidth = 0;
    static const QRegularExpression fencePattern(R"(^ {0,3}(`{3,}|~{3,}))");
    static const QRegularExpression headingPattern(R"(^ {0,3}(#{1,6})[ \t]+(.*)$)");
    static const QRegularExpression closingPattern(R"([ \t]+#+[ \t]*$)");
    static const QRegularExpression underlinePattern(R"(^ {0,3}(=+|-+)\s*$)");
    for (int i = 0; i < lines.size() && result.size() < 2000; ++i) {
        const auto line = lines.at(i);
        const auto marker = fencePattern.match(line);
        if (marker.hasMatch()) {
            const auto run = marker.captured(1);
            if (fence.isNull()) { fence = run.front(); fenceWidth = run.size(); }
            else if (fence == run.front() && run.size() >= fenceWidth) fence = {};
            continue;
        }
        if (!fence.isNull()) continue;
        const auto match = headingPattern.match(line);
        if (match.hasMatch()) { auto title = match.captured(2); title.remove(closingPattern); result.append({title.trimmed(), i, int(match.captured(1).size())}); }
        else if (!line.trimmed().isEmpty() && i + 1 < lines.size()) {
            const auto underline = underlinePattern.match(lines.at(i + 1));
            if (underline.hasMatch()) { result.append({line.trimmed(), i, underline.captured(1).startsWith('=') ? 1 : 2}); ++i; }
        }
    }
    return result;
}
inline void mapHeadings(QTextDocument *document, const QList<Heading> &values) {
    QStringList labels;
    for (const auto &heading : values) { QTextDocument plain; plain.setMarkdown(heading.title); labels.append(plain.toPlainText()); }
    int index = 0;
    for (auto block = document->begin(); block.isValid() && index < values.size(); block = block.next()) {
        if (!block.blockFormat().headingLevel()) continue;
        int match = index;
        while (match < labels.size() && labels.at(match) != block.text()) ++match;
        if (match == labels.size()) continue;
        index = match;
        QTextCursor cursor(block); auto format = block.blockFormat();
        format.setProperty(SourceLineProperty, values.at(index).line);
        cursor.setBlockFormat(format);
        auto character = cursor.charFormat(); character.setAnchorNames({QString("myed-heading-%1").arg(values.at(index).line)});
        cursor.movePosition(QTextCursor::NextCharacter, QTextCursor::KeepAnchor);
        cursor.mergeCharFormat(character); ++index;
    }
}
struct Table { int first = -1, last = -1; QList<QStringList> rows; QStringList separators; bool truncated = false; };
inline QStringList tableCells(QString line) {
    line = line.trimmed();
    if (line.startsWith('|')) line.remove(0, 1);
    if (line.endsWith('|') && !line.endsWith("\\|")) line.chop(1);
    QStringList cells; QString cell;
    for (int i = 0; i < line.size(); ++i) {
        const auto ch = line.at(i);
        if (ch == '\\' && i + 1 < line.size() && (line.at(i + 1) == '|' || line.at(i + 1) == '\\')) cell += line.at(++i);
        else if (ch == '|') { cells.append(cell.trimmed()); cell.clear(); }
        else cell += ch;
    }
    cells.append(cell.trimmed()); return cells;
}
inline QList<Table> tables(const QString &text) {
    QList<Table> result;
    const auto lines = text.split('\n');
    QChar fence;
    for (int i = 0; i + 1 < lines.size() && result.size() < 100; ++i) {
        const auto trimmed = lines.at(i).trimmed();
        if (trimmed.startsWith("```") || trimmed.startsWith("~~~")) { if (fence.isNull()) fence = trimmed.front(); else if (fence == trimmed.front()) fence = {}; continue; }
        if (!fence.isNull() || !lines.at(i).contains('|')) continue;
        const auto separators = tableCells(lines.at(i + 1));
        if (separators.isEmpty() || !std::all_of(separators.cbegin(), separators.cend(), [](const QString &cell) {
            return QRegularExpression(R"(^:?-{3,}:?$)").match(cell).hasMatch();
        })) continue;
        Table table; table.first = i; table.separators = separators; table.rows.append(tableCells(lines.at(i)));
        int end = i + 2;
        while (end < lines.size() && !lines.at(end).trimmed().isEmpty() && lines.at(end).contains('|') && table.rows.size() < 1000) table.rows.append(tableCells(lines.at(end++)));
        table.truncated = end < lines.size() && !lines.at(end).trimmed().isEmpty() && lines.at(end).contains('|');
        table.last = end - 1; result.append(table); i = end - 1;
    }
    return result;
}
inline QString serializeTable(const QList<QStringList> &rows, const QStringList &separators) {
    QStringList output;
    for (int row = 0; row < rows.size(); ++row) {
        QStringList cells;
        for (auto cell : rows.at(row)) { cell.replace("\\", "\\\\"); cell.replace("|", "\\|"); cell.replace('\n', "<br>"); cells.append(cell); }
        output.append("| " + cells.join(" | ") + " |");
        if (!row) output.append("| " + separators.join(" | ") + " |");
    }
    return output.join('\n');
}
inline QString standaloneHtml(QTextDocument *document, QString &error) {
    auto html = document->toHtml();
    const QRegularExpression images(R"img(<img\b[^>]*\bsrc="([^"]+)"[^>]*>)img");
    struct Replacement { int start, length; QString value; };
    QList<Replacement> replacements;
    auto matches = images.globalMatch(html);
    qint64 total = 0;
    while (matches.hasNext()) {
        const auto match = matches.next();
        const auto name = QTextDocumentFragment::fromHtml(match.captured(1)).toPlainText();
        const auto url = document->baseUrl().resolved(QUrl(name));
        auto resource = document->resource(QTextDocument::ImageResource, url);
        auto image = resource.value<QImage>();
        if (image.isNull() && resource.canConvert<QPixmap>()) image = resource.value<QPixmap>().toImage();
        if (image.isNull()) { error = "Image unavailable for standalone export: " + name; return {}; }
        QByteArray png; QBuffer buffer(&png); buffer.open(QIODevice::WriteOnly);
        if (!image.save(&buffer, "PNG")) { error = "Could not encode image: " + name; return {}; }
        total += png.size();
        if (total > 16 * 1024 * 1024) { error = "Embedded images exceed the 16 MiB export limit."; return {}; }
        replacements.append({int(match.capturedStart(1)), int(match.capturedLength(1)), "data:image/png;base64," + QString::fromLatin1(png.toBase64())});
    }
    for (auto i = replacements.crbegin(); i != replacements.crend(); ++i) html.replace(i->start, i->length, i->value);
    error.clear(); return html;
}
}
