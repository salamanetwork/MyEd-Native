#pragma once
#include <QStringList>
#include <QRegularExpression>
#include <algorithm>

namespace TextOperations {
inline QString sortLines(const QString &text, bool unique = false, bool descending = false,
                         Qt::CaseSensitivity sensitivity = Qt::CaseSensitive) {
    auto lines = text.split('\n');
    const bool newline = text.endsWith('\n');
    if (newline) lines.removeLast();
    std::stable_sort(lines.begin(), lines.end(), [=](const QString &a, const QString &b) {
        const int order = QString::compare(a, b, sensitivity);
        return descending ? order > 0 : order < 0;
    });
    if (unique) {
        const auto end = std::unique(lines.begin(), lines.end(), [=](const QString &a, const QString &b) {
            return QString::compare(a, b, sensitivity) == 0;
        });
        lines.erase(end, lines.end());
    }
    return lines.join('\n') + (newline ? QStringLiteral("\n") : QString());
}
inline QString alignLines(const QString &text, const QString &delimiter) {
    if (delimiter.isEmpty()) return text;
    auto lines = text.split('\n');
    qsizetype width = 0;
    for (const auto &line : lines) {
        const auto position = line.indexOf(delimiter);
        if (position >= 0) {
            auto left = line.left(position);
            while (!left.isEmpty() && left.back().isSpace()) left.chop(1);
            width = qMax(width, left.size());
        }
    }
    for (auto &line : lines) {
        const auto position = line.indexOf(delimiter);
        if (position < 0) continue;
        auto left = line.left(position);
        while (!left.isEmpty() && left.back().isSpace()) left.chop(1);
        line = left + QString(width - left.size() + 1, ' ') + line.mid(position);
    }
    return lines.join('\n');
}
}
