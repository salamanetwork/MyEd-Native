#pragma once

#include <QSyntaxHighlighter>
#include <QMap>
#include <QSettings>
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

inline const QList<SyntaxDefinition> &additionalBuiltInSyntax() {
    static const QList<SyntaxDefinition> definitions{
        {"ruby", "Ruby", "#", "=begin", "=end", {"rb", "rake", "gemspec"},
            QStringLiteral("BEGIN END alias and begin break case class def defined do else elsif end ensure false for if in module next nil not or redo rescue retry return self super then true undef unless until when while yield").split(' ')},
        {"rust", "Rust", "//", "/*", "*/", {"rs"},
            QStringLiteral("as async await break const continue crate dyn else enum extern false fn for if impl in let loop match mod move mut pub ref return self Self static struct super trait true type unsafe use where while").split(' ')},
        {"go", "Go", "//", "/*", "*/", {"go"},
            QStringLiteral("break case chan const continue default defer else fallthrough for func go goto if import interface map package range return select struct switch type var true false nil iota").split(' ')},
        {"typescript", "TypeScript", "//", "/*", "*/", {"ts", "tsx"},
            QStringLiteral("abstract any as async await boolean break case catch class const constructor continue declare default delete do else enum export extends false finally for from function get if implements import in infer instanceof interface is keyof let module namespace never new null number object of private protected public readonly require return set static string super switch symbol this throw true try type typeof undefined unique unknown var void while yield").split(' ')},
        {"java", "Java", "//", "/*", "*/", {"java"},
            QStringLiteral("abstract assert boolean break byte case catch char class const continue default do double else enum extends final finally float for if implements import instanceof int interface long native new null package private protected public return short static strictfp super switch synchronized this throw throws transient true false try void volatile while").split(' ')},
        {"sql", "SQL", "--", "/*", "*/", {"sql"},
            QStringLiteral("SELECT FROM WHERE JOIN LEFT RIGHT INNER OUTER ON INSERT INTO VALUES UPDATE SET DELETE CREATE TABLE DROP ALTER INDEX PRIMARY KEY FOREIGN REFERENCES NULL NOT AND OR AS GROUP BY ORDER HAVING LIMIT DISTINCT UNION ALL BEGIN END COMMIT ROLLBACK select from where join on insert into values update set delete create table null not and or as group by order limit").split(' ')},
        {"bash", "Bash", "#", "", "", {"sh", "bash"},
            QStringLiteral("if then else elif fi case esac for while do done in function select until time export local readonly return break continue source").split(' ')},
        {"powershell", "PowerShell", "#", "<#", "#>", {"ps1", "psm1", "psd1"},
            QStringLiteral("function param begin process end if elseif else foreach for while do until switch try catch finally throw return break continue filter class enum using").split(' ')},
        {"yaml", "YAML", "#", "", "", {"yaml", "yml"},
            QStringLiteral("true false null yes no on off").split(' ')},
        {"toml", "TOML", "#", "", "", {"toml"},
            QStringLiteral("true false").split(' ')},
        {"css", "CSS", "", "/*", "*/", {"css"},
            QStringLiteral("important inherit initial unset auto none block flex grid relative absolute fixed sticky").split(' ')},
        {"html", "HTML", "", "<!--", "-->", {"html", "htm"},
            QStringLiteral("doctype html head body title meta link script style div span input button form section article").split(' ')},
        {"cmake", "CMake", "#", "#[[", "]]", {"cmake"},
            QStringLiteral("cmake_minimum_required project set unset option if elseif else endif foreach endforeach function endfunction macro endmacro find_package add_library add_executable target_link_libraries target_include_directories install include message return").split(' ')},
        {"javascript", "JavaScript", "//", "/*", "*/", {"js", "mjs", "cjs", "jsx"},
            QStringLiteral("as async await break case catch class const continue debugger default delete do else export extends false finally for from function get if import in instanceof let new null of return set static super switch this throw true try typeof undefined var void while with yield").split(' ')}
    };
    return definitions;
}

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
    for (const auto &builtIn : additionalBuiltInSyntax())
        if (builtIn.name.compare(definition.name, Qt::CaseInsensitive) == 0) return false;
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
    explicit Syntax(QTextDocument *document) : QSyntaxHighlighter(document) { refreshColors(); }
    void setLanguage(const QString &language) { kind = language;refreshColors();rehighlight(); }
    void refreshColors(){QSettings s;for(const auto &name:QStringList{"key","value","comment","function","number","type"})colorOverrides[name]=s.value("syntax/"+name).value<QColor>();}
    static QStringList keywords(const QString &kind) {
        if (kind == "C/C++") return QStringLiteral("alignas auto bool break case catch char class concept const constexpr continue co_await co_return co_yield decltype default delete do double else enum explicit extern float for friend if inline int long namespace new noexcept nullptr operator private protected public requires return short signed sizeof static struct switch template this throw try typedef typename union unsigned using virtual void volatile while").split(' ');
        if (kind == "Python") return QStringLiteral("and as assert async await break class continue def del elif else except False finally for from global if import in is lambda None nonlocal not or pass raise return True try while with yield").split(' ');
        if (kind == "Perl") return QStringLiteral("my our local sub use require if elsif else unless while foreach for last next return package print say die warn").split(' ');
        if (syntaxDefinitions().contains(kind)) return syntaxDefinitions().value(kind).keywords;
        for (const auto &definition : additionalBuiltInSyntax())
            if (definition.name == kind) return definition.keywords;
        if (kind == "JSON") return {"true", "false", "null"};
        return {};
    }
