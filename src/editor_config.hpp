#pragma once
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QRegularExpression>
#include <QStringList>
namespace EditorConfig {
struct Settings {
    QMap<QString, QString> values, sources;
    QStringList warnings;
};
inline QString regexGlob(const QString &glob) {
    QString regex = "^";
    for (int i = 0; i < glob.size(); ++i) {
        const auto c = glob[i];
        if (c == '*') {
            if (i + 1 < glob.size() && glob[i + 1] == '*') {
                ++i;
                if (i + 1 < glob.size() && glob[i + 1] == '/') {
                    ++i;
                    regex += "(?:.*/)?";
                } else
                    regex += ".*";
            } else
                regex += "[^/]*";
        } else if (c == '?')
            regex += "[^/]";
        else if (c == '[') {
            const int end = glob.indexOf(']', i + 1);
            if (end < 0) {
                regex += "\\[";
                continue;
            }
            auto contents = glob.mid(i + 1, end - i - 1);
            if (contents.startsWith('!'))
                contents[0] = '^';
            regex += '[' + contents + ']';
            i = end;
        } else
            regex += QRegularExpression::escape(QString(c));
    }
    return regex + '$';
}
inline QStringList expand(const QString &glob, int depth = 0) {
    if (depth > 6)
        return {};
    const int start = glob.indexOf('{'), end = glob.indexOf('}', start + 1);
    if (start < 0 || end < 0)
        return {glob};
    const auto body = glob.mid(start + 1, end - start - 1);
    QStringList choices = body.split(',');
    const auto numeric = QRegularExpression("^(-?\\d+)\\.\\.(-?\\d+)$").match(body);
    if (numeric.hasMatch()) {
        choices.clear();
        const int a = numeric.captured(1).toInt(), b = numeric.captured(2).toInt();
        if (qAbs(qint64(b) - qint64(a)) > 100)
            return {};
        for (int i = a; a <= b ? i <= b : i >= b; i += a <= b ? 1 : -1)
            choices.append(QString::number(i));
    }
    QStringList result;
    for (const auto &choice : choices) {
        result += expand(glob.left(start) + choice + glob.mid(end + 1), depth + 1);
        if (result.size() > 128)
            return {};
    }
    return result;
}
inline bool matches(QString pattern, const QString &relative) {
    if (pattern.startsWith('/'))
        pattern.remove(0, 1);
    const auto target = pattern.contains('/') ? relative : QFileInfo(relative).fileName();
    for (const auto &glob : expand(pattern)) {
#ifdef Q_OS_WIN
        const auto options = QRegularExpression::CaseInsensitiveOption;
#else
        const auto options = QRegularExpression::NoPatternOption;
#endif
        if (QRegularExpression(regexGlob(glob), options).match(target).hasMatch())
            return true;
    }
    return false;
}
inline Settings load(const QString &path) {
    Settings result;
    QStringList configurations;
    auto directory = QFileInfo(path).absoluteDir();
    for (int depth = 0; depth < 64; ++depth) {
        const auto name = directory.filePath(".editorconfig");
        QFile file(name);
        bool root = false;
        if (file.exists()) {
            if (file.size() > 65536) {
                result.warnings.append("Oversized EditorConfig: " + name);
            } else if (file.open(QIODevice::ReadOnly)) {
                const auto text = QString::fromUtf8(file.readAll());
                configurations.prepend(name);
                QString section;
                for (const auto &line : text.split('\n')) {
                    const auto trimmed = line.trimmed();
                    if (trimmed.startsWith('['))
                        section = trimmed;
                    if (section.isEmpty() && trimmed.toLower() == "root=true")
                        root = true;
                    if (section.isEmpty() &&
                        QRegularExpression("^root\\s*=\\s*true$", QRegularExpression::CaseInsensitiveOption)
                            .match(trimmed)
                            .hasMatch())
                        root = true;
                }
            }
        }
        if (root || !directory.cdUp())
            break;
    }
    for (const auto &name : configurations) {
        QFile file(name);
        if (!file.open(QIODevice::ReadOnly))
            continue;
        bool active = false;
        const auto relative = QFileInfo(name).dir().relativeFilePath(path);
        for (const auto &line : QString::fromUtf8(file.readAll()).split('\n')) {
            const auto trimmed = line.trimmed();
            if (trimmed.isEmpty() || trimmed.startsWith('#') || trimmed.startsWith(';'))
                continue;
            if (trimmed.startsWith('[') && trimmed.endsWith(']')) {
                active = matches(trimmed.mid(1, trimmed.size() - 2), relative);
                continue;
            }
            if (!active)
                continue;
            const int separator = trimmed.indexOf('=');
            if (separator < 1)
                continue;
            const auto key = trimmed.left(separator).trimmed().toLower(),
                       value = trimmed.mid(separator + 1).trimmed().toLower();
            if (value == "unset") {
                result.values.remove(key);
                result.sources.remove(key);
            } else {
                result.values.insert(key, value);
                result.sources.insert(key, name);
            }
        }
    }
    return result;
}
} // namespace EditorConfig
