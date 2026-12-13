#pragma once
#include "code_structure.hpp"
#include "search_utilities.hpp"
#include "project_files.hpp"
#include <QRegularExpression>
#include <QByteArray>
#include <QStringDecoder>
#include <mutex>
namespace AdvancedSearch {
struct Match { int start, length, line, column; QString before, after; };
struct File { QString path, text; QByteArray original; QList<Match> matches; bool open = false; };
struct Source { QString text, language; int first = 0, last = -1; };
struct Options { QString root, needle, replacement, patterns = "*", language; QStringList excluded; int scope = 0; bool ignoreMarks = false, normalizeArabic = false, namesOnly = false; qint64 maximumBytes = 2 * 1024 * 1024; QString folderFilter; bool regex = false, matchCase = false, whole = false, skipNonCode = false, dotAll = false, honorGit = true; QHash<QString,Source> buffers; QHash<QString,QString> languages; QSet<QString> modified; };
struct State { std::shared_ptr<std::atomic_bool> cancel = std::make_shared<std::atomic_bool>(false); std::atomic_bool done{false}; std::atomic_int examined{0}, found{0}; std::mutex mutex; QList<File> pending; QString error; bool limited = false; };
inline QRegularExpression expression(const Options &o) {
    const auto needle = SearchUtilities::normalize(o.needle, o.ignoreMarks, o.normalizeArabic).text;
    auto pattern = o.namesOnly && !o.regex ? QRegularExpression::wildcardToRegularExpression(needle) : o.regex ? needle : QRegularExpression::escape(needle);
    if (o.whole) pattern = "(?<![\\p{L}\\p{N}_])(?:" + pattern + ")(?![\\p{L}\\p{N}_])";
    pattern = "(*LIMIT_MATCH=100000)(*LIMIT_DEPTH=1000)" + pattern;
    auto flags = QRegularExpression::UseUnicodePropertiesOption | QRegularExpression::MultilineOption;
    if (!o.matchCase) flags |= QRegularExpression::CaseInsensitiveOption;
    if (o.dotAll) flags |= QRegularExpression::DotMatchesEverythingOption;
    return QRegularExpression(pattern, flags);
}
inline QString replacementFor(const QString &replacement, const QRegularExpressionMatch &match, bool regex) {
    if (!regex) return replacement;
    QString out;
    for (int i = 0; i < replacement.size(); ++i) {
        const auto c = replacement[i];
        if (c == '$' && i + 1 < replacement.size() && replacement[i + 1] == '$') { out += '$'; ++i; continue; }
        if ((c == '$' || c == '\\') && i + 1 < replacement.size() && replacement[i + 1].isDigit()) { int end = i + 1; while (end < replacement.size() && replacement[end].isDigit()) ++end; out += match.captured(replacement.mid(i + 1, end - i - 1).toInt()); i = end - 1; continue; }
        if (c == '\\' && i + 1 < replacement.size() && replacement[i + 1] == 'n') { out += '\n'; ++i; continue; }
        out += c;
    }
    return out;
}
inline QList<Match> find(const QString &text, const Source &source, const Options &o, const QRegularExpression &pattern, int limit, const std::shared_ptr<std::atomic_bool> &cancel) {
    QList<Match> result; const auto clean = o.skipNonCode ? CodeStructure::mask(text, source.language) : QString();
    const auto normalized = SearchUtilities::normalize(text, o.ignoreMarks, o.normalizeArabic);
    int normalizedFirst = 0; while (normalizedFirst < normalized.text.size() && normalized.offsets[normalizedFirst] < source.first) ++normalizedFirst;
    auto matches = pattern.globalMatch(normalized.text, normalizedFirst); int line = text.left(source.first).count('\n'), last = source.first; int lineStart = source.first > 0 ? text.lastIndexOf('\n', source.first - 1) + 1 : 0;
    while (matches.hasNext() && result.size() < limit && !cancel->load()) {
        const auto m = matches.next(); const int start = normalized.offsets.value(m.capturedStart()), length = normalized.offsets.value(m.capturedEnd()) - start; if (source.last >= 0 && start + length > source.last) break;
        if (!length) continue;
        if (o.skipNonCode && clean.mid(start, length) != text.mid(start, length)) continue;
        const auto intervening = text.mid(last, start - last); line += intervening.count('\n'); const int newline = start > 0 ? text.lastIndexOf('\n', start - 1) : -1; if (newline >= 0) lineStart = newline + 1; last = start;
        result.append({start, length, line, start - lineStart, text.mid(start, length), replacementFor(o.replacement, m, o.regex)});
    }
    return result;
}
inline void run(Options o, const std::shared_ptr<State> &state) {
    const auto regex = expression(o); if (!regex.isValid()) { state->error = regex.errorString(); state->done = true; return; }
    QStringList paths;
    if (o.scope == 0) paths = collectProjectFiles(o.root, o.excluded, o.honorGit, false, state->cancel);
    else paths = o.buffers.keys();
    if (o.scope == 2 && !o.root.isEmpty()) {
        QProcess git; git.setWorkingDirectory(o.root); git.start("git", {"diff", "HEAD", "--name-only", "-z"});
        if (git.waitForStarted(1000) && git.waitForFinished(4000) && git.exitCode() == 0) for (const auto &name : git.readAllStandardOutput().split('\0')) if (!name.isEmpty()) o.modified.insert(QDir(o.root).filePath(QString::fromUtf8(name)));
        if (git.state() != QProcess::NotRunning) { git.kill(); git.waitForFinished(100); }
        for (const auto &path : o.modified) if (!paths.contains(path)) paths.append(path);
    }
    if (o.scope == 0) for (auto i = o.buffers.cbegin(); i != o.buffers.cend(); ++i) if (!paths.contains(i.key()) && (o.root.isEmpty() || i.key().startsWith(o.root + '/'))) paths.append(i.key());
    qsizetype retained = 0; int matchedFiles = 0;
    for (const auto &path : paths) {
        if (state->cancel->load()) break;
        if (++state->examined > 15000 || state->found >= 5000 || retained > 32 * 1024 * 1024 || matchedFiles >= 500) { state->limited = true; break; }
        if (o.scope == 2 && !o.modified.contains(path)) continue;
        if (!QDir::match(o.patterns.split(';', Qt::SkipEmptyParts), QFileInfo(path).fileName())) continue;
        if (!o.folderFilter.isEmpty() && !QDir(o.root).relativeFilePath(path).startsWith(o.folderFilter)) continue;
        if (o.namesOnly) {
            const auto name = QDir(o.root).relativeFilePath(path); const Source source{name, o.languages.value(QFileInfo(path).suffix().toLower(), "Text")};
            if (!o.language.isEmpty() && source.language != o.language) continue;
            const auto matches = find(name, source, o, regex, 1, state->cancel);
            if (!matches.isEmpty()) { ++matchedFiles; ++state->found; const std::lock_guard<std::mutex> guard(state->mutex); state->pending.append({path, name, {}, matches, true}); }
            continue;
        }
        const bool open = o.buffers.contains(path); Source source = o.buffers.value(path); QByteArray bytes;
        if (!open) { QFile f(path); if (f.size() > o.maximumBytes || !f.open(QIODevice::ReadOnly)) continue; bytes = f.readAll(); QStringDecoder decode(QStringDecoder::Utf8); source.text = decode(bytes); if (decode.hasError() || source.text.contains(QChar::Null)) continue; source.language = o.languages.value(QFileInfo(path).suffix().toLower(), "Text"); }
        if (!o.language.isEmpty() && o.language != source.language) continue;
        const auto matches = find(source.text, source, o, regex, 5000 - state->found.load(), state->cancel); if (matches.isEmpty()) continue;
        retained += source.text.size() * 2 + bytes.size(); ++matchedFiles; state->found += matches.size();
        { const std::lock_guard<std::mutex> guard(state->mutex); state->pending.append({path, source.text, bytes, matches, open}); }
    }
    state->done = true;
}
}
