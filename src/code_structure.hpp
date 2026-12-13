#pragma once
#include <QString>
#include <QStringList>
#include <QList>
#include <QRegularExpression>
#include <algorithm>
namespace CodeStructure {
struct Range { int first = 0, last = 0, depth = 0; QString title; bool comment = false; };
// Offset-preserving lexical mask: comments and strings cannot introduce braces.
inline QString mask(const QString &text, const QString &language, QList<Range> *comments = nullptr) {
    QString out = text; int line = 0, startLine = 0; QChar quote; bool block = false, triple = false, escape = false;
    const bool hash = QStringList{"Python", "Ruby", "Perl", "Bash", "YAML", "PHP"}.contains(language);
    for (int i = 0; i < text.size(); ++i) {
        const QChar c = text[i], next = i + 1 < text.size() ? text[i + 1] : QChar();
        if (c == '\n') { ++line; if (!block && !triple && !quote.isNull()) quote = {}; escape = false; continue; }
        if (block) {
            out[i] = ' ';
            if (c == '*' && next == '/') { out[++i] = ' '; block = false; if (comments && line > startLine) comments->append({startLine, line, 0, "Comment", true}); }
            continue;
        }
        if (!quote.isNull()) {
            out[i] = ' ';
            if (escape) { escape = false; continue; }
            if (c == '\\') { escape = true; continue; }
            if (c == quote) {
                if (!triple) quote = {};
                else if (text.mid(i, 3) == QString(3, quote)) { out[i + 1] = out[i + 2] = ' '; i += 2; quote = {}; triple = false; }
            }
            continue;
        }
        if (c == '/' && next == '*') { block = true; startLine = line; out[i] = out[i + 1] = ' '; ++i; continue; }
        if ((c == '/' && next == '/' && language != "Python") || (hash && c == '#')) {
            while (i < text.size() && text[i] != '\n') out[i++] = ' ';
            --i; continue;
        }
        if (c == '\'' || c == '"' || c == '`') {
            quote = c; out[i] = ' ';
            if (language == "Python" && text.mid(i, 3) == QString(3, c)) { triple = true; out[i + 1] = out[i + 2] = ' '; i += 2; }
        }
    }
    return out;
}
inline QList<Range> ranges(const QString &text, const QString &language) {
    QList<Range> result; const auto clean = mask(text, language, &result); const auto lines = text.split('\n');
    struct Open { int line, depth; }; QList<Open> stack; int line = 0;
    for (auto c : clean) {
        if (c == '\n') ++line;
        else if (c == '{') stack.append({line, int(stack.size()) + 1});
        else if (c == '}' && !stack.isEmpty()) { const auto open = stack.takeLast(); if (line > open.line) result.append({open.line, line, open.depth, lines.value(open.line).trimmed(), false}); }
    }
    if (language == "Python") {
        const auto plain = clean.split('\n');
        QList<Open> indent;
        const auto width = [](const QString &s) { int n = 0; for (auto c : s) { if (c == ' ') ++n; else if (c == '\t') n = (n / 8 + 1) * 8; else break; } return n; };
        for (int i = 0; i <= plain.size(); ++i) {
            if (i < plain.size() && plain[i].trimmed().isEmpty()) continue;
            const int col = i == plain.size() ? -1 : width(plain[i]);
            while (!indent.isEmpty() && col <= indent.last().depth) { const auto open = indent.takeLast(); if (i - 1 > open.line) result.append({open.line, i - 1, int(indent.size()) + 1, lines[open.line].trimmed(), false}); }
            if (i < plain.size() && plain[i].trimmed().endsWith(':')) indent.append({i, col});
        }
    }
    // Consecutive line comments form a separate fold group.
    const auto marker = QStringList{"Python", "Ruby", "Perl", "Bash", "YAML"}.contains(language) ? "#" : "//";
    for (int i = 0; i < lines.size(); ++i) if (lines[i].trimmed().startsWith(marker)) {
        const int start = i; while (i + 1 < lines.size() && lines[i + 1].trimmed().startsWith(marker)) ++i;
        if (i > start) result.append({start, i, 0, "Comment", true});
    }
    std::sort(result.begin(), result.end(), [](const Range &a, const Range &b) { return a.first < b.first || (a.first == b.first && a.last > b.last); });
    return result;
}
inline int matching(const QString &text, int position, const QString &language) {
    const auto clean = mask(text, language); const QString opens = "([{", closes = ")]}";
    if (position < 0 || position >= clean.size()) return -1;
    const auto c = clean[position]; const int op = opens.indexOf(c), cl = closes.indexOf(c);
    if (op < 0 && cl < 0) return -1;
    const int step = op >= 0 ? 1 : -1; const auto counterpart = op >= 0 ? closes[op] : opens[cl]; int depth = 0;
    for (int i = position; i >= 0 && i < clean.size(); i += step) {
        if (clean[i] == c) ++depth;
        if (clean[i] == counterpart && --depth == 0) return i;
    }
    return -1;
}
}
