#pragma once

#include <QSyntaxHighlighter>
#include <QMap>
#include <QFile>
#include <QDir>
#include <QStandardPaths>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QApplication>
#include <QPalette>

struct SyntaxDefinition {
    QString id, name, lineComment, blockStart, blockEnd;
    QStringList extensions, keywords;
};

inline QMap<QString, SyntaxDefinition> &syntaxDefinitions() {
    static QMap<QString, SyntaxDefinition> definitions;
    return definitions;
}

inline bool parseSyntaxDefinition(const QJsonObject &object, SyntaxDefinition &definition) {
    definition = {};
    definition.id = object.value("id").toString();
    definition.name = object.value("name").toString().trimmed();
    definition.lineComment = object.value("lineComment").toString();
    definition.blockStart = object.value("blockCommentStart").toString();
    definition.blockEnd = object.value("blockCommentEnd").toString();
    static const QRegularExpression idPattern(R"(^[a-z][a-z0-9_-]{0,63}$)");
    static const QRegularExpression extensionPattern(R"(^[a-z0-9_+-]{1,32}$)");
    if (object.value("schemaVersion").toInt() != 1 || !idPattern.match(definition.id).hasMatch() ||
        definition.name.isEmpty() || definition.name.size() > 80 ||
        QStringList{"Text", "Markdown", "JSON", "XML", "C/C++", "Python", "Perl"}.contains(definition.name, Qt::CaseInsensitive) ||
        definition.blockStart.isEmpty() != definition.blockEnd.isEmpty()) return false;
    for (const auto &entry : object.value("extensions").toArray()) {
        const auto extension = entry.toString().toLower();
        if (!extensionPattern.match(extension).hasMatch()) return false;
        definition.extensions.append(extension);
    }
    for (const auto &entry : object.value("keywords").toArray()) {
        if (!entry.isString() || entry.toString().isEmpty()) return false;
        definition.keywords.append(entry.toString());
    }
    return !definition.extensions.isEmpty();
}

inline QJsonObject readSyntaxFile(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 128 * 1024) return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}

inline QDir syntaxDirectory() {
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation) + "/syntax");
}

inline void loadSyntaxDefinitions() {
    syntaxDefinitions().clear();
    const auto directory = syntaxDirectory();
    for (const auto &name : directory.entryList({"*.json"}, QDir::Files)) {
        SyntaxDefinition definition;
        if (parseSyntaxDefinition(readSyntaxFile(directory.filePath(name)), definition))
            syntaxDefinitions().insert(definition.name, definition);
    }
}

class Syntax : public QSyntaxHighlighter {
public:
    explicit Syntax(QTextDocument *document) : QSyntaxHighlighter(document) {}
    void setLanguage(const QString &language) { kind = language; rehighlight(); }
    static QStringList keywords(const QString &kind) {
        if (kind == "C/C++") return QStringLiteral("alignas auto bool break case catch char class concept const constexpr continue co_await co_return co_yield decltype default delete do double else enum explicit extern float for friend if inline int long namespace new noexcept nullptr operator private protected public requires return short signed sizeof static struct switch template this throw try typedef typename union unsigned using virtual void volatile while").split(' ');
        if (kind == "Python") return QStringLiteral("and as assert async await break class continue def del elif else except False finally for from global if import in is lambda None nonlocal not or pass raise return True try while with yield").split(' ');
        if (kind == "Perl") return QStringLiteral("my our local sub use require if elsif else unless while foreach for last next return package print say die warn").split(' ');
        if (syntaxDefinitions().contains(kind)) return syntaxDefinitions().value(kind).keywords;
        if (kind == "JSON") return {"true", "false", "null"};
        return {};
    }
protected:
    void highlightBlock(const QString &line) override {
        setCurrentBlockState(0);
        if (kind == "Text") return;
        const bool dark = qApp->palette().color(QPalette::Base).lightness() < 128;
        const QColor key(dark ? "#9fb9ff" : "#4332aa");
        const QColor value(dark ? "#b4d997" : "#246330");
        const QColor comment(dark ? "#a5aeb8" : "#596573");
        auto apply = [&](const QRegularExpression &pattern, const QColor &color) {
            auto matches = pattern.globalMatch(line);
            while (matches.hasNext()) {
                const auto m = matches.next();
                setFormat(m.capturedStart(), m.capturedLength(), color);
            }
        };
        if (kind == "Markdown") {
            apply(QRegularExpression(R"(^\s{0,3}#{1,6}\s.*$)"), key);
            apply(QRegularExpression(R"(`[^`]+`|\[[^\]]+\]\([^)]+\))"), value);
            return;
        }
        if (kind == "XML") {
            apply(QRegularExpression(R"(</?[\w:.-]+|/?>|\b[\w:.-]+(?=\s*=))"), key);
            apply(QRegularExpression(R"rx("[^"]*"|'[^']*')rx"), value);
            return;
        }
        static const QRegularExpression words(R"(\b[A-Za-z_][A-Za-z_0-9]*\b)");
        static const QRegularExpression numbers(R"(\b\d+(?:\.\d+)?\b)");
        const auto reserved = keywords(kind);
        auto tokens = words.globalMatch(line);
        while (tokens.hasNext()) {
            const auto word = tokens.next();
            if (reserved.contains(word.captured())) setFormat(word.capturedStart(), word.capturedLength(), key);
        }
        apply(numbers, key);
        const auto plugin = syntaxDefinitions().value(kind);
        const auto blockStart = kind == "C/C++" ? QString("/*") : plugin.blockStart;
        const auto blockEnd = kind == "C/C++" ? QString("*/") : plugin.blockEnd;
        const auto lineComment = kind == "C/C++" ? QString("//")
            : kind == "Python" || kind == "Perl" ? QString("#") : plugin.lineComment;
        for (qsizetype pos = 0; pos < line.size();) {
            const bool continued = pos == 0 && previousBlockState() == 1;
            if (!blockStart.isEmpty() && (continued || line.mid(pos, blockStart.size()) == blockStart)) {
                const auto end = line.indexOf(blockEnd, continued ? pos : pos + blockStart.size());
                if (end < 0) {
                    setFormat(pos, line.size() - pos, comment);
                    setCurrentBlockState(1);
                    break;
                }
                setFormat(pos, end + blockEnd.size() - pos, comment);
                pos = end + blockEnd.size();
            } else if (!lineComment.isEmpty() && line.mid(pos, lineComment.size()) == lineComment) {
                setFormat(pos, line.size() - pos, comment);
                break;
            } else if (line[pos] == '"' || line[pos] == '\'') {
                const auto quote = line[pos];
                const auto start = pos++;
                while (pos < line.size()) {
                    const auto character = line[pos++];
                    if (character == quote) break;
                    if (character == '\\' && pos < line.size()) ++pos;
                }
                setFormat(start, pos - start, value);
            } else {
                ++pos;
            }
        }
        if (line.isEmpty() && !blockStart.isEmpty() && previousBlockState() == 1) setCurrentBlockState(1);
    }
private:
    QString kind = "Text";
};
