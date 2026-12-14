#pragma once
#include <QHash>
#include <QSet>
#include <QSettings>
#include <QStringList>
#include <utility>
inline QVariant completionOption(const QString &name, const QString &language, const QVariant &fallback) {
    QSettings s;
    return s.value("completion/languages/" + language + "/" + name, s.value("completion/" + name, fallback));
}
inline int completionDelay(const QString &language) {
    return qBound(0, completionOption("delayMs", language, 20).toInt(), 1000);
}
inline int completionLimit(const QString &language) {
    return qBound(20, completionOption("resultLimit", language, 100).toInt(), 500);
}

// Collect only displayable candidates. Source order is preserved, duplicate
// allocations stop at the result limit, and provenance is optional.
class CompletionCandidates {
  public:
    CompletionCandidates(QString prefix, int limit, bool trackOrigins, QSet<QString> snippets = {})
        : prefix(std::move(prefix)), limit(qMax(1, limit)), trackOrigins(trackOrigins),
          snippets(std::move(snippets)) {}
    bool full() const {
        return words.size() >= limit;
    }
    void add(const QString &word, const QString &origin) {
        if (full())
            return;
        ++examined;
        if ((word == prefix && !snippets.contains(word)) || !word.startsWith(prefix, Qt::CaseInsensitive) ||
            seen.contains(word))
            return;
        seen.insert(word);
        words.append(word);
        if (trackOrigins)
            origins.insert(word, origin);
    }
    void append(const QStringList &items, const QString &origin) {
        for (const auto &word : items) {
            if (full())
                break;
            add(word, origin);
        }
    }
    QStringList words;
    QHash<QString, QString> origins;
    qsizetype examined = 0;

  private:
    QString prefix;
    int limit;
    bool trackOrigins;
    QSet<QString> snippets, seen;
};
