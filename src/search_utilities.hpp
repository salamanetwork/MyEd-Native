#pragma once
#include <QList>
#include <QString>
namespace SearchUtilities {
struct Normalized {
    QString text;
    QList<int> offsets;
};
inline Normalized normalize(const QString &text, bool marks, bool letters) {
    Normalized n;
    n.text.reserve(text.size());
    n.offsets.reserve(text.size());
    for (int i = 0; i < text.size(); ++i) {
        auto c = text[i];
        const auto u = c.unicode();
        if (marks && ((u >= 0x064b && u <= 0x065f) || u == 0x0670 || (u >= 0x06d6 && u <= 0x06ed)))
            continue;
        if (letters && (u == 0x0622 || u == 0x0623 || u == 0x0625 || u == 0x0671))
            c = QChar(0x0627);
        if (letters && u == 0x0649)
            c = QChar(0x064a);
        n.text += c;
        n.offsets.append(i);
    }
    n.offsets.append(text.size());
    return n;
}
inline int fuzzyScore(const QString &text, const QString &needle) {
    if (needle.isEmpty())
        return 0;
    int previous = -1, score = 0;
    for (auto c : needle.toCaseFolded()) {
        const int next = text.toCaseFolded().indexOf(c, previous + 1);
        if (next < 0)
            return -1;
        score += next == previous + 1 ? 12 : 2;
        if (next == 0 || !text[next - 1].isLetterOrNumber())
            score += 8;
        previous = next;
    }
    return score - text.size() / 8;
}
inline QString csvCell(QString text) {
    text.replace('"', "\"\"");
    return '"' + text + '"';
}
} // namespace SearchUtilities
