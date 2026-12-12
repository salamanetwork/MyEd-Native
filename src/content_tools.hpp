#pragma once
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStringList>
#include <QUrl>
#include <QColor>

namespace ContentTools {
inline QJsonValue sortedJson(const QJsonValue &value) {
    if (value.isArray()) {
        QJsonArray output;
        for (const auto &entry : value.toArray()) output.append(sortedJson(entry));
        return output;
    }
    if (value.isObject()) {
        QJsonObject output;
        auto keys = value.toObject().keys();
        keys.sort();
        for (const auto &key : keys) output.insert(key, sortedJson(value.toObject().value(key)));
        return output;
    }
    return value;
}
inline QString jsonString(const QString &text) {
    const auto data = QJsonDocument(QJsonArray{text}).toJson(QJsonDocument::Compact);
    return QString::fromUtf8(data.mid(1, data.size() - 2));
}
inline bool decodeJsonString(const QString &text, QString &output) {
    QJsonParseError error;
    const auto doc = QJsonDocument::fromJson(("[" + text + "]").toUtf8(), &error);
    if (error.error != QJsonParseError::NoError || doc.array().size() != 1 || !doc.array().first().isString()) return false;
    output = doc.array().first().toString();
    return true;
}
// Call only after JSON validation. Keep key order and number spelling intact.
inline QString formatJson(const QString &text, bool compact, int width = 4) {
    QString out;
    bool quoted = false, escaped = false;
    int depth = 0;
    QChar previous;
    const auto newline = [&] { if (!compact) out += "\n" + QString(qMax(0, depth) * width, ' '); };
    for (int i = 0; i < text.size(); ++i) {
        const auto ch = text.at(i);
        if (quoted) {
            out += ch;
            if (escaped) escaped = false;
            else if (ch == '\\') escaped = true;
            else if (ch == '"') quoted = false;
            continue;
        }
        if (ch.isSpace()) continue;
        if (ch == '"') { quoted = true; out += ch; }
        else if (ch == '{' || ch == '[') {
            out += ch; ++depth;
            int next = i + 1; while (next < text.size() && text.at(next).isSpace()) ++next;
            if (next < text.size() && text.at(next) != '}' && text.at(next) != ']') newline();
        } else if (ch == '}' || ch == ']') {
            --depth;
            if (previous != '{' && previous != '[') newline();
            out += ch;
        } else if (ch == ',') { out += ch; newline(); }
        else if (ch == ':') { out += compact ? ":" : ": "; }
        else out += ch;
        previous = ch;
    }
    return out;
}
inline bool parseCsv(const QString &text, QChar separator, QList<QStringList> &rows, QString &error) {
    rows.clear();
    QStringList row;
    QString cell;
    bool quoted = false, closed = false, started = false;
    int cells = 0;
    const auto finishCell = [&] {
        row.append(cell); cell.clear(); closed = false; started = false;
        return ++cells <= 20000;
    };
    for (int i = 0; i < text.size(); ++i) {
        const auto ch = text.at(i);
        if (quoted) {
            if (ch == '"') {
                if (i + 1 < text.size() && text.at(i + 1) == '"') { cell += '"'; ++i; }
                else { quoted = false; closed = true; }
            } else cell += ch;
        } else if (ch == separator) {
            if (!finishCell()) { error = "CSV preview is limited to 20,000 cells."; return false; }
        } else if (ch == '\n' || ch == '\r') {
            if (!finishCell()) { error = "CSV preview is limited to 20,000 cells."; return false; }
            rows.append(row); row.clear();
            if (ch == '\r' && i + 1 < text.size() && text.at(i + 1) == '\n') ++i;
        } else if (ch == '"' && !started && !closed) { quoted = true; started = true; }
        else {
            if (closed || ch == '"') { error = "Unexpected character outside a quoted CSV field."; return false; }
            cell += ch; started = true;
        }
    }
    if (quoted) { error = "Unclosed quoted CSV field."; return false; }
    if (!row.isEmpty() || started || closed || !cell.isEmpty()) {
        if (!finishCell()) { error = "CSV preview is limited to 20,000 cells."; return false; }
        rows.append(row);
    }
    error.clear();
    return true;
}
inline QString writeCsv(const QList<QStringList> &rows, QChar separator, bool finalNewline) {
    QStringList output;
    for (const auto &row : rows) {
        QStringList fields;
        for (auto cell : row) {
            if (cell.contains(separator) || cell.contains('"') || cell.contains('\n') || cell.contains('\r')) {
                cell.replace("\"", "\"\""); cell = '"' + cell + '"';
            }
            fields.append(cell);
        }
        output.append(fields.join(separator));
    }
    return output.join('\n') + (finalNewline && !rows.isEmpty() ? "\n" : "");
}
inline bool voidTag(const QString &name) {
    return QStringList{"area", "base", "br", "col", "embed", "hr", "img", "input", "link", "meta", "param", "source", "track", "wbr"}.contains(name.toLower());
}
// Deliberately bounded Emmet-style subset: tag, .class, #id, >, + and *N.
inline QString expandHtml(const QString &input, int depth = 0) {
    if (depth > 12 || input.size() > 256) return {};
    const int child = input.indexOf('>');
    const int sibling = input.indexOf('+');
    if (sibling >= 0 && (child < 0 || sibling < child)) {
        const auto left = expandHtml(input.left(sibling), depth + 1);
        const auto right = expandHtml(input.mid(sibling + 1), depth + 1);
        if (left.isEmpty() || right.isEmpty() || left.size() + right.size() > 65536) return {};
        return left + right;
    }
    const auto head = child < 0 ? input : input.left(child);
    const auto match = QRegularExpression(R"(^([a-zA-Z][\w:-]*|)([.#][\w-]+)*?(?:\*([0-9]+))?$)").match(head);
    if (!match.hasMatch() || head.isEmpty()) return {};
    const auto tag = match.captured(1).isEmpty() ? QString("div") : match.captured(1);
    const int count = match.captured(3).isEmpty() ? 1 : match.captured(3).toInt();
    if (count < 1 || count > 100) return {};
    QString attributes, id;
    QStringList classes;
    auto names = QRegularExpression(R"(([.#])([\w-]+))").globalMatch(head);
    while (names.hasNext()) {
        const auto value = names.next();
        if (value.captured(1) == "#") id = value.captured(2); else classes.append(value.captured(2));
    }
    if (!id.isEmpty()) attributes += " id=\"" + id + "\"";
    if (!classes.isEmpty()) attributes += " class=\"" + classes.join(' ') + "\"";
    QString content;
    if (child >= 0) {
        content = expandHtml(input.mid(child + 1), depth + 1);
        if (content.isEmpty() || voidTag(tag)) return {};
    }
    const auto node = "<" + tag + attributes + ">" + (voidTag(tag) ? QString() : content + "</" + tag + ">");
    if (node.size() * count > 65536) return {};
    return node.repeated(count);
}
}