protected:
    void highlightBlock(const QString &line) override {
        setCurrentBlockState(0);
        if (kind == "Text") return;
        const bool dark = qApp->palette().color(QPalette::Base).lightness() < 128;
        const auto selectedColor=[this](const QString &name,const QColor &fallback){const auto c=colorOverrides.value(name);return c.isValid()?c:fallback;};
        const QColor key=selectedColor("key",QColor(dark ? "#9fb9ff" : "#4332aa"));
        const QColor value=selectedColor("value",QColor(dark ? "#b4d997" : "#246330"));
        const QColor comment=selectedColor("comment",QColor(dark ? "#a5aeb8" : "#596573"));
        auto apply = [&](const QRegularExpression &pattern, const QColor &color) {
            auto matches = pattern.globalMatch(line);
            while (matches.hasNext()) {
                const auto m = matches.next();
                setFormat(m.capturedStart(), m.capturedLength(), color);
            }
        };
        if(kind=="Git Ignore"){
            if(line.startsWith('#')){setFormat(0,line.size(),comment);return;}
            if(line.startsWith('!'))setFormat(0,1,key);
            for(int i=0;i<line.size();++i){if(line[i]=='\\'&&i+1<line.size()){setFormat(i,2,value);++i;continue;}if(line[i]=='*'||line[i]=='?'||line[i]=='/'||line[i]=='['||line[i]==']')setFormat(i,1,key);}
            return;
        }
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
        const auto functionColor=selectedColor("function",key);
        apply(QRegularExpression(R"(\b[A-Za-z_][A-Za-z_0-9]*(?=\s*\())"),functionColor);
        const auto reserved = keywords(kind);
        auto tokens = words.globalMatch(line);
        while (tokens.hasNext()) {
            const auto word = tokens.next();
            if (reserved.contains(word.captured())) setFormat(word.capturedStart(), word.capturedLength(), key);
        }
        apply(numbers, selectedColor("number",key));
        auto plugin = syntaxDefinitions().value(kind);
        for (const auto &definition : additionalBuiltInSyntax())
            if (definition.name == kind) { plugin = definition; break; }
        const auto blockStart = kind == "C/C++" ? QString("/*") : plugin.blockStart;
        const auto blockEnd = kind == "C/C++" ? QString("*/") : plugin.blockEnd;
        const auto lineComment = kind == "C/C++" ? QString("//")
            : kind == "Python" || kind == "Perl" ? QString("#") : plugin.lineComment;
        // Ruby's block-comment directives only count at the beginning of a line.
        if (kind == "Ruby") {
            const auto directive = [&](const QString &token) {
                return line.startsWith(token) && (line.size() == token.size() || line.at(token.size()).isSpace());
            };
            if (previousBlockState() == 1 || directive(blockStart)) {
                setFormat(0, line.size(), comment);
                setCurrentBlockState(directive(blockEnd) ? 0 : 1);
                return;
            }
        }
        static const QRegularExpression rustCharacter(R"rx('(?:[^'\\]|\\(?:u\{[0-9a-fA-F_]+\}|x[0-9a-fA-F]{2}|.))')rx");
        for (qsizetype pos = 0; pos < line.size();) {
            if (kind == "Rust" && line.at(pos) == '\'') {
                const auto character = rustCharacter.match(line, pos, QRegularExpression::NormalMatch,
                    QRegularExpression::AnchorAtOffsetMatchOption);
                if (!character.hasMatch()) { ++pos; continue; }
                setFormat(pos, character.capturedLength(), value);
                pos = character.capturedEnd();
                continue;
            }
            const bool continued = pos == 0 && previousBlockState() == 1;
            if (kind != "Ruby" && !blockStart.isEmpty() && (continued || line.mid(pos, blockStart.size()) == blockStart)) {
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
            } else if (line[pos] == '"' || line[pos] == '\'' ||
                       (line[pos] == '`' && (kind == "Go" || kind == "JavaScript"))) {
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
    QMap<QString,QColor> colorOverrides;
    QString kind = "Text";
};
