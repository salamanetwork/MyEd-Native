#include <QDirIterator>
#include <QElapsedTimer>
#include <QMouseEvent>
#include <QToolTip>
#include <QScrollBar>
#include <QScrollArea>
#include <QScreen>
#include <QListView>
#include <QStandardItemModel>
#include <QMap>
#include <QToolButton>
#include <QHBoxLayout>
#include <QPointer>
#include <QSet>
#include <QProcessEnvironment>
#include <QStyleHints>
#include <QToolBar>
#include "terminal.hpp"
#include <functional>
#include <memory>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFontDialog>
#include <QFormLayout>
#include <QHash>
#include <QPushButton>
#include <QSpinBox>
#include <QStyle>
#include <QStyleFactory>
#include <QTreeWidget>
#include <QLabel>
#include <QAbstractItemView>
#include <QCompleter>
#include <QDesktopServices>
#include <QFontDatabase>
#include <QKeyEvent>
#include <QPainter>
#include <QRegularExpression>
#include <QStringListModel>
#include <QSyntaxHighlighter>
#include <QTextBlock>
#include <QWheelEvent>
#include <QXmlStreamReader>
#include <QAction>
#include <QCloseEvent>
#include <QSignalBlocker>
#include <QSettings>
#include <QStringConverter>
#include <QTextCursor>
#include <QUrl>
#include <QApplication>
#include <QDir>
#include <QDockWidget>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFileSystemModel>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QListWidget>
#include <QMainWindow>
#include <QMenu>
#include <QKeySequence>
#include <QMenuBar>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QSaveFile>
#include <QSplitter>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTextBrowser>
#include <QTextDocument>
#include <QTimer>
#include <QTreeView>
#include <QVBoxLayout>

class CommandConsole : public QWidget {
public:
    explicit CommandConsole(QWidget *parent = nullptr) : QWidget(parent) {
        auto *layout = new QVBoxLayout(this);
        output.setReadOnly(true);
        output.document()->setMaximumBlockCount(4000);
        input.setPlaceholderText(tr("Enter a command"));
        layout->addWidget(&output);
        layout->addWidget(&input);
        process.setProcessChannelMode(QProcess::MergedChannels);
        connect(&input, &QLineEdit::returnPressed, this, [this] {
            if (run(input.text()))
                input.clear();
        });
        connect(&process, &QProcess::readyRead, this, [this] { drain(); });
        connect(&process, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
            drain();
            output.appendPlainText(status == QProcess::NormalExit
                ? tr("Exited with code %1").arg(code) : tr("Process stopped"));
            input.setEnabled(true);
            input.setFocus();
        });
        connect(&process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart) {
                output.appendPlainText(process.errorString());
                input.setEnabled(true);
            }
        });
    }

    bool run(const QString &command) {
        if (command.trimmed().isEmpty() || process.state() != QProcess::NotRunning)
            return false;
#ifdef Q_OS_WIN
        const auto shell = QStandardPaths::findExecutable(QStringLiteral("powershell.exe"));
        const QStringList arguments{QStringLiteral("-NoLogo"), QStringLiteral("-NoProfile"),
            QStringLiteral("-NonInteractive"), QStringLiteral("-Command"),
            QStringLiteral("[Console]::OutputEncoding = [Text.Encoding]::UTF8; ") + command};
#else
        const QString shell = QStringLiteral("/bin/sh");
        const QStringList arguments{QStringLiteral("-c"), command};
#endif
        if (shell.isEmpty()) {
            output.appendPlainText(tr("PowerShell could not be located."));
            return false;
        }
        decoder.resetState();
        output.appendPlainText(QStringLiteral("> ") + command);
        input.setEnabled(false);
        process.setWorkingDirectory(directory);
        process.start(shell, arguments, QIODevice::ReadOnly);
        return true;
    }

    void stop() { if (process.state() != QProcess::NotRunning) process.kill(); }
    void focusInput() { input.setFocus(); }
    QString directory;
    QProcess process;
    QPlainTextEdit output;

private:
    QLineEdit input;
    QStringDecoder decoder{QStringDecoder::Utf8};
    void drain() {
        auto cursor = output.textCursor();
        cursor.movePosition(QTextCursor::End);
        const QString text = decoder(process.readAll());
        cursor.insertText(text);
        output.setTextCursor(cursor);
    }
};

struct SyntaxDefinition {
    QString id, name, lineComment, blockStart, blockEnd;
    QStringList extensions, keywords;
};

static QMap<QString, SyntaxDefinition> &syntaxDefinitions() {
    static QMap<QString, SyntaxDefinition> definitions;
    return definitions;
}

static bool parseSyntaxDefinition(const QJsonObject &object, SyntaxDefinition &definition) {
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

static QJsonObject readSyntaxFile(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 128 * 1024) return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}

static QDir syntaxDirectory() {
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation) + "/syntax");
}

static void loadSyntaxDefinitions() {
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

static QString lspText(const QJsonValue &value) {
    if (value.isString()) return value.toString();
    if (value.isObject()) return value.toObject().value("value").toString();
    QStringList parts;
    for (const auto &part : value.toArray()) {
        const auto text = lspText(part);
        if (!text.isEmpty()) parts.append(text);
    }
    return parts.join("\n\n");
}

static QIcon codeIcon(QWidget *widget, int kind, bool completion) {
    const bool callable = completion ? kind == 2 || kind == 3 || kind == 4
                                     : kind == 6 || kind == 9 || kind == 12;
    const bool type = completion ? kind == 7 || kind == 8 || kind == 13 || kind == 22
                                 : kind == 5 || kind == 10 || kind == 11 || kind == 23;
    return widget->style()->standardIcon(callable ? QStyle::SP_CommandLink
        : type ? QStyle::SP_DirIcon : QStyle::SP_FileIcon);
}

class Editor : public QPlainTextEdit {
public:
    Editor(const QString &text, QWidget *parent) : QPlainTextEdit(text, parent) {
        auto font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
        font.setPointSize(14);
        setFont(font);
        setLineWrapMode(QPlainTextEdit::NoWrap);
        applyIndentSettings();
        gutter.setObjectName("lineNumberGutter");
        connect(this, &QPlainTextEdit::blockCountChanged, this, [this] { updateGutter(); });
        connect(this, &QPlainTextEdit::updateRequest, this, [this](const QRect &, int) { gutter.update(); if (!minimap.isHidden()) minimap.update(); });
        connect(this, &QPlainTextEdit::cursorPositionChanged, this, [this] { markLine(); });
        completion.setWidget(this);
        completion.setCaseSensitivity(Qt::CaseInsensitive);
        completion.setModel(&suggestions);
        completion.setCompletionRole(Qt::UserRole + 1);
        completion.setMaxVisibleItems(12);
        completion.popup()->setFont(font);
        completion.popup()->installEventFilter(this);
        completionDocs.setAutoFillBackground(true);
        completionDocs.setTextFormat(Qt::PlainText);
        completionDocs.setWordWrap(true);
        completionDocs.setAlignment(Qt::AlignTop | Qt::AlignLeading);
        completionDocs.setMargin(12);
        completionDocs.setWindowFlags(Qt::ToolTip | Qt::FramelessWindowHint);
        completionDocs.setAttribute(Qt::WA_ShowWithoutActivating);
        completionDocs.setAttribute(Qt::WA_TransparentForMouseEvents);
        connect(completion.popup()->selectionModel(), &QItemSelectionModel::currentChanged,
                this, [this](const QModelIndex &item) { showCompletionDocs(item); });
        signatureTip.setWindowFlags(Qt::ToolTip | Qt::FramelessWindowHint);
        signatureTip.setAttribute(Qt::WA_ShowWithoutActivating);
        signatureTip.setAttribute(Qt::WA_TransparentForMouseEvents);
        signatureTip.setTextFormat(Qt::RichText);
        signatureTip.setWordWrap(true);
        signatureTip.setAutoFillBackground(true);
        signatureTip.setMargin(10);
        viewport()->setMouseTracking(true);
        hoverTimer.setSingleShot(true);
        hoverTimer.setInterval(420);
        connect(&hoverTimer, &QTimer::timeout, this, [this] {
            if (hoverToken >= 0 && inspectSymbol && QSettings().value("editor/symbolHover", true).toBool())
                inspectSymbol(this, hoverToken, false, false);
        });
        connect(&completion, QOverload<const QString &>::of(&QCompleter::activated), this,
                [this](const QString &word) {
                    auto cursor = textCursor();
                    const auto prefix = completionPrefix();
                    cursor.setPosition(cursor.position() - prefix.size(), QTextCursor::KeepAnchor);
                    cursor.insertText(word);
                    setTextCursor(cursor);
                });
        completionTimer.setSingleShot(true);
        completionTimer.setInterval(20);
        connect(&completionTimer, &QTimer::timeout, this, [this] {
            if (hasFocus() && !textCursor().hasSelection() && semanticCompletion) semanticCompletion(this);
        });
        highlighter = new Syntax(document());
        updateGutter();
        markLine();
    }

    ~Editor() override { completion.popup()->removeEventFilter(this); }

    void setLanguage(const QString &kind) {
        editorLanguage = kind;
        highlighter->setLanguage(kind);
        suggestions.clear();
    }

    void adjustZoom(int amount) {
        const int next = qBound(-6, zoom + amount, 24);
        if (next != zoom) zoomIn(next - zoom);
        zoom = next;
        applyIndentSettings();
        updateGutter();
    }

    void setDirection(Qt::LayoutDirection direction) {
        auto option = document()->defaultTextOption();
        option.setTextDirection(direction);
        document()->setDefaultTextOption(option);
        viewport()->update();
    }

    void applyFont(QFont font) {
        font.setPointSize(qMax(6, font.pointSize() + zoom));
        setFont(font);
        applyIndentSettings();
        updateGutter();
    }

    void applyIndentSettings() {
        QSettings settings;
        indentWidth = qBound(1, settings.value("editor/indentWidth", 4).toInt(), 8);
        useSpaces = settings.value("editor/indentSpaces", true).toBool();
        autoIndent = settings.value("editor/autoIndent", true).toBool();
        blankDedent = settings.value("editor/pythonBlankDedent", true).toBool();
        setTabStopDistance(fontMetrics().horizontalAdvance(' ') * indentWidth);
    }

    void convertIndentation(bool spaces) {
        auto cursor = textCursor();
        const bool selected = cursor.hasSelection();
        editIndentLines(cursor, !selected, [this, spaces](const QString &old) {
            const int width = indentationColumns(old);
            return spaces ? QString(width, ' ')
                          : QString(width / indentWidth, '\t') + QString(width % indentWidth, ' ');
        });
    }

    QString completionPrefix() const {
        const auto cursor = textCursor();
        const auto left = cursor.block().text().left(cursor.positionInBlock());
        static const QRegularExpression token(R"([\p{L}\p{N}_]+$)");
        return token.match(left).captured();
    }

    void presentCompletions(const QStringList &server = {}) {
        if (!hasFocus() || isReadOnly() || textCursor().hasSelection()) return;
        const auto prefix = completionPrefix();
        const QSettings options;
        auto words = server;
        const auto cursor = textCursor();
        const auto left = cursor.block().text().left(cursor.positionInBlock() - prefix.size());
        const bool member = left.endsWith('.') || left.endsWith("->") || left.endsWith("::");
        if (!member && !prefix.isEmpty()) {
            if (options.value("editor/keywordCompletion", true).toBool()) words += Syntax::keywords(editorLanguage);
            if (options.value("editor/wordCompletion", true).toBool()) {
                static const QRegularExpression identifier(R"([\p{L}_][\p{L}\p{N}_]*)");
                const int start = qMax(0, cursor.position() - 4096);
                QTextCursor nearby(document());
                nearby.setPosition(start);
                nearby.setPosition(qMin(document()->characterCount() - 1, cursor.position() + 2048),
                    QTextCursor::KeepAnchor);
                const auto text = nearby.selectedText();
                auto matches = identifier.globalMatch(text);
                while (matches.hasNext()) words.append(matches.next().captured());
            }
            if (workspaceCompletions) words += workspaceCompletions(editorLanguage);
        }
        QStringList matched;
        QSet<QString> seen;
        for (const auto &word : words) {
            if (word == prefix || !word.startsWith(prefix, Qt::CaseInsensitive) || seen.contains(word)) continue;
            seen.insert(word);
            matched.append(word);
            if (matched.size() == 100) break;
        }
        words = matched;
        suggestions.clear();
        for (const auto &word : words) {
            const auto item = completionItems.value(word);
            const auto label = item.value("label").toString().trimmed();
            const auto detail = item.value("detail").toString().trimmed();
            auto *row = new QStandardItem(label.isEmpty() ? word : label);
            if (!detail.isEmpty() && !row->text().contains(detail) && !detail.contains('\n'))
                row->setText(row->text() + "  ·  " + detail);
            row->setIcon(codeIcon(this, item.value("kind").toInt(), true));
            row->setData(word, Qt::UserRole + 1);
            row->setData((detail + "\n\n" + lspText(item.value("documentation"))).trimmed(), Qt::UserRole + 2);
            suggestions.appendRow(row);
        }
        completion.setCompletionPrefix(prefix);
        if (!completion.completionCount()) { completion.popup()->hide(); return; }
        auto rect = cursorRect();
        const auto *availableScreen = screen();
        rect.setWidth(qMin(620, availableScreen ? availableScreen->availableGeometry().width() * 55 / 100 : 620));
        completion.popup()->setFont(font());
        completion.complete(rect);
        if (options.value("editor/selectFirstCompletion", true).toBool()) {
            const auto first = completion.completionModel()->index(0, 0);
            completion.popup()->setCurrentIndex(first);
            showCompletionDocs(first);
        }
    }

    void hideSignature() { signatureTip.hide(); }
    void showSignature(const QString &html) {
        const auto point = viewport()->mapToGlobal(cursorRect().topLeft());
        const auto *display = QGuiApplication::screenAt(point);
        if (!display) return;
        const auto bounds = display->availableGeometry();
        const int width = qMin(550, bounds.width());
        signatureTip.setText(html);
        signatureTip.resize(width, qBound(46, signatureTip.heightForWidth(width), 245));
        int y = point.y() - signatureTip.height() - 6;
        if (y < bounds.top()) y = point.y() + cursorRect().height() + 6;
        signatureTip.move(qBound(bounds.left(), point.x(), bounds.right() - width + 1), y);
        signatureTip.show();
    }
    quint64 completionGeneration = 0;
    QHash<QString, QJsonObject> completionItems;
    std::function<void(Editor *, int, bool, bool)> inspectSymbol;
    void displayHover(int position, const QString &text) {
        if (hoverToken != position || text.isEmpty() || !viewport()->underMouse() ||
            completion.popup()->isVisible()) return;
        QToolTip::showText(viewport()->mapToGlobal(hoverPoint), text.left(2500).toHtmlEscaped()
            .replace('\n', "<br>"), viewport());
    }

    std::function<void(Editor *)> semanticCompletion;
    std::function<QStringList(const QString &)> workspaceCompletions;

    void setMinimapVisible(bool visible) {
        minimap.setVisible(visible);
        updateGutter();
    }
    void refreshSyntax() { highlighter->rehighlight(); markLine(); }

    int zoom = 0;

protected:
    void resizeEvent(QResizeEvent *event) override {
        QPlainTextEdit::resizeEvent(event);
        updateGutter();
    }

    void wheelEvent(QWheelEvent *event) override {
        if (event->modifiers().testFlag(Qt::ControlModifier) && event->angleDelta().y()) {
            adjustZoom(event->angleDelta().y() > 0 ? 1 : -1);
            event->accept();
        } else QPlainTextEdit::wheelEvent(event);
    }

    bool eventFilter(QObject *object, QEvent *event) override {
        if (object == completion.popup() && event->type() == QEvent::Hide) completionDocs.hide();
        return QPlainTextEdit::eventFilter(object, event);
    }
    void mouseMoveEvent(QMouseEvent *event) override {
        updateHover(event->position().toPoint(), event->modifiers());
        QPlainTextEdit::mouseMoveEvent(event);
    }
    void mousePressEvent(QMouseEvent *event) override {
        updateHover(event->position().toPoint(), event->modifiers());
        if (inspectSymbol && hoverToken >= 0 && event->button() == Qt::LeftButton &&
            event->modifiers().testFlag(Qt::ControlModifier)) {
            hoverTimer.stop();
            QToolTip::hideText();
            inspectSymbol(this, hoverToken, true, event->modifiers().testFlag(Qt::ShiftModifier));
            event->accept();
            return;
        }
        QPlainTextEdit::mousePressEvent(event);
    }
    void leaveEvent(QEvent *event) override {
        hoverToken = -1;
        hoverTimer.stop();
        QToolTip::hideText();
        viewport()->setCursor(Qt::IBeamCursor);
        QPlainTextEdit::leaveEvent(event);
    }

    void focusOutEvent(QFocusEvent *event) override {
        if (!completion.popup()->isVisible()) hideSignature();
        QPlainTextEdit::focusOutEvent(event);
    }

    void keyPressEvent(QKeyEvent *event) override {
        if (event->key() != Qt::Key_Up && event->key() != Qt::Key_Down) {
            ++completionGeneration;
            completionTimer.stop();
        }
        if (event->key() == Qt::Key_Escape) hideSignature();
        if (completion.popup()->isVisible()) {
            switch (event->key()) {
            case Qt::Key_Enter: case Qt::Key_Return: case Qt::Key_Tab:
            case Qt::Key_Backtab: case Qt::Key_Escape:
                event->ignore();
                return;
            default: break;
            }
        }
        if (event->key() == Qt::Key_Space && event->modifiers() == Qt::ControlModifier) {
            presentCompletions();
            if (semanticCompletion) semanticCompletion(this);
            return;
        }
        const auto modifiers = event->modifiers();
        if (!isReadOnly() && (modifiers & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) == Qt::NoModifier
            && event->text().size() == 1 && typeDelimiter(event->text().at(0))) {
            completion.popup()->hide();
            return;
        }
        if (!isReadOnly() && autoIndent && (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)
            && (modifiers == Qt::NoModifier || modifiers == Qt::KeypadModifier)) {
            insertAutoIndent();
            return;
        }
        const bool unindent = event->key() == Qt::Key_Backtab
                           || (event->key() == Qt::Key_Tab && modifiers == Qt::ShiftModifier);
        if (!isReadOnly() && (unindent || (event->key() == Qt::Key_Tab && modifiers == Qt::NoModifier))) {
            auto cursor = textCursor();
            if (unindent || cursor.hasSelection()) {
                editIndentLines(cursor, false, [this, unindent](const QString &old) {
                    if (unindent) return removeIndentLevel(old);
                    return old + (useSpaces ? QString(indentWidth, ' ') : QStringLiteral("\t"));
                });
            } else if (useSpaces) {
                const int column = indentationColumns(cursor.block().text().left(cursor.positionInBlock()));
                cursor.insertText(QString(indentWidth - column % indentWidth, ' '));
                setTextCursor(cursor);
            } else QPlainTextEdit::keyPressEvent(event);
            return;
        }
        if (!isReadOnly() && autoIndent && event->key() == Qt::Key_Backspace && modifiers == Qt::NoModifier) {
            auto cursor = textCursor();
            const auto prefix = cursor.block().text().left(cursor.positionInBlock());
            if (!cursor.hasSelection() && !prefix.isEmpty() && leadingIndent(prefix) == prefix) {
                cursor.movePosition(QTextCursor::StartOfBlock, QTextCursor::KeepAnchor);
                cursor.insertText(removeIndentLevel(prefix));
                setTextCursor(cursor);
                return;
            }
        }
        QPlainTextEdit::keyPressEvent(event);
        const auto typed = event->text();
        completionItems.clear();
        if (typed.isEmpty() || modifiers.testFlag(Qt::ControlModifier) || modifiers.testFlag(Qt::AltModifier)) return;
        completionTimer.stop();
        const auto last = typed.back();
        const auto cursor = textCursor();
        const auto left = cursor.block().text().left(cursor.positionInBlock() - completionPrefix().size());
        const bool member = left.endsWith('.') || left.endsWith("->") || left.endsWith("::");
        const auto settings = QSettings();
        if (settings.value("editor/automaticCompletion", true).toBool() &&
            (member || ((last.isLetterOrNumber() || last == '_') &&
             completionPrefix().size() >= qBound(1, settings.value("editor/completionChars", 2).toInt(), 3)))) {
            presentCompletions();
            completionTimer.start();
        } else completion.popup()->hide();
    }

private:
    QTimer completionTimer;
    int indentWidth = 4;
    bool useSpaces = true, autoIndent = true, blankDedent = true;
    QString editorLanguage;

    static QString leadingIndent(const QString &line) {
        qsizetype count = 0;
        while (count < line.size() && (line[count] == ' ' || line[count] == '\t')) ++count;
        return line.left(count);
    }

    int indentationColumns(const QString &text) const {
        int result = 0;
        for (const auto ch : text)
            result += ch == '\t' ? indentWidth - result % indentWidth : 1;
        return result;
    }

    QString removeIndentLevel(const QString &indent) const {
        const int current = indentationColumns(indent);
        if (!current) return indent;
        const int target = ((current - 1) / indentWidth) * indentWidth;
        int column = 0;
        qsizetype pos = 0;
        for (; pos < indent.size(); ++pos) {
            const int next = column + (indent[pos] == '\t' ? indentWidth - column % indentWidth : 1);
            if (next > target) break;
            column = next;
        }
        return indent.left(pos) + QString(target - column, ' ');
    }

    void editIndentLines(QTextCursor selection, bool all,
                         const std::function<QString(const QString &)> &edit) {
        const bool selected = selection.hasSelection();
        const bool reverse = selection.anchor() > selection.position();
        const int first = all ? 0 : selection.selectionStart();
        const int last = all ? document()->characterCount() - 1 : selection.selectionEnd();
        auto block = document()->findBlock(first);
        const auto end = document()->findBlock(selected && last > first ? last - 1 : last);
        const int lastBlock = end.blockNumber();
        const int firstBlock = block.blockNumber();
        QTextCursor work(document());
        work.beginEditBlock();
        for (; block.isValid() && block.blockNumber() <= lastBlock; block = block.next()) {
            const auto old = leadingIndent(block.text());
            const auto next = edit(old);
            if (next == old) continue;
            work.setPosition(block.position());
            work.setPosition(block.position() + old.size(), QTextCursor::KeepAnchor);
            work.insertText(next);
        }
        work.endEditBlock();
        if (selected) {
            const auto start = document()->findBlockByNumber(firstBlock);
            const auto finish = document()->findBlockByNumber(lastBlock);
            const int a = start.position(), b = finish.position() + finish.length() - 1;
            selection.setPosition(reverse ? b : a);
            selection.setPosition(reverse ? a : b, QTextCursor::KeepAnchor);
        }
        setTextCursor(selection);
    }

    bool braceLanguage() const {
        return QStringList{"C/C++", "Java", "JavaScript", "TypeScript", "C#", "Rust", "Go", "GLSL", "Perl", "JSON"}
            .contains(editorLanguage, Qt::CaseInsensitive);
    }

    bool typeDelimiter(QChar character) {
        const QString opens = "([{", closes = ")]}";
        const auto opening = opens.indexOf(character), closing = closes.indexOf(character);
        if (opening < 0 && closing < 0) return false;
        const QSettings settings;
        auto cursor = textCursor();
        const auto line = cursor.block().text();
        const auto prefix = line.left(cursor.positionInBlock());
        const auto suffix = line.mid(cursor.positionInBlock());
        const bool pair = settings.value("editor/pair" + QString(character == '(' || character == ')' ? "Parens"
            : character == '[' || character == ']' ? "Squares" : "Braces"), false).toBool();
        if (closing >= 0) {
            const bool skip = pair && !cursor.hasSelection() && suffix.startsWith(character);
            if (character == '}' && braceLanguage() && autoIndent && !cursor.hasSelection() &&
                prefix == leadingIndent(prefix) && !prefix.isEmpty() && !skip &&
                settings.value("editor/braceIndent", true).toBool()) {
                cursor.beginEditBlock();
                cursor.movePosition(QTextCursor::StartOfBlock, QTextCursor::KeepAnchor);
                cursor.insertText(removeIndentLevel(prefix) + character);
                cursor.endEditBlock();
            } else if (skip) cursor.movePosition(QTextCursor::Right);
            else return false;
        } else {
            QString placement;
            if (character == '{' && braceLanguage() && !cursor.hasSelection() && suffix.trimmed().isEmpty()) {
                const auto style = settings.value("editor/braceStyle", "asTyped").toString();
                const auto header = prefix.trimmed();
                if (style == "allman" && (header.endsWith(')') || header == "else" || header == "try" || header == "do"))
                    placement = "\n" + leadingIndent(prefix);
            }
            if (!pair && placement.isEmpty()) return false;
            const auto selected = cursor.selectedText();
            cursor.beginEditBlock();
            cursor.insertText(placement + character + selected);
            if (pair) {
                const int inner = cursor.position();
                cursor.insertText(QString(closes.at(opening)));
                cursor.setPosition(inner);
            }
            cursor.endEditBlock();
        }
        setTextCursor(cursor);
        return true;
    }

    void insertAutoIndent() {
        auto cursor = textCursor();
        cursor.beginEditBlock();
        if (cursor.hasSelection()) cursor.removeSelectedText();
        const auto line = cursor.block().text();
        const auto prefix = line.left(cursor.positionInBlock());
        const auto indentation = leadingIndent(prefix);
        auto next = indentation;
        const bool python = editorLanguage == "Python";
        if (python && blankDedent && !indentation.isEmpty() && line == indentation) {
            // The previous line is already blank; a second Enter leaves one scope.
            cursor.movePosition(QTextCursor::StartOfBlock, QTextCursor::KeepAnchor);
            cursor.removeSelectedText();
            next = removeIndentLevel(indentation);
        } else if (python && prefix != indentation) {
            static const QRegularExpression suite(QStringLiteral(
                R"(^\s*(?:async\s+)?(?:if|elif|else|for|while|try|except\*?|finally|with|def|class|match|case)\b)"));
            // Mask quoted text and comments before checking the last significant character.
            static const QRegularExpression fragments(QStringLiteral(R"PY("(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*'|#.*$)PY"));
            auto statement = prefix;
            statement.remove(fragments);
            const auto trimmed = statement.trimmed();
            // A suite header ends in a colon outside a same-line bracket continuation.
            int nesting = 0;
            for (const auto ch : trimmed) {
                if (ch == '(' || ch == '[' || ch == '{') ++nesting;
                if (ch == ')' || ch == ']' || ch == '}') --nesting;
            }
            if (trimmed.endsWith(':') && nesting <= 0 &&
                (suite.match(trimmed).hasMatch() || trimmed.startsWith(')') || trimmed.startsWith(']')))
                next += useSpaces ? QString(indentWidth, ' ') : QStringLiteral("\t");
        }
        const auto suffix = line.mid(prefix.size()).trimmed();
        const bool braceScope = braceLanguage() && prefix.trimmed().endsWith('{') &&
            QSettings().value("editor/braceIndent", true).toBool();
        if (braceScope) next += useSpaces ? QString(indentWidth, ' ') : QStringLiteral("\t");
        cursor.insertText("\n" + next);
        if (braceScope && suffix.startsWith('}')) {
            const int inner = cursor.position();
            cursor.insertText("\n" + indentation);
            cursor.setPosition(inner);
        }
        cursor.endEditBlock();
        setTextCursor(cursor);
    }

    class Gutter : public QWidget {
    public:
        explicit Gutter(Editor *editor) : QWidget(editor), owner(editor) {}
    protected:
        void paintEvent(QPaintEvent *) override { owner->paintNumbers(this); }
    private:
        Editor *owner;
    };
    class Minimap : public QWidget {
    public:
        explicit Minimap(Editor *editor) : QWidget(editor), editor(editor) { hide(); }
    protected:
        void paintEvent(QPaintEvent *) override {
            QPainter painter(this);
            painter.fillRect(rect(), palette().alternateBase());
            const int count = editor->blockCount();
            const int rows = qMin(count, qMax(1, height() / 2));
            painter.setPen(palette().color(QPalette::PlaceholderText));
            for (int row = 0; row < rows; ++row) {
                const auto block = editor->document()->findBlockByNumber(int(qint64(row) * count / rows));
                const auto text = block.text().left(150);
                const int indent = text.size() - text.trimmed().size();
                if (text.trimmed().isEmpty()) continue;
                const int y = row * height() / rows;
                const int start = qMin(width() - 6, 4 + indent / 2);
                painter.drawLine(start, y, qMin(width() - 4, start + int(text.trimmed().size()) / 2 + 1), y);
            }
            const auto bar = editor->verticalScrollBar();
            const int extent = qMax(1, bar->maximum() + bar->pageStep());
            const int top = int(qint64(height()) * bar->value() / extent);
            auto color = palette().color(QPalette::Highlight);
            color.setAlpha(75);
            painter.fillRect(0, top, width(), qMax(3, int(qint64(height()) * bar->pageStep() / extent)), color);
        }
        void mousePressEvent(QMouseEvent *event) override { scrollTo(event); }
        void mouseMoveEvent(QMouseEvent *event) override {
            if (event->buttons().testFlag(Qt::LeftButton)) scrollTo(event);
        }
    private:
        Editor *editor;
        void scrollTo(QMouseEvent *event) {
            auto *bar = editor->verticalScrollBar();
            bar->setValue(qRound(qBound(0.0, event->position().y() / qMax(1, height()), 1.0) * bar->maximum()));
        }
    };
    Gutter gutter{this};
    Minimap minimap{this};
    QStandardItemModel suggestions;
    QLabel completionDocs{this};
    QLabel signatureTip{this};
    QTimer hoverTimer;
    QPoint hoverPoint;
    int hoverToken = -1;
    void updateHover(const QPoint &point, Qt::KeyboardModifiers modifiers) {
        hoverPoint = point;
        auto cursor = cursorForPosition(point);
        const auto line = cursor.block().text();
        const auto column = cursor.positionInBlock();
        auto isIdentifier = [](QChar c) { return c.isLetterOrNumber() || c == '_'; };
        int start = column;
        while (start > 0 && isIdentifier(line.at(start - 1))) --start;
        int position = -1;
        if ((column < line.size() && isIdentifier(line.at(column))) ||
            (column > start && qAbs(cursorRect(cursor).x() - point.x()) <= fontMetrics().horizontalAdvance('M')))
            position = cursor.block().position() + start;
        viewport()->setCursor(position >= 0 && modifiers.testFlag(Qt::ControlModifier)
            ? Qt::PointingHandCursor : Qt::IBeamCursor);
        if (position == hoverToken) return;
        hoverToken = position;
        QToolTip::hideText();
        hoverTimer.stop();
        if (position >= 0) hoverTimer.start();
    }
    void showCompletionDocs(const QModelIndex &index) {
        if (!completion.popup()->isVisible() || !index.isValid() ||
            !QSettings().value("editor/completionDocs", true).toBool()) {
            completionDocs.hide();
            return;
        }
        const auto text = index.data(Qt::UserRole + 2).toString();
        completionDocs.setText(text.isEmpty() ? tr("No documentation for this suggestion.") : text.left(1800));
        const auto geometry = completion.popup()->frameGeometry();
        const auto *display = QGuiApplication::screenAt(geometry.center());
        if (!display) return;
        const auto bounds = display->availableGeometry();
        const int width = qMin(350, qMax(160, bounds.width() - geometry.width() - 16));
        completionDocs.resize(width, qBound(64, completionDocs.heightForWidth(width), 260));
        int x = geometry.right() + 6;
        if (x + width > bounds.right()) x = geometry.left() - width - 6;
        completionDocs.move(qMax(bounds.left(), x),
            qMax(bounds.top(), qMin(geometry.top(), bounds.bottom() - completionDocs.height())));
        completionDocs.show();
    }
    QCompleter completion;
    Syntax *highlighter;

    void updateGutter() {
        const auto width = 14 + fontMetrics().horizontalAdvance('9') * QString::number(blockCount()).size();
        const int mapWidth = minimap.isHidden() ? 0 : 86;
        if (viewportMargins().left() != width || viewportMargins().right() != mapWidth)
            setViewportMargins(width, 0, mapWidth, 0);
        const auto area = contentsRect();
        gutter.setGeometry(area.left(), area.top(), width, area.height());
        if (mapWidth) {
            minimap.setGeometry(viewport()->geometry().right() + 1, area.top(), mapWidth, viewport()->height());
            minimap.update();
        }
        gutter.update();
    }

    void paintNumbers(QWidget *target) {
        QPainter painter(target);
        painter.fillRect(target->rect(), palette().alternateBase());
        painter.setFont(font());
        auto block = firstVisibleBlock();
        while (block.isValid()) {
            const auto bounds = blockBoundingGeometry(block).translated(contentOffset());
            if (bounds.top() > target->height()) break;
            if (block.isVisible()) {
                const bool active = block.blockNumber() == textCursor().blockNumber();
                painter.setPen(palette().color(active ? QPalette::Text : QPalette::PlaceholderText));
                painter.drawText(0, int(bounds.top()), target->width() - 6, fontMetrics().height(),
                                 Qt::AlignRight, QString::number(block.blockNumber() + 1));
            }
            block = block.next();
        }
    }

    void markLine() {
        QTextEdit::ExtraSelection line;
        line.format.setBackground(palette().alternateBase());
        line.format.setProperty(QTextFormat::FullWidthSelection, true);
        line.cursor = textCursor();
        line.cursor.clearSelection();
        setExtraSelections({line});
        gutter.update();
    }
};

class Document : public QSplitter {
public:
    explicit Document(const QString &file, const QString &text) : path(file) {
        source = new Editor(text, this);
        preview = new QTextBrowser(this);
        preview->setOpenLinks(false);
        connect(preview, &QTextBrowser::anchorClicked, this, [](const QUrl &url) {
            if (url.scheme() == "https" || url.scheme() == "http") QDesktopServices::openUrl(url);
        });
        setLanguage(detect(path));
        previewRefresh.setSingleShot(true);
        previewRefresh.setInterval(150);
        connect(&previewRefresh, &QTimer::timeout, this, [this] { refresh(); });
        addWidget(source);
        addWidget(preview);
        if (!path.isEmpty())
            preview->document()->setBaseUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath() + '/'));
        preview->hide();
        connect(source, &QPlainTextEdit::textChanged, this, [this] {
            if (!preview->isHidden()) previewRefresh.start();
        });
    }
    static QString detect(const QString &path) {
        const auto ext = QFileInfo(path).suffix().toLower();
        if (!ext.isEmpty()) {
            for (const auto &definition : syntaxDefinitions())
                if (definition.extensions.contains(ext)) return definition.name;
        }
        if (QStringList{"md", "markdown", "mdown"}.contains(ext)) return "Markdown";
        if (QStringList{"edx", "edw", "json"}.contains(ext)) return "JSON";
        if (QStringList{"xml", "xsd", "svg"}.contains(ext)) return "XML";
        if (QStringList{"cpp", "cc", "c", "hpp", "h", "cxx", "hxx"}.contains(ext)) return "C/C++";
        if (ext == "py" || ext == "pyw" || ext == "pyi") return "Python";
        if (ext == "pl" || ext == "pm") return "Perl";
        return "Text";
    }
    void setLanguage(const QString &next) { language = next; source->setLanguage(next); }
    bool canPreview() const { return language == "Markdown" || language == "JSON" || language == "XML"; }
    void refresh() {
        const auto text = source->toPlainText();
        if (language == "Markdown") {
            preview->setMarkdown(text);
        } else if (language == "JSON") {
            QJsonParseError error;
            const auto doc = QJsonDocument::fromJson(text.toUtf8(), &error);
            preview->setPlainText(error.error == QJsonParseError::NoError
                ? QString::fromUtf8(doc.toJson(QJsonDocument::Indented))
                : tr("JSON parse error: %1").arg(error.errorString()));
        } else if (language == "XML") {
            QXmlStreamReader xml(text);
            while (!xml.atEnd()) xml.readNext();
            preview->setPlainText(xml.hasError()
                ? tr("XML parse error on line %1: %2").arg(xml.lineNumber()).arg(xml.errorString())
                : text);
        }
    }
    QString language;
    QTimer previewRefresh;
    QString path;
    QByteArray lineEnding = "\n";
    bool utf8Bom = false;
    Editor *source;
    QTextBrowser *preview;
};

struct Project { QString file; QString name; QString root; };

static QStringList languageServerPaths() {
    auto paths = qEnvironmentVariable("PATH").split(QDir::listSeparator(), Qt::SkipEmptyParts);
#ifdef Q_OS_WIN
    for (const auto &key : QStringList{
            R"(HKEY_LOCAL_MACHINE\SYSTEM\CurrentControlSet\Control\Session Manager\Environment)",
            R"(HKEY_CURRENT_USER\Environment)"}) {
        const auto value = QSettings(key, QSettings::NativeFormat).value("Path").toString();
        const auto original = value.toStdWString();
        const DWORD required = ExpandEnvironmentStringsW(original.c_str(), nullptr, 0);
        std::wstring expanded(required, L'\0');
        const DWORD length = required ? ExpandEnvironmentStringsW(original.c_str(), expanded.data(), required) : 0;
        if (length && length <= required)
            paths.append(QString::fromWCharArray(expanded.data(), length - 1).split(';', Qt::SkipEmptyParts));
    }
    for (const auto &variable : {"ProgramFiles", "ProgramW6432", "LOCALAPPDATA", "USERPROFILE", "SystemDrive"}) {
        const auto base = qEnvironmentVariable(variable);
        if (base.isEmpty()) continue;
        const QDir directory(base + (QString(variable) == "SystemDrive" ? "/" : ""));
        for (const auto &suffix : {"LLVM/bin", "Programs/LLVM/bin", "scoop/apps/llvm/current/bin",
                                   "msys64/ucrt64/bin", "msys64/mingw64/bin", "msys64/clang64/bin"})
            paths.append(directory.filePath(suffix));
    }
#endif
    for (auto &path : paths) {
        path = path.trimmed();
        if (path.startsWith('"') && path.endsWith('"') && path.size() >= 2) path = path.mid(1, path.size() - 2);
    }
    paths.removeAll(QString());
    paths.removeDuplicates();
    return paths;
}

class OutlineClient : public QObject {
public:
    explicit OutlineClient(QObject *parent) : QObject(parent) {
        connect(&process, &QProcess::readyReadStandardOutput, this, [this] { read(); });
        connect(&process, &QProcess::readyReadStandardError, this, [this] {
            serverError = (serverError + process.readAllStandardError()).right(2048);
        });
        connect(&process, &QProcess::started, this, [this] {
            send("initialize", {{"processId", qint64(QCoreApplication::applicationPid())},
                {"rootUri", QUrl::fromLocalFile(root).toString()},
                {"workspaceFolders", QJsonArray{QJsonObject{{"uri", QUrl::fromLocalFile(root).toString()},
                    {"name", QFileInfo(root).fileName()}}}},
                {"capabilities", QJsonObject{{"general", QJsonObject{{"positionEncodings", QJsonArray{"utf-16"}}}},
                    {"textDocument", QJsonObject{{"documentSymbol", QJsonObject{{"hierarchicalDocumentSymbolSupport", true}}}}}}}}, 1);
        });
        connect(&process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
            if (!stopping && error == QProcess::FailedToStart) status(process.errorString());
        });
        connect(&process, &QProcess::finished, this, [this] {
            ready = false;
            if (!stopping) {
                const auto detail = QString::fromLocal8Bit(serverError).trimmed().section('\n', -1);
                status(detail.isEmpty() ? tr("Language server stopped.") : tr("Language server stopped: %1").arg(detail));
            }
        });
        debounce.setSingleShot(true);
        debounce.setInterval(280);
        connect(&debounce, &QTimer::timeout, this, [this] { synchronize(); });
    }
    ~OutlineClient() override { stop(); }
    void start(const QString &program, const QStringList &arguments, const QString &directory) {
        stop();
        root = directory;
        readBuffer.clear();
        serverError.clear();
        requestRevision.clear();
        definitionRevision.clear();
        hoverRevision.clear();
        fallbackDefinition = {};
        completionRevision.clear();
        signatureRevision.clear();
        wantedCompletion = {};
        wantedSignature = {};
        stopping = false;
        process.setWorkingDirectory(directory);
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert("PATH", languageServerPaths().join(QDir::listSeparator()));
        process.setProcessEnvironment(environment);
        process.start(program, arguments);
    }
    void stop() {
        stopping = true;
        debounce.stop();
        if (process.state() != QProcess::NotRunning) {
            if (ready) {
                send("shutdown", {}, 2);
                process.waitForBytesWritten(100);
                process.waitForFinished(120);
            }
            if (process.state() != QProcess::NotRunning) {
                process.kill();
                process.waitForFinished(500);
            }
        }
        ready = false;
        currentUri.clear();
        openUri.clear();
    }
    bool running() const { return process.state() != QProcess::NotRunning; }
    void update(const QString &file, const QString &kind, const QString &text) {
        currentUri = file.isEmpty() ? QString() : QUrl::fromLocalFile(file).toString(QUrl::FullyEncoded);
        language = kind;
        source = text;
        ++revision;
        if (ready) debounce.start();
    }
    bool goToDefinition(int line, int column, bool declaration = false, bool fallback = false) {
        if (!ready || currentUri.isEmpty()) return false;
        if (debounce.isActive()) {
            debounce.stop();
            synchronize();
        }
        if (definitionRevision.size() >= 64) definitionRevision.clear();
        definitionRevision.insert(++requestId, revision);
        if (fallback && !declaration) fallbackDefinition = {requestId, line, column};
        send(declaration ? "textDocument/declaration" : "textDocument/definition", {{"textDocument", QJsonObject{{"uri", currentUri}}},
            {"position", QJsonObject{{"line", line}, {"character", column}}}}, requestId);
        return true;
    }
    bool requestHover(int line, int column, quint64 sequence) {
        if (!ready || currentUri.isEmpty()) return false;
        if (debounce.isActive()) synchronize(false);
        if (hoverRevision.size() >= 32) hoverRevision.clear();
        hoverRevision.insert(++requestId, {revision, sequence});
        send("textDocument/hover", {{"textDocument", QJsonObject{{"uri", currentUri}}},
            {"position", QJsonObject{{"line", line}, {"character", column}}}}, requestId);
        return true;
    }
    std::function<void(quint64, const QJsonValue &)> hover = [](quint64, const QJsonValue &) {};
    bool requestCompletions(int line, int column, quint64 sequence) {
        if (!running() || currentUri.isEmpty()) return false;
        if (!ready) {
            wantedCompletion = {line, column, sequence};
            return true;
        }
        if (debounce.isActive()) synchronize(false);
        if (completionRevision.size() >= 64) completionRevision.clear();
        completionRevision.insert(++requestId, {revision, sequence});
        send("textDocument/completion", {{"textDocument", QJsonObject{{"uri", currentUri}}},
            {"position", QJsonObject{{"line", line}, {"character", column}}},
            {"context", QJsonObject{{"triggerKind", 1}}}}, requestId);
        return true;
    }
    bool requestSignature(int line, int column, quint64 sequence) {
        if (!running() || currentUri.isEmpty()) return false;
        if (!ready) { wantedSignature = {line, column, sequence}; return true; }
        if (debounce.isActive()) synchronize(false);
        if (signatureRevision.size() >= 32) signatureRevision.clear();
        signatureRevision.insert(++requestId, {revision, sequence});
        send("textDocument/signatureHelp", {{"textDocument", QJsonObject{{"uri", currentUri}}},
            {"position", QJsonObject{{"line", line}, {"character", column}}}}, requestId);
        return true;
    }
    std::function<void(quint64, const QJsonObject &)> signature = [](quint64, const QJsonObject &) {};
    std::function<void(quint64, const QJsonValue &)> completions = [](quint64, const QJsonValue &) {};
    std::function<void(const QJsonArray &)> diagnostics = [](const QJsonArray &) {};
    std::function<void(const QJsonValue &)> definition = [](const QJsonValue &) {};
    std::function<void(const QJsonArray &)> symbols = [](const QJsonArray &) {};
    std::function<void(const QString &)> status = [](const QString &) {};

private:
    QProcess process;
    QTimer debounce;
    QByteArray readBuffer, serverError;
    QString root, currentUri, openUri, language, source;
    bool ready = false, stopping = false;
    int version = 0, requestId = 10, revision = 0;
    struct Navigation { int id = 0, line = 0, column = 0; };
    Navigation fallbackDefinition;
    QHash<int, QPair<int, quint64>> hoverRevision;
    QHash<int, int> requestRevision, definitionRevision;
    QHash<int, QPair<int, quint64>> completionRevision;
    QHash<int, QPair<int, quint64>> signatureRevision;
    struct QueuedCompletion { int line = 0, column = 0; quint64 sequence = 0; };
    QueuedCompletion wantedCompletion, wantedSignature;

    void send(const QString &method, const QJsonObject &params, int id = 0) {
        QJsonObject message{{"jsonrpc", "2.0"}, {"method", method}};
        if (method != "shutdown" && method != "exit") message.insert("params", params);
        if (id) message.insert("id", id);
        write(message);
    }
    void write(const QJsonObject &message) {
        const auto packet = QJsonDocument(message).toJson(QJsonDocument::Compact);
        process.write("Content-Length: " + QByteArray::number(packet.size()) + "\r\n\r\n" + packet);
    }
    int syncedRevision = -1;
    void synchronize(bool withSymbols = true) {
        if (openUri != currentUri) {
            if (!openUri.isEmpty()) send("textDocument/didClose", {{"textDocument", QJsonObject{{"uri", openUri}}}});
            openUri = currentUri;
            version = 0;
            if (!openUri.isEmpty()) send("textDocument/didOpen", {{"textDocument",
                QJsonObject{{"uri", openUri}, {"languageId", language}, {"version", ++version}, {"text", source}}}});
        } else if (!openUri.isEmpty() && syncedRevision != revision) {
            send("textDocument/didChange", {{"textDocument", QJsonObject{{"uri", openUri}, {"version", ++version}}},
                {"contentChanges", QJsonArray{QJsonObject{{"text", source}}}}});
        }
        syncedRevision = revision;
        if (openUri.isEmpty() || !withSymbols) return;
        if (requestRevision.size() > 64) requestRevision.clear();
        requestRevision.insert(++requestId, revision);
        send("textDocument/documentSymbol", {{"textDocument", QJsonObject{{"uri", openUri}}}}, requestId);
    }
    void read() {
        readBuffer += process.readAllStandardOutput();
        while (!readBuffer.isEmpty()) {
            const auto delimiter = readBuffer.indexOf("\r\n\r\n");
            if (delimiter < 0) {
                if (readBuffer.size() > 8192) { process.kill(); readBuffer.clear(); }
                return;
            }
            qsizetype size = -1;
            for (const auto &line : readBuffer.left(delimiter).split('\n')) {
                if (line.toLower().startsWith("content-length:")) {
                    bool valid;
                    size = line.mid(15).trimmed().toLongLong(&valid);
                    if (!valid) size = -1;
                }
            }
            if (size < 0 || size > 16 * 1024 * 1024) { process.kill(); readBuffer.clear(); return; }
            const auto start = delimiter + 4;
            if (readBuffer.size() - start < size) return;
            const auto result = QJsonDocument::fromJson(readBuffer.mid(start, size)).object();
            readBuffer.remove(0, start + size);
            receive(result);
        }
    }
    void receive(const QJsonObject &response) {
        const auto id = response.value("id");
        const auto method = response.value("method").toString();
        if (!method.isEmpty() && !id.isUndefined()) {
            QJsonObject reply{{"jsonrpc", "2.0"}, {"id", id}};
            if (method == "workspace/configuration") {
                QJsonArray config;
                const auto items = response.value("params").toObject().value("items").toArray();
                for (qsizetype i = 0; i < items.size(); ++i) config.append(QJsonValue::Null);
                reply.insert("result", config);
            } else if (method == "workspace/workspaceFolders") {
                reply.insert("result", QJsonArray{QJsonObject{{"uri", QUrl::fromLocalFile(root).toString()},
                    {"name", QFileInfo(root).fileName()}}});
            } else reply.insert("error", QJsonObject{{"code", -32601}, {"message", "Unsupported client request"}});
            write(reply);
            return;
        }
        if (!method.isEmpty()) {
            if (method == "textDocument/publishDiagnostics") {
                const auto params = response.value("params").toObject();
                const auto reported = QUrl(params.value("uri").toString());
                const auto reportedVersion = params.value("version");
                if (reported.isLocalFile() && reported == QUrl(currentUri) && openUri == currentUri
                    && (!reportedVersion.isDouble() || reportedVersion.toInt() == version))
                    diagnostics(params.value("diagnostics").toArray());
            }
            return;
        }
        if (id.toInt() == 1) {
            if (response.contains("error")) { status(tr("Language server initialization failed.")); return; }
            ready = true;
            send("initialized", {});
            status(tr("Language server ready"));
            synchronize();
            const auto queued = wantedCompletion;
            wantedCompletion = {};
            if (queued.sequence) requestCompletions(queued.line, queued.column, queued.sequence);
            const auto call = wantedSignature;
            wantedSignature = {};
            if (call.sequence) requestSignature(call.line, call.column, call.sequence);
        } else if (hoverRevision.contains(id.toInt())) {
            const auto query = hoverRevision.take(id.toInt());
            if (query.first == revision) hover(query.second, response.value("result").toObject().value("contents"));
        } else if (signatureRevision.contains(id.toInt())) {
            const auto query = signatureRevision.take(id.toInt());
            if (query.first == revision) signature(query.second, response.value("result").toObject());
        } else if (completionRevision.contains(id.toInt())) {
            const auto query = completionRevision.take(id.toInt());
            if (query.first == revision && !response.contains("error")) completions(query.second, response.value("result"));
        } else if (id.toInt() == 2 && stopping) {
            send("exit", {});
        } else if (definitionRevision.contains(id.toInt())) {
            if (definitionRevision.take(id.toInt()) != revision) return;
            const auto result = response.value("result");
            if (fallbackDefinition.id == id.toInt() && (result.isNull() || result.isUndefined() ||
                (result.isArray() && result.toArray().isEmpty()))) {
                const auto target = fallbackDefinition;
                fallbackDefinition = {};
                goToDefinition(target.line, target.column, true);
            } else definition(result);
        } else if (requestRevision.contains(id.toInt()) && requestRevision.take(id.toInt()) == revision) {
            if (response.contains("error")) status(tr("The language server could not return document symbols."));
            else symbols(response.value("result").toArray());
        }
    }
};

class Window : public QMainWindow {
public:
    Window() : outline(this) {
        connect(&indexTimer, &QTimer::timeout, this, [this] { scanWorkspace(); });
        defaultFont = qApp->font();
        defaultPalette = qApp->palette();
        resize(1130, 760);
        setWindowTitle(QStringLiteral("MyEd Native"));
        setCentralWidget(&tabs);
        tabs.setTabsClosable(true);
        tabs.setMovable(true);
        connect(&tabs, &QTabWidget::tabCloseRequested, this, [this](int index) { closeTab(index); });
        connect(&tabs, &QTabWidget::currentChanged, this, [this] {
            syncConsole();
            updateTitle();
            updateEditorStatus();
            refreshOutline();
            indexWorkspace();
        });
        tree.setModel(&model);
        model.setReadOnly(true);
        model.setFilter(QDir::AllEntries | QDir::NoDotAndDotDot);
        for (int i = 1; i < model.columnCount(); ++i) tree.hideColumn(i);
        connect(&tree, &QTreeView::doubleClicked, this, [this](const QModelIndex &index) {
            if (!model.isDir(index)) openFile(model.filePath(index));
        });
        auto *folders = dock(tr("Files"), &tree, Qt::RightDockWidgetArea);
        folders->setObjectName("Files");
        folderDock = folders;
        auto *projectsDock = dock(tr("Projects"), &projectsView, Qt::RightDockWidgetArea);
        projectsDock->setObjectName("Projects");
        symbols.setHeaderLabels({tr("Name"), tr("Kind")});
        auto *symbolsPanel = new QWidget(this);
        auto *symbolsLayout = new QVBoxLayout(symbolsPanel);
        symbolsLayout->setContentsMargins(0, 0, 0, 0);
        symbolsLayout->addWidget(&symbols);
        symbolsLayout->addWidget(&symbolFilter);
        symbolFilter.setPlaceholderText(tr("Filter symbols…"));
        connect(&symbolFilter, &QLineEdit::textChanged, this, [this] { filterSymbols(); });
        auto *symbolsDock = dock(tr("Code Explorer"), symbolsPanel, Qt::LeftDockWidgetArea);
        symbolsDock->setObjectName("CodeExplorer");
        connect(&symbols, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *item) { navigateSymbol(item); });
        outline.symbols = [this](const QJsonArray &result) { symbols.clear(); addSymbols(result); filterSymbols(); };
        problems.setHeaderLabels({tr("Severity"), tr("Line"), tr("Message")});
        auto *problemsDock = dock(tr("Problems"), &problems, Qt::BottomDockWidgetArea);
        problemsDock->setObjectName("Problems");
        problemsDock->hide();
        connect(&problems, &QTreeWidget::itemActivated, this,
                [this](QTreeWidgetItem *item) { navigateSymbol(item); });
        outline.diagnostics = [this](const QJsonArray &entries) { showDiagnostics(entries); };
        outline.definition = [this](const QJsonValue &result) { displayDefinition(result); };
        outline.completions = [this](quint64 id, const QJsonValue &result) {
            if (id != completionId || !completionEditor || completionGeneration != completionEditor->completionGeneration || !current() ||
                completionEditor != current()->source || completionEditor->textCursor().position() != completionPosition) return;
            const auto items = result.isArray() ? result.toArray() : result.toObject().value("items").toArray();
            QStringList values;
            completionEditor->completionItems.clear();
            static const QRegularExpression identifier(R"(^[\p{L}_][\p{L}\p{N}_]*$)");
            const auto prefix = completionEditor->completionPrefix();
            for (const auto &candidate : items) {
                if (values.size() >= 100) break;
                const auto item = candidate.toObject();
                if (item.value("insertTextFormat").toInt() == 2) continue;
                auto insertion = item.value("textEdit").toObject().value("newText").toString();
                if (insertion.isEmpty()) insertion = item.value("insertText").toString();
                if (insertion.isEmpty()) insertion = item.value("label").toString().trimmed();
                if (insertion.startsWith(prefix, Qt::CaseInsensitive) && identifier.match(insertion).hasMatch() && !completionEditor->completionItems.contains(insertion)) {
                    values.append(insertion);
                    completionEditor->completionItems.insert(insertion, item);
                }
            }
            completionEditor->presentCompletions(values);
        };
        outline.hover = [this](quint64 id, const QJsonValue &contents) {
            if (id == hoverId && hoverEditor && current() && current()->source == hoverEditor)
                hoverEditor->displayHover(hoverPosition, lspText(contents));
        };
        outline.status = [this](const QString &message) { statusBar()->showMessage(message, 8000); };

        connect(&projectsView, &QListWidget::currentRowChanged, this, [this] { updateContext(); });
        terminalDock = dock(tr("Terminal"), &terminal, Qt::BottomDockWidgetArea);
        auto *consoleDock = dock(tr("Task Console"), &console, Qt::BottomDockWidgetArea);
        consoleDock->setObjectName("TaskConsole");
        consoleDock->hide();
        terminalDock->setObjectName("Terminal");
        setCorner(Qt::BottomLeftCorner, Qt::BottomDockWidgetArea);
        setCorner(Qt::BottomRightCorner, Qt::BottomDockWidgetArea);
        splitDockWidget(projectsDock, folders, Qt::Vertical);
        splitDockWidget(problemsDock, terminalDock, Qt::Horizontal);
        problemsDock->show();
        terminalDock->show();
        resizeDocks({symbolsDock, projectsDock}, {220, 220}, Qt::Horizontal);
        resizeDocks({problemsDock, terminalDock}, {220, 760}, Qt::Horizontal);
        resizeDocks({problemsDock}, {220}, Qt::Vertical);

        parametersDock = dock(tr("Parameters"), &parameterHelp, Qt::LeftDockWidgetArea);
        parametersDock->setObjectName("Parameters");
        tabifyDockWidget(symbolsDock, parametersDock);
        parameterHelp.setWordWrap(true);
        parameterHelp.setTextFormat(Qt::PlainText);
        parameterHelp.setAlignment(Qt::AlignTop | Qt::AlignLeading);
        parametersDock->hide();
        outline.signature = [this](quint64 sequence, const QJsonObject &result) {
            if (sequence != signatureId || !signatureEditor || !current() ||
                current()->source != signatureEditor || signatureEditor->textCursor().position() != signaturePosition) return;
            const auto signatures = result.value("signatures").toArray();
            const auto index = result.value("activeSignature").toInt();
            if (index < 0 || index >= signatures.size()) { signatureEditor->hideSignature(); return; }
            const auto signature = signatures.at(index).toObject();
            const auto label = signature.value("label").toString();
            const auto arguments = signature.value("parameters").toArray();
            const auto active = signature.value("activeParameter").toInt(result.value("activeParameter").toInt());
            auto highlighted = label.toHtmlEscaped();
            QString parameterDocs;
            if (active >= 0 && active < arguments.size()) {
                const auto parameter = arguments.at(active).toObject();
                const auto name = parameter.value("label");
                const auto span = name.toArray();
                const auto text = name.toString();
                const int searchStart = qMax(0, int(label.indexOf('(')) + 1);
                const auto start = span.size() == 2 ? span.at(0).toInt(-1) : label.indexOf(text, searchStart);
                const auto end = span.size() == 2 ? span.at(1).toInt(-1) : start + text.size();
                if (start >= 0 && end > start && end <= label.size())
                    highlighted = label.left(start).toHtmlEscaped() + "<b><u>"
                        + label.mid(start, end - start).toHtmlEscaped() + "</u></b>" + label.mid(end).toHtmlEscaped();
                parameterDocs = lspText(parameter.value("documentation"));
            }
            const auto docs = lspText(signature.value("documentation"));
            QString html = "<code>" + highlighted + "</code>";
            for (const auto &part : {parameterDocs, docs})
                if (!part.isEmpty()) html += "<br><br>" + part.left(650).toHtmlEscaped().replace('\n', "<br>");
            signatureEditor->showSignature(html);
            parameterHelp.setText(label + "\n\n" + parameterDocs + "\n" + docs);
        };

        auto *file = menuBar()->addMenu(tr("&File"));
        file->addAction(tr("&New"), QKeySequence::New, this, [this] { addDocument({}, {}); });
        file->addAction(tr("&Open File…"), QKeySequence::Open, this, [this] {
            const auto name = QFileDialog::getOpenFileName(this, tr("Open File"));
            if (!name.isEmpty()) openFile(name);
        });
        file->addAction(tr("&Save"), QKeySequence::Save, this, [this] { if (current()) save(current()); });
        file->addAction(tr("Save &As…"), QKeySequence::SaveAs, this, [this] { if (current()) save(current(), true); });
        file->addAction(tr("Close Tab"), QKeySequence::Close, this, [this] { closeTab(tabs.currentIndex()); });

        auto *edit = menuBar()->addMenu(tr("&Edit"));
        auto *indentation = edit->addMenu(tr("Indentation"));
        indentation->addAction(tr("Leading tabs to spaces"), this, [this] {
            if (auto *doc = current(); doc && !doc->source->isReadOnly()) doc->source->convertIndentation(true);
        });
        indentation->addAction(tr("Leading spaces to tabs"), this, [this] {
            if (auto *doc = current(); doc && !doc->source->isReadOnly()) doc->source->convertIndentation(false);
        });
        edit->addAction(tr("Undo"), QKeySequence::Undo, this, [this] { if (current()) current()->source->undo(); });
        edit->addAction(tr("Redo"), QKeySequence::Redo, this, [this] { if (current()) current()->source->redo(); });
        edit->addAction(tr("Find…"), QKeySequence::Find, this, [this] { showFind(); });
        edit->addAction(tr("Find next"), QKeySequence::FindNext, this, [this] { findNext(); });
        edit->addAction(tr("Find previous"), QKeySequence::FindPrevious, this, [this] { findNext(true); });
        edit->addAction(tr("Preferences…"), this, [this] { preferences(); });
        auto *work = menuBar()->addMenu(tr("&Workspace"));
        work->addAction(tr("Open Folder…"), this, [this] {
            const auto path = QFileDialog::getExistingDirectory(this, tr("Open Folder"));
            if (!path.isEmpty()) { standaloneFolder = path; updateContext(); folderDock->show(); }
        });
        closeFolderAction = work->addAction(tr("Close Folder"), this, [this] { closeFolder(); });
        work->addSeparator();
        work->addAction(tr("Create Workspace…"), this, [this] { saveWorkspace(true); });
        work->addAction(tr("Save Workspace"), this, [this] { saveWorkspace(); });
        work->addAction(tr("Edit Workspace Definition"), this, [this] { if (!workspace.isEmpty()) openFile(workspace); });
        work->addAction(tr("Create Project…"), this, [this] { createProject(); });
        work->addAction(tr("Save Project…"), this, [this] { saveProject(); });
        work->addAction(tr("Open Workspace…"), this, [this] {
            const auto path = QFileDialog::getOpenFileName(this, tr("Open Workspace"), {}, tr("MyEd Workspace (*.edw)"));
            if (!path.isEmpty()) loadWorkspace(path);
        });
        closeWorkspaceAction = work->addAction(tr("Close Workspace"), this, [this] { closeWorkspace(); });
        work->addAction(tr("Open Project…"), this, [this] {
            const auto path = QFileDialog::getOpenFileName(this, tr("Open Project"), {}, tr("MyEd Project (*.edx)"));
            if (path.isEmpty()) return;
            auto project = readProject(path);
            if (project.root.isEmpty()) { problem(tr("Invalid project: %1").arg(path)); return; }
            for (int i = 0; i < projects.size(); ++i) {
                if (projects[i].file == project.file) { projectsView.setCurrentRow(i); return; }
            }
            auto next = projects;
            next.append(project);
            setProjects(next, int(next.size()) - 1);
        });
        closeProjectAction = work->addAction(tr("Close Project"), this, [this] { closeProject(); });
        updateContext();

        auto *view = menuBar()->addMenu(tr("&View"));
        view->addAction(folders->toggleViewAction());
        view->addAction(projectsDock->toggleViewAction());
        view->addAction(symbolsDock->toggleViewAction());
        view->addAction(problemsDock->toggleViewAction());
        view->addAction(terminalDock->toggleViewAction());
        auto *layouts = view->addMenu(tr("Layouts"));
        layouts->addAction(tr("Create or save layout…"), this, [this] { saveLayout(); });
        layouts->addAction(tr("Open saved layout…"), this, [this] { openLayout(); });
        layouts->addAction(tr("Restore default layout"), this, [this] { restoreState(defaultLayout, 1); });
        auto *ui = view->addMenu(tr("Interface zoom"));
        ui->addAction(tr("Zoom in"), QKeySequence("Ctrl+Alt++"), this, [this] { zoomUi(1); });
        ui->addAction(tr("Zoom out"), QKeySequence("Ctrl+Alt+-"), this, [this] { zoomUi(-1); });
        ui->addAction(tr("Reset"), QKeySequence("Ctrl+Alt+0"), this, [this] { zoomUi(0); });
        view->addAction(tr("Source"), this, [this] { setMode(true, false); });
        view->addAction(tr("Document Preview"), this, [this] { setMode(false, true); });
        view->addAction(tr("Source + Preview"), this, [this] { setMode(true, true); });
        view->addSeparator();
        auto *direction = view->addMenu(tr("Text direction"));
        direction->addAction(tr("Automatic"), this, [this] { if (current()) current()->source->setDirection(Qt::LayoutDirectionAuto); });
        direction->addAction(tr("Left to right"), this, [this] { if (current()) current()->source->setDirection(Qt::LeftToRight); });
        direction->addAction(tr("Right to left"), this, [this] { if (current()) current()->source->setDirection(Qt::RightToLeft); });
        view->addAction(tr("Increase editor text"), QKeySequence::ZoomIn, this, [this] { if (current()) current()->source->adjustZoom(1); });
        view->addAction(tr("Decrease editor text"), QKeySequence::ZoomOut, this, [this] { if (current()) current()->source->adjustZoom(-1); });
        auto *development = menuBar()->addMenu(tr("&Development"));
        development->addAction(tr("Start language server"), this, [this] { startLanguageServer();  });
        development->addAction(tr("Configure language server command…"), this, [this] { configureServer(); });
        development->addAction(tr("Go to Definition"), QKeySequence("F12"), this, [this] { requestDefinition(); });
        development->addAction(tr("Go to Declaration"), QKeySequence("Ctrl+F12"), this, [this] { requestDefinition(true); });
        development->addAction(tr("Show Problems"), this, [problemsDock] { problemsDock->show(); });
        development->addAction(tr("Stop language server"), this, [this] {
            outline.stop();
            symbols.clear();
            problems.clear();
        });
        auto *tools = menuBar()->addMenu(tr("&Terminal"));
        tools->addAction(tr("Open Terminal"), QKeySequence("Ctrl+`"), this, [this] { showTerminal(); });
        tools->addAction(tr("Open Task Console"), this, [this, consoleDock] {
            consoleDock->show();
            console.focusInput();
        });
        tools->addAction(tr("Stop Task Command"), this, [this] { console.stop(); });
        tools->addAction(tr("Close Terminal"), this, [this] { terminal.closeAll(); terminalDock->hide(); });
        addEditorMenus(file, edit, view, development, tools);
        auto *help = menuBar()->addMenu(tr("&Help"));
        help->addAction(tr("Project website"), this, [] {
            QDesktopServices::openUrl(QUrl("https://www.salamanetwork.com"));
        });
        help->addAction(tr("Report an issue"), this, [] {
            QDesktopServices::openUrl(QUrl("https://github.com/salamanetwork/MyEd-Native/issues"));
        });
        help->addSeparator();
        help->addAction(tr("About MyEd…"), this, [this] { showAbout(); });
        auto *dockMenu = view->addMenu(tr("Panels"));
        auto *panelStrip = new QWidget(this);
        auto *stripLayout = new QHBoxLayout(panelStrip);
        stripLayout->setContentsMargins(0, 0, 0, 0);
        const QList<QDockWidget *> dockPanels{folders, projectsDock, symbolsDock, problemsDock,
                                              terminalDock, consoleDock, parametersDock};
        for (int i = 0; i < dockPanels.size(); ++i) {
            auto *panel = dockPanels.at(i);
            auto *toggle = panel->toggleViewAction();
            toggle->setShortcut(QKeySequence(QString("Alt+Shift+%1").arg(i + 1)));
            dockMenu->addAction(toggle);
            auto *restore = new QToolButton(panelStrip);
            restore->setDefaultAction(toggle);
            restore->setToolButtonStyle(Qt::ToolButtonTextOnly);
            stripLayout->addWidget(restore);
            dockMenu->addAction(tr("Collapse %1").arg(panel->windowTitle()), panel, &QWidget::hide);
        }
        auto *restoreMenu = new QToolButton(panelStrip);
        restoreMenu->setText(tr("Show Menu Bar"));
        connect(restoreMenu, &QToolButton::clicked, menuBarToggle, &QAction::trigger);
        connect(menuBarToggle, &QAction::toggled, restoreMenu, [restoreMenu](bool visible) { restoreMenu->setVisible(!visible); });
        restoreMenu->hide();
        stripLayout->addWidget(restoreMenu);
        statusBar()->addWidget(panelStrip);
        statusBar()->addPermanentWidget(&editorStatus);
        addDocument({}, {});
        auto *panels = addToolBar(tr("Panels"));
        panels->setObjectName("PanelShortcuts");
        panels->setMovable(false);
        panels->addAction(tr("Preferences"), this, [this] { preferences(); });
        panels->addAction(tr("Code Explorer"), this, [this, symbolsDock] {
            symbolsDock->show();
            symbolsDock->raise();
            if (!outline.running()) statusBar()->showMessage(
                tr("Open a saved source file and select Development > Start language server."), 7000);
        });
        panels->addAction(tr("Problems"), this, [problemsDock] {
            problemsDock->show();
            problemsDock->raise();
        });
        panels->addAction(tr("Terminal"), this, [this] { showTerminal(); });
        const auto resetPanels = [this, symbolsDock, problemsDock] {
            restoreState(defaultLayout, 1);
            symbolsDock->show();
            problemsDock->show();
            terminalDock->show();
        };
        view->addAction(tr("Show development panels"), this, resetPanels);
        defaultLayout = saveState(1);
        applyStyle();
        applyAppearance();
        connect(qApp->styleHints(), &QStyleHints::colorSchemeChanged, this, [this] {
            if (QSettings().value("preferences/theme", "System").toString() == "System") applyAppearance();
        });
    }

    void restoreLayout() {
        QSettings settings;
        restoreGeometry(settings.value("geometry").toByteArray());
        if (!restoreState(settings.value("dockStateDevelopment").toByteArray(), 1)) restoreState(defaultLayout, 1);
    }

    void restoreSession() {
        QSettings settings;
        const auto folder = settings.value("folder").toString();
        if (QFileInfo(folder).isDir()) standaloneFolder = folder;
        const auto definition = settings.value("workspace").toString();
        if (QFileInfo(definition).isFile()) loadWorkspace(definition, false);
        if (workspace.isEmpty()) {
            QList<Project> restored;
            for (const auto &path : settings.value("projects").toStringList()) {
                const auto project = readProject(path);
                if (!project.root.isEmpty()) restored.append(project);
            }
            if (!restored.isEmpty()) setProjects(restored, 0);
        }
        updateContext();
        for (const auto &file : settings.value("files").toStringList()) {
            if (QFileInfo(file).isFile()) openFile(file, false);
        }
        const int index = settings.value("activeTab", 0).toInt();
        if (index >= 0 && index < tabs.count()) tabs.setCurrentIndex(index);
    }

    void closeFolder() {
        standaloneFolder.clear();
        updateContext();
    }

    void closeWorkspace() {
        if (workspace.isEmpty()) return;
        workspace.clear();
        setProjects({});
    }

    void closeProject() {
        const auto row = projectsView.currentRow();
        if (row < 0) return;
        auto next = projects;
        next.removeAt(row);
        setProjects(next, qMin(row, int(next.size()) - 1));
    }

    bool verifyContexts() {
        QTemporaryDir fixture;
        const QDir dir(fixture.path());
        if (!fixture.isValid() || !dir.mkdir("project") || !dir.mkdir("folder")) return false;
        QFile project(dir.filePath("test.edx"));
        if (!project.open(QIODevice::WriteOnly)) return false;
        project.write(R"({"schemaVersion":1,"name":"Test","root":"project"})");
        project.close();
        QFile work(dir.filePath("test.edw"));
        if (!work.open(QIODevice::WriteOnly)) return false;
        work.write(R"({"schemaVersion":1,"projects":["test.edx"]})");
        work.close();
        if (!loadWorkspace(work.fileName())) return false;
        standaloneFolder = dir.filePath("folder");
        updateContext();
        if (console.directory != dir.filePath("folder")) return false;
        closeFolder();
        if (!activeRoot.endsWith("/project") || !closeWorkspaceAction->isEnabled()) return false;
        closeProject();
        if (!activeRoot.isEmpty() || closeProjectAction->isEnabled()) return false;
        closeWorkspace();
        return workspace.isEmpty() && !closeWorkspaceAction->isEnabled() && tabs.count() == 1;
    }

    Document *current() const { return static_cast<Document *>(tabs.currentWidget()); }
    bool loadWorkspace(const QString &path, bool report = true) {
        const auto data = loadObject(path);
        if (data.value("schemaVersion").toInt() != 1 || !data.value("projects").isArray()) {
            if (report) problem(tr("Invalid workspace: %1").arg(path));
            return false;
        }
        const QDir anchor(QFileInfo(path).absolutePath());
        QList<Project> next;
        for (const auto &entry : data.value("projects").toArray()) {
            const auto project = readProject(anchor.absoluteFilePath(entry.toString()));
            if (project.root.isEmpty()) {
                if (report) problem(tr("Invalid project in workspace: %1").arg(entry.toString()));
                return false;
            }
            next.append(project);
        }
        workspace = path;
        setProjects(next, 0);
        return true;
    }

protected:
    void closeEvent(QCloseEvent *event) override {
        for (int i = 0; i < tabs.count(); ++i)
            if (!confirm(static_cast<Document *>(tabs.widget(i)))) { event->ignore(); return; }
        QSettings settings;
        settings.setValue("geometry", saveGeometry());
        settings.setValue("dockStateDevelopment", saveState(1));
        settings.setValue("folder", standaloneFolder);
        settings.setValue("workspace", workspace);
        QStringList savedPaths;
        QStringList projectPaths;
        for (const auto &project : projects) projectPaths.append(project.file);
        int selected = 0;
        for (int i = 0; i < tabs.count(); ++i) {
            const auto *doc = static_cast<Document *>(tabs.widget(i));
            if (doc->path.isEmpty()) continue;
            if (i == tabs.currentIndex()) selected = savedPaths.size();
            savedPaths.append(doc->path);
        }
        settings.setValue("files", savedPaths);
        settings.setValue("projects", projectPaths);
        settings.setValue("activeTab", selected);
        console.stop();
        outline.stop();
        terminal.closeAll();
        event->accept();
    }

private:
    QTabWidget tabs;
    QTreeView tree;
    QFileSystemModel model;
    QListWidget projectsView;
    CommandConsole console;
    TerminalPanel terminal;
    QDockWidget *folderDock;
    QDockWidget *terminalDock;
    QAction *closeFolderAction = nullptr;
    QAction *closeWorkspaceAction = nullptr;
    QAction *closeProjectAction = nullptr;
    QList<Project> projects;
    QString workspace;
    QString standaloneFolder;
    QString activeRoot;
    QLabel editorStatus;
    QDialog *searchDock = nullptr;
    QLineEdit *queryEdit = nullptr;
    QCheckBox *caseCheck = nullptr, *wordCheck = nullptr, *regexCheck = nullptr;
    QLabel *searchFeedback = nullptr;
    QTreeWidget symbols, problems;
    QPointer<Editor> hoverEditor;
    quint64 hoverId = 0;
    int hoverPosition = -1;
    quint64 completionId = 0, completionGeneration = 0;
    int completionPosition = -1;
    QPointer<Editor> completionEditor;
    QString indexRoot;
    QHash<QString, QSet<QString>> projectSymbols;
    std::unique_ptr<QDirIterator> indexFiles;
    QTimer indexTimer;
    int indexedFiles = 0;

    void indexWorkspace() {
        const auto *doc = current();
        const auto root = !activeRoot.isEmpty() ? activeRoot
            : doc && !doc->path.isEmpty() ? QFileInfo(doc->path).absolutePath() : QString();
        if (root == indexRoot) return;
        indexRoot = root;
        indexTimer.stop();
        projectSymbols.clear();
        indexFiles.reset();
        indexedFiles = 0;
        // Avoid implicitly scanning an entire volume or home directory.
        if (root.isEmpty() || QDir(root).isRoot() || QDir(root) == QDir::home()) return;
        indexFiles = std::make_unique<QDirIterator>(root,
            QStringList{"*.py", "*.pyi", "*.c", "*.cc", "*.cpp", "*.cxx", "*.h", "*.hpp", "*.hh", "*.hxx"},
            QDir::Files | QDir::Readable | QDir::NoSymLinks, QDirIterator::Subdirectories);
        indexTimer.start(0);
    }
    void scanWorkspace() {
        if (!indexFiles) return;
        QElapsedTimer time;
        time.start();
        while (time.elapsed() < 10 && indexedFiles < 2200 && indexFiles->hasNext()) {
            const auto path = indexFiles->next();
            ++indexedFiles;
            const auto relative = QDir(indexRoot).relativeFilePath(path).split('/');
            if (relative.contains("build") || relative.contains(".venv") || relative.contains("venv") ||
                relative.contains("node_modules") || relative.contains("vendor")) continue;
            QFile file(path);
            if (file.size() > 256 * 1024 || !file.open(QIODevice::ReadOnly)) continue;
            const auto text = QString::fromUtf8(file.readAll());
            const bool python = path.endsWith(".py", Qt::CaseInsensitive) || path.endsWith(".pyi", Qt::CaseInsensitive);
            static const QRegularExpression py(R"(^[ 	]*(?:(?:async )?def|class)\s+([A-Za-z_]\w*))",
                QRegularExpression::MultilineOption);
            static const QRegularExpression cpp(R"(\b(?:class|struct|enum(?:\s+class)?)\s+([A-Za-z_]\w*)\s*(?=[:{;]))");
            auto names = (python ? py : cpp).globalMatch(text);
            auto &symbolsForLanguage = projectSymbols[python ? "Python" : "C/C++"];
            while (names.hasNext() && symbolsForLanguage.size() < 6000)
                symbolsForLanguage.insert(names.next().captured(1));
            if (python && symbolsForLanguage.size() < 6000) symbolsForLanguage.insert(QFileInfo(path).baseName());
        }
        if (indexedFiles >= 2200 || !indexFiles->hasNext()) { indexTimer.stop(); indexFiles.reset(); }
    }
    QAction *menuBarToggle = nullptr;
    QLabel parameterHelp;
    QDockWidget *parametersDock = nullptr;
    QPointer<Editor> signatureEditor;
    int signaturePosition = -1;
    quint64 signatureId = 0;
    void requestSignature(bool explicitRequest) {
        auto *doc = current();
        if (!doc) return;
        if (serverKey(doc).isEmpty() || doc->path.isEmpty()) return;
        if (!outline.running() || outlineKind != serverKey(doc)) startLanguageServer(false);
        const auto cursor = doc->source->textCursor();
        signatureEditor = doc->source;
        signaturePosition = cursor.position();
        if (outlineKind == serverKey(doc))
            outline.requestSignature(cursor.blockNumber(), cursor.positionInBlock(), ++signatureId);
        if (explicitRequest && !outline.running())
            statusBar()->showMessage(tr("Start the language server to see the function signature."), 5000);
    }
    void selectSyntax(const QString &language) {
        if (auto *doc = current()) {
            doc->setLanguage(language);
            if (!doc->canPreview()) setMode(true, false);
            else if (!doc->preview->isHidden()) doc->refresh();
            updateEditorStatus();
            refreshOutline();
        }
    }
    void importSyntax() {
        const auto path = QFileDialog::getOpenFileName(this, tr("Import Syntax Definition"), {}, tr("Syntax JSON (*.json)"));
        if (path.isEmpty()) return;
        const auto object = readSyntaxFile(path);
        SyntaxDefinition definition;
        if (!parseSyntaxDefinition(object, definition)) {
            problem(tr("Invalid syntax definition. Check schemaVersion, id, name, extensions, and comment delimiters."));
            return;
        }
        const auto directory = syntaxDirectory();
        if (!QDir().mkpath(directory.absolutePath())) { problem(tr("Cannot create the syntax directory.")); return; }
        const auto filename = directory.filePath(definition.id + ".json");
        if (QFileInfo::exists(filename) && QMessageBox::question(this, tr("Replace syntax definition"),
            tr("Replace the installed definition for %1?").arg(definition.id)) != QMessageBox::Yes) return;
        QSaveFile output(filename);
        const auto bytes = QJsonDocument(object).toJson();
        if (!output.open(QIODevice::WriteOnly) || output.write(bytes) != bytes.size() || !output.commit()) {
            problem(output.errorString());
            return;
        }
        loadSyntaxDefinitions();
        if (current() && Document::detect(current()->path) == definition.name) selectSyntax(definition.name);
    }
    void transformSelection(const std::function<QString(QString)> &transform) {
        if (!current() || current()->source->isReadOnly()) return;
        auto cursor = current()->source->textCursor();
        if (!cursor.hasSelection()) return;
        auto selected = cursor.selectedText();
        selected.replace(QChar::ParagraphSeparator, '\n');
        const int start = cursor.selectionStart();
        cursor.insertText(transform(selected));
        cursor.setPosition(start, QTextCursor::KeepAnchor);
        current()->source->setTextCursor(cursor);
    }
    void quickOpen() {
        auto root = activeRoot;
        if (root.isEmpty() && current() && !current()->path.isEmpty()) root = QFileInfo(current()->path).absolutePath();
        if (root.isEmpty() || QDir(root).isRoot()) {
            statusBar()->showMessage(tr("Choose a workspace folder for Quick Open."), 5000);
            return;
        }
        QDialog dialog(this);
        dialog.setWindowTitle(tr("Quick Open"));
        dialog.resize(720, 440);
        auto *layout = new QVBoxLayout(&dialog);
        auto *query = new QLineEdit(&dialog);
        auto *results = new QListWidget(&dialog);
        query->setPlaceholderText(tr("Filter workspace files by name or path"));
        layout->addWidget(query);
        layout->addWidget(results);
        const QDir directory(root);
        QDirIterator entries(root, QDir::Files | QDir::Readable | QDir::NoSymLinks, QDirIterator::Subdirectories);
        QStringList files;
        QTimer populate(&dialog);
        populate.setInterval(0);
        const auto addResult = [results, &directory](const QString &relative) {
            auto *item = new QListWidgetItem(relative, results);
            item->setData(Qt::UserRole, directory.filePath(relative));
        };
        connect(&populate, &QTimer::timeout, &dialog, [&] {
            for (int i = 0; i < 180 && entries.hasNext() && files.size() < 15000; ++i) {
                const auto relative = directory.relativeFilePath(entries.next());
                files.append(relative);
                if (results->count() < 400 && relative.contains(query->text().trimmed(), Qt::CaseInsensitive))
                    addResult(relative);
            }
            if (results->currentRow() < 0 && results->count()) results->setCurrentRow(0);
            if (!entries.hasNext() || files.size() >= 15000) populate.stop();
        });
        connect(query, &QLineEdit::textChanged, &dialog, [&] {
            results->clear();
            for (const auto &relative : files) {
                if (results->count() >= 400) break;
                if (relative.contains(query->text().trimmed(), Qt::CaseInsensitive)) addResult(relative);
            }
            if (results->count()) results->setCurrentRow(0);
        });
        connect(query, &QLineEdit::returnPressed, &dialog, [&] { if (results->currentItem()) dialog.accept(); });
        connect(results, &QListWidget::itemActivated, &dialog, [&] { dialog.accept(); });
        populate.start();
        query->setFocus();
        if (dialog.exec() == QDialog::Accepted && results->currentItem())
            openFile(results->currentItem()->data(Qt::UserRole).toString());
    }
    void addEditorMenus(QMenu *file, QMenu *edit, QMenu *view, QMenu *lsp, QMenu *terminalMenu) {
        file->addAction(tr("Save All"), this, [this] {
            for (int i = 0; i < tabs.count(); ++i) {
                auto *doc = static_cast<Document *>(tabs.widget(i));
                if (doc->source->document()->isModified() && !save(doc)) break;
            }
        });
        file->addAction(tr("Close Other Tabs"), this, [this] {
            const auto *keep = current();
            for (int i = tabs.count() - 1; i >= 0; --i) {
                if (tabs.widget(i) == keep) continue;
                const int count = tabs.count();
                closeTab(i);
                if (tabs.count() == count) break;
            }
        });
        file->addAction(tr("Close All Tabs"), this, [this] {
            while (tabs.count()) {
                const int count = tabs.count();
                closeTab(count - 1);
                if (tabs.count() == count) break;
            }
        });
        file->addAction(tr("Quit"), QKeySequence::Quit, this, &QWidget::close);
        edit->addSeparator();
        edit->addAction(tr("Cut"), this, [this] { if (current()) current()->source->cut(); });
        edit->addAction(tr("Copy"), this, [this] { if (current()) current()->source->copy(); });
        edit->addAction(tr("Paste"), this, [this] { if (current()) current()->source->paste(); });
        auto *selection = new QMenu(tr("&Selection"), this);
        menuBar()->insertMenu(view->menuAction(), selection);
        selection->addAction(tr("Select All"), this, [this] { if (current()) current()->source->selectAll(); });
        selection->addAction(tr("Deselect"), this, [this] {
            if (!current()) return;
            auto cursor = current()->source->textCursor();
            cursor.clearSelection();
            current()->source->setTextCursor(cursor);
        });
        auto *capitalization = selection->addMenu(tr("Capitalization"));
        capitalization->addAction(tr("Uppercase"), this, [this] { transformSelection([](QString text) { return text.toUpper(); }); });
        capitalization->addAction(tr("Lowercase"), this, [this] { transformSelection([](QString text) { return text.toLower(); }); });
        selection->addAction(tr("Join Lines"), this, [this] {
            transformSelection([](QString text) { return text.replace(QRegularExpression(R"([ \t]*\n[ \t]*)"), " "); });
        });
        if (const auto actions = edit->actions(); !actions.isEmpty() && actions.first()->menu())
            selection->addAction(actions.first());
        auto *map = view->addAction(tr("Code Minimap"));
        map->setCheckable(true);
        map->setChecked(QSettings().value("editor/minimap", false).toBool());
        connect(map, &QAction::toggled, this, [this](bool enabled) {
            QSettings().setValue("editor/minimap", enabled);
            for (int i = 0; i < tabs.count(); ++i)
                static_cast<Document *>(tabs.widget(i))->source->setMinimapVisible(enabled);
        });
        auto *go = new QMenu(tr("&Go"), this);
        menuBar()->insertMenu(lsp->menuAction(), go);
        go->addAction(tr("Quick Open…"), QKeySequence("Ctrl+P"), this, [this] { quickOpen(); });
        go->addAction(tr("Go to Line…"), QKeySequence("Ctrl+G"), this, [this] {
            auto *doc = current();
            if (!doc) return;
            bool accepted = false;
            const int line = QInputDialog::getInt(this, tr("Go to Line"), tr("Line number"),
                doc->source->textCursor().blockNumber() + 1, 1, doc->source->blockCount(), 1, &accepted);
            if (accepted) {
                doc->source->setTextCursor(QTextCursor(doc->source->document()->findBlockByNumber(line - 1)));
                doc->source->centerCursor();
            }
        });
        go->addAction(tr("Next Tab"), QKeySequence("Alt+Right"), this, [this] {
            if (tabs.count()) tabs.setCurrentIndex((tabs.currentIndex() + 1) % tabs.count());
        });
        go->addAction(tr("Previous Tab"), QKeySequence("Alt+Left"), this, [this] {
            if (tabs.count()) tabs.setCurrentIndex((tabs.currentIndex() + tabs.count() - 1) % tabs.count());
        });
        lsp->setTitle(tr("&LSP Client"));
        lsp->addAction(tr("Restart language server"), this, [this] { startLanguageServer(); });
        lsp->addAction(tr("Signature Help"), QKeySequence("Ctrl+Shift+Space"), this, [this] { requestSignature(true); });
        view->addAction(tr("Full Screen"), QKeySequence("F11"), this, [this] {
            if (isFullScreen()) showNormal(); else showFullScreen();
        });
        auto *wrap = view->addAction(tr("Wrap Long Lines"));
        wrap->setCheckable(true);
        connect(view, &QMenu::aboutToShow, this, [this, wrap] {
            const QSignalBlocker blocker(wrap);
            wrap->setChecked(current() && current()->source->lineWrapMode() != QPlainTextEdit::NoWrap);
        });
        connect(wrap, &QAction::toggled, this, [this](bool enabled) {
            if (current()) current()->source->setLineWrapMode(enabled ? QPlainTextEdit::WidgetWidth : QPlainTextEdit::NoWrap);
        });
        auto *tools = menuBar()->addMenu(tr("&Tools"));
        auto *syntax = tools->addMenu(tr("Syntax Highlighting"));
        connect(syntax, &QMenu::aboutToShow, this, [this, syntax] {
            syntax->clear();
            syntax->addAction(tr("Detect from File Name"), this, [this] {
                if (current()) selectSyntax(Document::detect(current()->path));
            });
            const auto languages = QStringList{"Text", "Markdown", "JSON", "XML", "C/C++", "Python", "Perl"}
                + syntaxDefinitions().keys();
            for (const auto &language : languages) {
                auto *action = syntax->addAction(language, this, [this, language] { selectSyntax(language); });
                action->setCheckable(true);
                action->setChecked(current() && current()->language == language);
            }
            syntax->addSeparator();
            syntax->addAction(tr("Import Syntax Definition…"), this, [this] { importSyntax(); });
        });
        auto *eol = tools->addMenu(tr("End of Line"));
        for (const auto &ending : QList<QPair<QString, QByteArray>>{{"LF", "\n"}, {"CRLF", "\r\n"}, {"CR", "\r"}}) {
            eol->addAction(ending.first, this, [this, ending] {
                if (auto *doc = current(); doc && !doc->source->isReadOnly() && doc->lineEnding != ending.second) {
                    doc->lineEnding = ending.second;
                    doc->source->document()->setModified(true);
                    updateEditorStatus();
                }
            });
        }
        auto *bom = tools->addAction(tr("UTF-8 Byte Order Mark"));
        bom->setCheckable(true);
        connect(tools, &QMenu::aboutToShow, this, [this, bom] {
            const QSignalBlocker blocker(bom);
            bom->setChecked(current() && current()->utf8Bom);
            bom->setEnabled(current() && !current()->source->isReadOnly());
        });
        connect(bom, &QAction::toggled, this, [this](bool enabled) {
            if (!current()) return;
            current()->utf8Bom = enabled;
            current()->source->document()->setModified(true);
            updateEditorStatus();
        });
        auto *settings = menuBar()->addMenu(tr("&Settings"));
        settings->addAction(tr("Preferences…"), this, [this] { preferences(); });
        menuBarToggle = settings->addAction(tr("Show Menu Bar"));
        menuBarToggle->setCheckable(true);
        menuBarToggle->setChecked(true);
        menuBarToggle->setShortcut(QKeySequence("Ctrl+M"));
        addAction(menuBarToggle);
        connect(menuBarToggle, &QAction::toggled, menuBar(), &QWidget::setVisible);
        auto *theme = settings->addMenu(tr("Color Scheme"));
        for (const auto &value : QStringList{"System", "Light", "Dark"}) {
            theme->addAction(value == "System" ? tr("Follow System") : value, this, [this, value] {
                QSettings().setValue("preferences/theme", value);
                applyAppearance();
            });
        }
        terminalMenu->addAction(tr("Show or Focus Terminal"), QKeySequence("F4"), this, [this] { showTerminal(); });
    }
    OutlineClient outline;
    QString outlineKind;
    QPalette defaultPalette;
    QFont defaultFont;
    QByteArray defaultLayout;

    void applyAppearance() {
        QSettings settings;
        auto theme = settings.value("preferences/theme", "System").toString();
        if (theme == "System") {
            const auto scheme = qApp->styleHints()->colorScheme();
            theme = scheme == Qt::ColorScheme::Dark ||
                (scheme == Qt::ColorScheme::Unknown && defaultPalette.color(QPalette::Window).lightness() < 128)
                ? "Dark" : "Light";
        }
        QPalette palette = defaultPalette;
        if (theme == "Light") {
            palette.setColor(QPalette::Window, QColor("#f1f1f1"));
            palette.setColor(QPalette::Base, Qt::white);
            palette.setColor(QPalette::AlternateBase, QColor("#e9edf1"));
            palette.setColor(QPalette::Button, QColor("#e7e7e7"));
            for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText, QPalette::ToolTipText})
                palette.setColor(role, QColor("#202020"));
            palette.setColor(QPalette::Highlight, QColor("#295eaa"));
            palette.setColor(QPalette::HighlightedText, Qt::white);
            palette.setColor(QPalette::PlaceholderText, QColor("#596573"));
        }
        if (theme == "Dark") {
            palette.setColor(QPalette::Window, QColor("#232323"));
            palette.setColor(QPalette::Base, QColor("#191919"));
            palette.setColor(QPalette::AlternateBase, QColor("#282828"));
            palette.setColor(QPalette::Button, QColor("#303030"));
            for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText,
                              QPalette::ToolTipText, QPalette::HighlightedText})
                palette.setColor(role, QColor("#eeeeee"));
            palette.setColor(QPalette::Highlight, QColor("#365887"));
            palette.setColor(QPalette::PlaceholderText, QColor("#a0a0a0"));
        }
        palette.setColor(QPalette::ToolTipBase, palette.color(QPalette::Window));
        palette.setColor(QPalette::Disabled, QPalette::Text,
                         QColor(theme == "Dark" ? "#a0a0a0" : "#616161"));
        palette.setColor(QPalette::Disabled, QPalette::WindowText, palette.color(QPalette::Disabled, QPalette::Text));
        qApp->setPalette(palette);
        terminal.applyAppearance();
        qApp->setStyleSheet(QStringLiteral(
            "QMenuBar, QMenu { background: %1; color: %2; }"
            "QMenu { border: 1px solid %3; padding: 4px; }"
            "QMenu::item, QMenuBar::item { padding: 5px 13px; }"
            "QMenu::item:selected, QMenuBar::item:selected { background: %4; color: %5; }"
            "QMenu::item:disabled { color: %6; }"
            "QMenu::separator { height: 1px; background: %3; margin: 3px 7px; }")
            .arg(palette.color(QPalette::Window).name(), palette.color(QPalette::WindowText).name(),
                 palette.color(QPalette::Mid).name(), palette.color(QPalette::Highlight).name(),
                 palette.color(QPalette::HighlightedText).name(), palette.color(QPalette::Disabled, QPalette::Text).name()));
        auto uiFont = defaultFont;
        uiFont.setPointSize(qBound(7, defaultFont.pointSize() + settings.value("preferences/uiZoom", 0).toInt(), 30));
        qApp->setFont(uiFont);
        const auto statusColor = settings.value("preferences/statusColor").value<QColor>();
        statusBar()->setFont(settings.value("preferences/statusFont", uiFont).value<QFont>());
        editorStatus.setFont(statusBar()->font());
        editorStatus.setStyleSheet(statusColor.isValid() ? "color: " + statusColor.name() : QString());
        setLayoutDirection(settings.value("preferences/rtl", false).toBool() ? Qt::RightToLeft : Qt::LeftToRight);
        for (int tab = 0; tab < tabs.count(); ++tab) {
            auto *editor = static_cast<Document *>(tabs.widget(tab))->source;
            editor->applyFont(codeFont());
            editor->refreshSyntax();
        }
    }
    QFont codeFont() const {
        QFont fallback("Fira Code", 14);
        if (!QFontDatabase::families().contains("Fira Code")) {
            fallback = QFontDatabase::systemFont(QFontDatabase::FixedFont);
            fallback.setPointSize(14);
        }
        return QSettings().value("preferences/editorFont", fallback).value<QFont>();
    }
    void zoomUi(int step) {
        QSettings settings;
        const auto previous = settings.value("preferences/uiZoom", 0).toInt();
        settings.setValue("preferences/uiZoom", step ? qBound(-5, previous + step, 12) : 0);
        applyAppearance();
    }
    void preferences() {
        QSettings settings;
        QDialog dialog(this);
        dialog.setWindowTitle(tr("MyEd Preferences"));
        dialog.resize(650, 640);
        auto *layout = new QVBoxLayout(&dialog);
        auto *scroll = new QScrollArea(&dialog);
        scroll->setWidgetResizable(true);
        auto *page = new QWidget(scroll);
        auto *form = new QFormLayout(page);
        scroll->setWidget(page);
        layout->addWidget(scroll);
        auto *theme = new QComboBox(&dialog);
        theme->addItem(tr("Follow system (default)"), "System");
        theme->addItem(tr("Light"), "Light");
        theme->addItem(tr("Dark"), "Dark");
        theme->setCurrentIndex(qMax(0, theme->findData(settings.value("preferences/theme", "System"))));
        form->addRow(tr("Theme"), theme);
        auto *style = new QComboBox(&dialog);
        style->addItem(tr("Automatic (Fusion)"), "");
        for (const auto &name : QStyleFactory::keys()) style->addItem(name, name);
        style->setCurrentIndex(qMax(0, style->findData(settings.value("preferences/style", ""))));
        form->addRow(tr("Widget style"), style);
        auto *rtl = new QCheckBox(tr("Mirror interface right to left"), &dialog);
        rtl->setChecked(settings.value("preferences/rtl", false).toBool());
        form->addRow(rtl);
        auto *uiSize = new QSpinBox(&dialog);
        uiSize->setRange(-5, 12);
        uiSize->setValue(settings.value("preferences/uiZoom", 0).toInt());
        form->addRow(tr("Interface font adjustment"), uiSize);
        auto *indentSize = new QSpinBox(&dialog);
        indentSize->setRange(1, 8);
        indentSize->setValue(settings.value("editor/indentWidth", 4).toInt());
        form->addRow(tr("Indent width"), indentSize);
        auto *indentSpaces = new QCheckBox(tr("Insert spaces instead of tabs"), &dialog);
        indentSpaces->setChecked(settings.value("editor/indentSpaces", true).toBool());
        form->addRow(indentSpaces);
        auto *indentAuto = new QCheckBox(tr("Auto-indent on Enter"), &dialog);
        indentAuto->setChecked(settings.value("editor/autoIndent", true).toBool());
        form->addRow(indentAuto);
        auto option = [&](const QString &label, const QString &key, bool defaultValue) {
            auto *box = new QCheckBox(label, &dialog);
            box->setChecked(settings.value(key, defaultValue).toBool());
            form->addRow(box);
            return box;
        };
        auto *pairParens = option(tr("Close parentheses () automatically"), "editor/pairParens", false);
        auto *pairSquares = option(tr("Close square brackets [] automatically"), "editor/pairSquares", false);
        auto *pairBraces = option(tr("Close braces {} automatically"), "editor/pairBraces", false);
        auto *braceIndent = option(tr("Indent inside brace blocks and dedent on closing brace"), "editor/braceIndent", true);
        auto *restoreBeforeShow = option(tr("Restore layout before showing the window"), "startup/layoutBeforeShow", true);
        auto *braceStyle = new QComboBox(&dialog);
        braceStyle->addItem(tr("Same line (K&R / Java)"), "asTyped");
        braceStyle->addItem(tr("New line for block headers (Allman)"), "allman");
        braceStyle->setCurrentIndex(qMax(0, braceStyle->findData(settings.value("editor/braceStyle", "asTyped"))));
        form->addRow(tr("Opening brace placement"), braceStyle);
        auto *indentDedent = new QCheckBox(tr("Python: dedent on Enter from an indented blank line"), &dialog);
        indentDedent->setChecked(settings.value("editor/pythonBlankDedent", true).toBool());
        form->addRow(indentDedent);
        auto *autoCompletion = new QCheckBox(tr("Show suggestions while typing"), &dialog);
        autoCompletion->setChecked(settings.value("editor/automaticCompletion", true).toBool());
        form->addRow(autoCompletion);
        auto completionOption = [&](const QString &label, const QString &key) {
            auto *box = new QCheckBox(label, &dialog);
            box->setChecked(settings.value(key, true).toBool());
            form->addRow(box);
            return box;
        };
        auto *completionDocs = completionOption(tr("Documentation beside suggestions"), "editor/completionDocs");
        auto *symbolHover = completionOption(tr("Show information when hovering over symbols"), "editor/symbolHover");
        auto *selectFirst = completionOption(tr("Select first suggestion automatically"), "editor/selectFirstCompletion");
        auto *keywordCompletion = completionOption(tr("Suggest language keywords"), "editor/keywordCompletion");
        auto *wordCompletion = completionOption(tr("Suggest words from the current document"), "editor/wordCompletion");
        auto *completionChars = new QSpinBox(&dialog);
        completionChars->setRange(1, 3);
        completionChars->setValue(settings.value("editor/completionChars", 2).toInt());
        form->addRow(tr("Minimum characters for suggestions"), completionChars);
        QFont editor = codeFont();
        QFont terminalFont = TerminalPanel::configuredFont();
        QColor terminalText = settings.value("terminal/text").value<QColor>();
        QColor terminalBackground = settings.value("terminal/background").value<QColor>();
        auto *loadProfile = new QCheckBox(tr("Load PowerShell profile in new sessions"), &dialog);
        loadProfile->setChecked(settings.value("terminal/loadPowerShellProfile", false).toBool());
        form->addRow(loadProfile);
        QFont status = statusBar()->font();
        QColor color = settings.value("preferences/statusColor").value<QColor>();
        auto fontPicker = [&](const QString &label, QFont &font) {
            auto *button = new QPushButton(QString("%1 · %2 pt").arg(font.family()).arg(font.pointSize()), &dialog);
            auto *value = &font;
            connect(button, &QPushButton::clicked, &dialog, [&, button, value] {
                bool accepted;
                const auto chosen = QFontDialog::getFont(&accepted, *value, &dialog);
                if (!accepted) return;
                *value = chosen;
                button->setText(QString("%1 · %2 pt").arg(chosen.family()).arg(chosen.pointSize()));
            });
            form->addRow(label, button);
        };
        fontPicker(tr("Editor font"), editor);
        fontPicker(tr("Terminal font"), terminalFont);
        auto pickTerminalColor = [&](const QString &label, QColor &value, QPalette::ColorRole role) {
            auto *button = new QPushButton(value.isValid() ? value.name() : tr("Follow theme"), &dialog);
            auto *target = &value;
            connect(button, &QPushButton::clicked, &dialog, [&, button, target, role] {
                const auto chosen = QColorDialog::getColor(
                    target->isValid() ? *target : qApp->palette().color(role), &dialog);
                if (!chosen.isValid()) return;
                *target = chosen;
                button->setText(chosen.name());
            });
            form->addRow(label, button);
            return button;
        };
        auto *terminalTextButton = pickTerminalColor(tr("Terminal text color"), terminalText, QPalette::Text);
        auto *terminalBackgroundButton = pickTerminalColor(tr("Terminal background"), terminalBackground, QPalette::Base);
        auto *resetTerminal = new QPushButton(tr("Reset terminal colors"), &dialog);
        connect(resetTerminal, &QPushButton::clicked, &dialog, [&] {
            terminalText = QColor();
            terminalBackground = QColor();
            terminalTextButton->setText(tr("Follow theme"));
            terminalBackgroundButton->setText(tr("Follow theme"));
        });
        form->addRow(resetTerminal);
        fontPicker(tr("Status bar font"), status);
        auto *colorButton = new QPushButton(color.isValid() ? color.name() : tr("Default"), &dialog);
        connect(colorButton, &QPushButton::clicked, &dialog, [&] {
            const auto chosen = QColorDialog::getColor(color.isValid() ? color : palette().color(QPalette::WindowText), &dialog);
            if (chosen.isValid()) { color = chosen; colorButton->setText(color.name()); }
        });
        form->addRow(tr("Status bar text color"), colorButton);
        auto *resetColor = new QPushButton(tr("Reset status color"), &dialog);
        connect(resetColor, &QPushButton::clicked, &dialog, [&] { color = QColor(); colorButton->setText(tr("Default")); });
        form->addRow(resetColor);
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
        layout->addWidget(buttons);
        connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        if (dialog.exec() != QDialog::Accepted) return;
        settings.setValue("preferences/theme", theme->currentData());
        settings.setValue("preferences/style", style->currentData());
        settings.setValue("preferences/rtl", rtl->isChecked());
        settings.setValue("preferences/uiZoom", uiSize->value());
        settings.setValue("preferences/editorFont", editor);
        settings.setValue("editor/automaticCompletion", autoCompletion->isChecked());
        settings.setValue("editor/completionDocs", completionDocs->isChecked());
        settings.setValue("editor/symbolHover", symbolHover->isChecked());
        settings.setValue("editor/selectFirstCompletion", selectFirst->isChecked());
        settings.setValue("editor/keywordCompletion", keywordCompletion->isChecked());
        settings.setValue("editor/wordCompletion", wordCompletion->isChecked());
        settings.setValue("editor/completionChars", completionChars->value());
        settings.setValue("editor/indentWidth", indentSize->value());
        settings.setValue("editor/indentSpaces", indentSpaces->isChecked());
        settings.setValue("editor/pairParens", pairParens->isChecked());
        settings.setValue("editor/pairSquares", pairSquares->isChecked());
        settings.setValue("editor/pairBraces", pairBraces->isChecked());
        settings.setValue("editor/braceIndent", braceIndent->isChecked());
        settings.setValue("editor/braceStyle", braceStyle->currentData());
        settings.setValue("startup/layoutBeforeShow", restoreBeforeShow->isChecked());
        settings.setValue("editor/autoIndent", indentAuto->isChecked());
        settings.setValue("editor/pythonBlankDedent", indentDedent->isChecked());
        settings.setValue("terminal/font", terminalFont);
        settings.setValue("terminal/text", terminalText);
        settings.setValue("terminal/background", terminalBackground);
        settings.setValue("terminal/loadPowerShellProfile", loadProfile->isChecked());
        settings.setValue("preferences/statusFont", status);
        settings.setValue("preferences/statusColor", color);
        applyStyle();
        applyAppearance();
    }
    void applyStyle() {
        auto style = QSettings().value("preferences/style").toString();
        if (!style.isEmpty()) QApplication::setStyle(style);
        else QApplication::setStyle("Fusion");
        defaultPalette = qApp->style()->standardPalette();
    }
    void showFind() {
        if (!searchDock) {
            searchDock = new QDialog(this, Qt::Tool);
            searchDock->setWindowTitle(tr("Find in document"));
            auto *layout = new QFormLayout(searchDock);
            queryEdit = new QLineEdit(searchDock);
            caseCheck = new QCheckBox(tr("Match case"), searchDock);
            wordCheck = new QCheckBox(tr("Whole words"), searchDock);
            regexCheck = new QCheckBox(tr("Regular expression"), searchDock);
            searchFeedback = new QLabel(searchDock);
            layout->addRow(tr("Find"), queryEdit);
            layout->addRow(caseCheck);
            layout->addRow(wordCheck);
            layout->addRow(regexCheck);
            auto *buttons = new QDialogButtonBox(searchDock);
            auto *prev = buttons->addButton(tr("Previous"), QDialogButtonBox::ActionRole);
            auto *next = buttons->addButton(tr("Next"), QDialogButtonBox::ActionRole);
            buttons->addButton(QDialogButtonBox::Close);
            layout->addRow(buttons);
            layout->addRow(searchFeedback);
            connect(buttons, &QDialogButtonBox::rejected, searchDock, &QDialog::hide);
            connect(queryEdit, &QLineEdit::returnPressed, this, [this] { findNext(); });
            connect(next, &QPushButton::clicked, this, [this] { findNext(); });
            connect(prev, &QPushButton::clicked, this, [this] { findNext(true); });
        }
        if (const auto *doc = current(); doc && doc->source->textCursor().hasSelection()) {
            const auto selected = doc->source->textCursor().selectedText();
            if (!selected.contains(QChar::ParagraphSeparator)) queryEdit->setText(selected);
        }
        searchDock->show();
        searchDock->raise();
        searchDock->activateWindow();
        queryEdit->setFocus();
        queryEdit->selectAll();
    }
    void findNext(bool backwards = false) {
        auto *doc = current();
        if (!doc || !queryEdit || queryEdit->text().isEmpty()) return;
        const auto term = queryEdit->text();
        const auto original = doc->source->textCursor();
        QTextDocument::FindFlags flags;
        if (backwards) flags |= QTextDocument::FindBackward;
        if (caseCheck->isChecked()) flags |= QTextDocument::FindCaseSensitively;
        if (wordCheck->isChecked()) flags |= QTextDocument::FindWholeWords;
        if (doc->source->isHidden()) setMode(true, false);
        QRegularExpression regex(term, caseCheck->isChecked() ? QRegularExpression::NoPatternOption
                                                             : QRegularExpression::CaseInsensitiveOption);
        if (regexCheck->isChecked() && !regex.isValid()) {
            searchFeedback->setText(regex.errorString());
            return;
        }
        auto *document = doc->source->document();
        auto find = [&](const QTextCursor &cursor) {
            return regexCheck->isChecked() ? document->find(regex, cursor, flags) : document->find(term, cursor, flags);
        };
        auto hit = find(original);
        bool wrapped = false;
        if (hit.isNull()) {
            QTextCursor edge(document);
            edge.movePosition(backwards ? QTextCursor::End : QTextCursor::Start);
            hit = find(edge);
            wrapped = true;
        }
        if (hit.isNull()) { searchFeedback->setText(tr("No matches")); return; }
        doc->source->setTextCursor(hit);
        doc->source->ensureCursorVisible();
        searchFeedback->setText(wrapped ? tr("Wrapped to line %1").arg(hit.blockNumber() + 1)
                                         : tr("Line %1").arg(hit.blockNumber() + 1));
    }

    bool writeDefinition(const QString &path, const QJsonObject &definition) {
        QSaveFile out(path);
        const auto data = QJsonDocument(definition).toJson();
        if (out.open(QIODevice::WriteOnly) && out.write(data) == data.size() && out.commit())
            return true;
        problem(out.errorString());
        return false;
    }
    void createProject() {
        const auto root = QFileDialog::getExistingDirectory(this, tr("Project root"), activeRoot);
        if (root.isEmpty()) return;
        const auto output = QFileDialog::getSaveFileName(this, tr("Create project"), QDir(root).filePath("project.edx"),
                                                        tr("MyEd Project (*.edx)"));
        if (output.isEmpty()) return;
        const QDir anchor(QFileInfo(output).absolutePath());
        if (!writeDefinition(output, {{"schemaVersion", 1}, {"name", QFileInfo(root).fileName()},
                {"root", anchor.relativeFilePath(root)}, {"languages", QJsonObject{}},
                {"requirements", QJsonObject{}}, {"tasks", QJsonObject{}}})) return;
        auto next = projects;
        next.append(readProject(output));
        setProjects(next, next.size() - 1);
    }
    void saveProject() {
        const int row = projectsView.currentRow();
        if (row < 0 || row >= projects.size()) return;
        auto project = projects.at(row);
        bool accepted;
        auto name = QInputDialog::getText(this, tr("Save project"), tr("Project name"),
                                        QLineEdit::Normal, project.name, &accepted).trimmed();
        if (!accepted || name.isEmpty()) return;
        auto data = loadObject(project.file);
        if (data.isEmpty()) { problem(tr("Project definition is missing or invalid.")); return; }
        data.insert("name", name);
        if (writeDefinition(project.file, data)) {
            project.name = name;
            projects[row] = project;
            projectsView.item(row)->setText(name);
        }
    }
    void saveWorkspace(bool create = false) {
        auto path = workspace;
        if (create || path.isEmpty())
            path = QFileDialog::getSaveFileName(this, tr("Save workspace"), QDir(activeRoot).filePath("workspace.edw"),
                                              tr("MyEd Workspace (*.edw)"));
        if (path.isEmpty()) return;
        auto data = loadObject(path);
        QJsonArray paths;
        const QDir anchor(QFileInfo(path).absolutePath());
        for (const auto &project : projects) paths.append(anchor.relativeFilePath(project.file));
        data.insert("schemaVersion", 1);
        data.insert("projects", paths);
        if (!data.contains("name")) data.insert("name", QFileInfo(path).completeBaseName());
        if (writeDefinition(path, data)) {
            workspace = path;
            updateContext();
        }
    }
    void saveLayout() {
        bool accepted;
        const auto name = QInputDialog::getText(this, tr("Save layout"), tr("Layout name"),
                                              QLineEdit::Normal, {}, &accepted).trimmed();
        if (!accepted || name.isEmpty()) return;
        QSettings settings;
        auto layouts = settings.value("workspace/layouts").toMap();
        if (layouts.contains(name) && QMessageBox::question(this, tr("Replace layout"),
                tr("Replace the saved layout %1?").arg(name)) != QMessageBox::Yes) return;
        layouts.insert(name, saveState(1));
        settings.setValue("workspace/layouts", layouts);
    }
    void openLayout() {
        const auto layouts = QSettings().value("workspace/layouts").toMap();
        auto names = layouts.keys();
        const auto preset = tr("Development (default)");
        names.prepend(preset);
        bool accepted;
        const auto name = QInputDialog::getItem(this, tr("Open layout"), tr("Layout"),
                                              names, 0, false, &accepted);
        if (accepted) restoreState(name == preset ? defaultLayout : layouts.value(name).toByteArray(), 1);
    }
    static QString languageId(const Document *doc) {
        if (doc->language == "C/C++")
            return QFileInfo(doc->path).suffix().toLower() == "c" ? "c" : "cpp";
        const auto plugin = syntaxDefinitions().constFind(doc->language);
        if (plugin != syntaxDefinitions().cend()) return plugin->id;
        return doc->language.toLower();
    }
    static QString serverKey(const Document *doc) {
        const auto plugin = syntaxDefinitions().constFind(doc->language);
        if (plugin != syntaxDefinitions().cend()) return "syntax-" + plugin->id;
        const auto id = languageId(doc);
        return id == "c" || id == "cpp" ? QString("clangd") : id == "python" ? QString("pylsp")
             : id == "perl" ? QString("perlnavigator") : QString();
    }
    void startLanguageServer(bool interactive = true) {
        const auto *doc = current();
        if (!doc || doc->path.isEmpty() || serverKey(doc).isEmpty()) {
            if (interactive) statusBar()->showMessage(tr("Open or save a supported source file to start its language server."), 6000);
            return;
        }
        const auto key = serverKey(doc);
        const auto configured = QSettings().value("lsp/" + key).toString().trimmed();
        if (configured.isEmpty() && key.startsWith("syntax-")) {
            if (interactive) statusBar()->showMessage(tr("Configure a language server command for this syntax first."), 6000);
            return;
        }
        QStringList args = configured.isEmpty() ? QStringList{key} : QProcess::splitCommand(configured);
        if (key == "perlnavigator" && configured.isEmpty()) args.append("--stdio");
        if (args.isEmpty()) return;
        auto program = args.takeFirst();
        if (!QFileInfo(program).isAbsolute()) program = QStandardPaths::findExecutable(program, languageServerPaths());
        if (program.isEmpty() || !QFileInfo(program).isFile()) {
            if (!interactive) return;
            if (QMessageBox::question(this, tr("Find language server"),
                tr("MyEd could not locate %1. Browse to the installed executable?").arg(key)) != QMessageBox::Yes) return;
            program = QFileDialog::getOpenFileName(this, tr("Select %1 executable").arg(key));
            if (program.isEmpty()) return;
            QSettings().setValue("lsp/" + key, QStringLiteral("\"%1\"").arg(QDir::toNativeSeparators(program)));
        }
        QString root = QFileInfo(doc->path).absolutePath();
        if (!activeRoot.isEmpty()) {
            const auto relative = QDir(activeRoot).relativeFilePath(doc->path);
            if (!QDir::isAbsolutePath(relative) && relative != ".." && !relative.startsWith("../"))
                root = activeRoot;
        }
        if (key == "clangd" && QFileInfo(QDir(root).filePath("build/compile_commands.json")).isFile()
            && !QFileInfo(QDir(root).filePath("compile_commands.json")).isFile())
            args.append("--compile-commands-dir=" + QDir(root).filePath("build"));
        statusBar()->showMessage(tr("Starting %1").arg(QDir::toNativeSeparators(program)), 8000);
        if (key == "clangd" && !args.contains("--background-index") && !args.contains("--background-index=false"))
            args.append("--background-index");
        outlineKind = key;
        outline.start(program, args, root);
        refreshOutline();
    }
    void configureServer() {
        const auto *doc = current();
        if (!doc || serverKey(doc).isEmpty()) return;
        const auto key = serverKey(doc);
        QSettings settings;
        bool accepted;
        auto command = QInputDialog::getText(this, tr("Language server command"),
            tr("Executable and arguments for %1").arg(key), QLineEdit::Normal,
            settings.value("lsp/" + key, key.startsWith("syntax-") ? QString() :
                key == "perlnavigator" ? key + " --stdio" : key).toString(), &accepted);
        if (accepted) settings.setValue("lsp/" + key, command.trimmed());
    }
    void refreshOutline(bool clear = true) {
        if (clear) {
            symbols.clear();
            problems.clear();
        }
        const auto *doc = current();
        if (!doc || serverKey(doc) != outlineKind || !outline.running()) {
            outline.update({}, {}, {});
            return;
        }
        outline.update(doc->path, languageId(doc), doc->source->toPlainText());
    }
    QLineEdit symbolFilter;
    void filterSymbols() {
        const auto filter = symbolFilter.text().trimmed();
        const auto visit = [&](auto &&self, QTreeWidgetItem *item) -> bool {
            bool childMatches = false;
            for (int i = 0; i < item->childCount(); ++i) childMatches |= self(self, item->child(i));
            const bool visible = childMatches || item->text(0).contains(filter, Qt::CaseInsensitive) ||
                item->text(1).contains(filter, Qt::CaseInsensitive);
            item->setHidden(!visible);
            if (!filter.isEmpty() && childMatches) item->setExpanded(true);
            return visible;
        };
        for (int i = 0; i < symbols.topLevelItemCount(); ++i) visit(visit, symbols.topLevelItem(i));
    }
    void addSymbols(const QJsonArray &values, QTreeWidgetItem *parent = nullptr, int depth = 0) {
        if (depth > 48) return;
        for (const auto &value : values) {
            const auto definition = value.toObject();
            const auto name = definition.value("name").toString();
            if (name.isEmpty()) continue;
            const auto kind = definition.value("kind").toInt();
            QString label;
            switch (kind) {
            case 5: label = tr("Class"); break;
            case 6: label = tr("Method"); break;
            case 7: label = tr("Property"); break;
            case 8: label = tr("Field"); break;
            case 9: label = tr("Constructor"); break;
            case 10: label = tr("Enum"); break;
            case 11: label = tr("Interface"); break;
            case 12: label = tr("Function"); break;
            case 13: label = tr("Variable"); break;
            case 14: label = tr("Constant"); break;
            case 23: label = tr("Struct"); break;
            default: label = tr("Symbol"); break;
            }
            const auto location = definition.value("location").toObject();
            auto range = definition.value("selectionRange").toObject();
            if (range.isEmpty()) range = location.value("range").toObject();
            const auto position = range.value("start").toObject();
            auto *item = new QTreeWidgetItem(QStringList{name, label});
            item->setIcon(0, codeIcon(&symbols, kind, false));
            item->setToolTip(0, definition.value("detail").toString());
            if (parent) parent->addChild(item); else symbols.addTopLevelItem(item);
            item->setData(0, Qt::UserRole, position.value("line").toInt(-1));
            item->setData(0, Qt::UserRole + 1, position.value("character").toInt());
            item->setData(0, Qt::UserRole + 2, location.value("uri").toString());
            addSymbols(definition.value("children").toArray(), item, depth + 1);
            if (depth == 0) item->setExpanded(true);
        }
    }
    void showDiagnostics(const QJsonArray &entries) {
        problems.clear();
        for (const auto &entry : entries) {
            const auto issue = entry.toObject();
            const auto start = issue.value("range").toObject().value("start").toObject();
            const int line = start.value("line").toInt(-1);
            if (line < 0) continue;
            const int severity = issue.value("severity").toInt();
            const auto kind = severity == 1 ? tr("Error") : severity == 2 ? tr("Warning")
                            : severity == 3 ? tr("Information") : severity == 4 ? tr("Hint") : tr("Diagnostic");
            const auto message = issue.value("message").toString();
            auto *item = new QTreeWidgetItem(&problems, QStringList{kind, QString::number(line + 1), message});
            item->setData(0, Qt::UserRole, line);
            item->setData(0, Qt::UserRole + 1, start.value("character").toInt());
            item->setToolTip(2, message);
        }
    }
    void requestDefinition(bool declaration = false) {
        const auto *doc = current();
        if (!doc || serverKey(doc).isEmpty()) {
            statusBar()->showMessage(tr("F12 works in saved C, C++, Python and Perl source files."), 8000);
            return;
        }
        if (doc->path.isEmpty()) {
            statusBar()->showMessage(tr("Save this source file before using Go to Definition."), 8000);
            return;
        }
        if (!outline.running() || serverKey(doc) != outlineKind) {
            startLanguageServer();
            if (outline.running()) statusBar()->showMessage(
                tr("Starting the language server. Press F12 when it is ready."), 8000);
            return;
        }
        const auto cursor = doc->source->textCursor();
        if (!outline.goToDefinition(cursor.blockNumber(), cursor.positionInBlock(), declaration, true))
            statusBar()->showMessage(tr("Start the language server before going to a definition."), 5000);
    }
    void displayDefinition(const QJsonValue &result) {
        const auto list = result.isArray() ? result.toArray() : QJsonArray{result};
        for (const auto &value : list) {
            const auto target = value.toObject();
            const bool link = target.contains("targetUri");
            const auto uri = QUrl(target.value(link ? "targetUri" : "uri").toString());
            if (!uri.isLocalFile() || !QFileInfo(uri.toLocalFile()).isFile()) continue;
            const auto start = target.value(link ? "targetSelectionRange" : "range").toObject().value("start").toObject();
            const bool cppHeader = current() && current()->language == "C/C++" &&
                QFileInfo(uri.toLocalFile()).suffix().isEmpty();
            openFile(uri.toLocalFile());
            if (cppHeader && current() && current()->path == QFileInfo(uri.toLocalFile()).canonicalFilePath())
                selectSyntax("C/C++");
            if (current() && current()->path == QFileInfo(uri.toLocalFile()).canonicalFilePath())
                navigatePosition(start.value("line").toInt(-1), start.value("character").toInt());
            return;
        }
        statusBar()->showMessage(tr("No local source definition found."), 5000);
    }
    void navigateSymbol(QTreeWidgetItem *item) {
        const int line = item->data(0, Qt::UserRole).toInt();
        const int column = item->data(0, Qt::UserRole + 1).toInt();
        const auto uri = QUrl(item->data(0, Qt::UserRole + 2).toString());
        if (uri.isLocalFile()) {
            const auto path = QFileInfo(uri.toLocalFile()).canonicalFilePath();
            if (path.isEmpty()) return;
            openFile(path);
            if (!current() || current()->path != path) return;
        }
        navigatePosition(line, column);
    }
    void navigatePosition(int line, int column) {
        auto *doc = current();
        if (!doc || line < 0) return;
        const auto block = doc->source->document()->findBlockByNumber(line);
        if (!block.isValid()) return;
        QTextCursor cursor(block);
        const auto offset = qBound(0, column, block.length() - 1);
        cursor.setPosition(block.position() + offset);
        if (doc->source->isHidden()) setMode(true, false);
        doc->source->setTextCursor(cursor);
        doc->source->centerCursor();
        doc->source->setFocus();
    }

    QDockWidget *dock(const QString &title, QWidget *content, Qt::DockWidgetArea area) {
        auto *panel = new QDockWidget(title, this);
        panel->setWidget(content);
        addDockWidget(area, panel);
        return panel;
    }
    static QJsonObject loadObject(const QString &path) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly) || file.size() > 2 * 1024 * 1024) return {};
        return QJsonDocument::fromJson(file.readAll()).object();
    }
    static Project readProject(const QString &path) {
        const auto data = loadObject(path);
        const auto name = data.value("name").toString();
        if (data.value("schemaVersion").toInt() != 1 || name.isEmpty()) return {};
        const QFileInfo definition(path);
        const QFileInfo root(definition.dir().absoluteFilePath(data.value("root").toString(".")));
        if (!root.isDir()) return {};
        return {definition.canonicalFilePath(), name, root.canonicalFilePath()};
    }
    void setProjects(const QList<Project> &next, int row = -1) {
        const QSignalBlocker blocked(&projectsView);
        projects = next;
        projectsView.clear();
        for (const auto &project : projects) projectsView.addItem(project.name);
        if (row >= 0 && row < projects.size()) projectsView.setCurrentRow(row);
        updateContext();
    }
    void updateContext() {
        const int row = projectsView.currentRow();
        if (closeFolderAction) closeFolderAction->setEnabled(!standaloneFolder.isEmpty());
        if (closeWorkspaceAction) closeWorkspaceAction->setEnabled(!workspace.isEmpty());
        if (closeProjectAction) closeProjectAction->setEnabled(row >= 0);
        activeRoot = !standaloneFolder.isEmpty() ? standaloneFolder : row >= 0 ? projects[row].root : QString{};
        if (activeRoot.isEmpty()) {
            tree.setRootIndex({});
            tree.setEnabled(false);
        } else {
            tree.setEnabled(true);
            tree.setRootIndex(model.setRootPath(activeRoot));

        }
        syncConsole();
        statusBar()->showMessage(activeRoot);
        indexWorkspace();
    }
    void showTerminal() {
        syncConsole();
        terminalDock->show();
        terminalDock->raise();
        terminal.activate();
    }
    void syncConsole() {
        console.directory = activeRoot;
        if (console.directory.isEmpty() && current() && !current()->path.isEmpty())
            console.directory = QFileInfo(current()->path).absolutePath();
        if (console.directory.isEmpty()) console.directory = QDir::homePath();
        terminal.directory = console.directory;
    }
    void problem(const QString &message) { QMessageBox::warning(this, tr("MyEd Native"), message); }
    void addDocument(const QString &path, const QString &text) {
        auto *doc = new Document(path, text);
        doc->source->applyFont(codeFont());
        doc->source->setMinimapVisible(QSettings().value("editor/minimap", false).toBool());
        doc->source->workspaceCompletions = [this](const QString &language) {
            const auto found = projectSymbols.constFind(language);
            return found == projectSymbols.cend() ? QStringList() : found.value().values();
        };
        doc->source->inspectSymbol = [this, doc](Editor *editor, int position, bool jump, bool declaration) {
            if (current() != doc || doc->path.isEmpty() || serverKey(doc).isEmpty()) return;
            QTextCursor target(editor->document());
            target.setPosition(position);
            if (jump) {
                if (!outline.running() || outlineKind != serverKey(doc)) startLanguageServer();
                if (!outline.goToDefinition(target.blockNumber(), target.positionInBlock(), declaration, true))
                    statusBar()->showMessage(tr("Language server is starting. Try again when it is ready."), 5000);
            } else if (outlineKind == serverKey(doc)) {
                hoverEditor = editor;
                hoverPosition = position;
                outline.requestHover(target.blockNumber(), target.positionInBlock(), ++hoverId);
            }
        };
        doc->source->semanticCompletion = [this, doc](Editor *editor) {
            if (current() != doc || doc->path.isEmpty() || serverKey(doc).isEmpty()) return;
            if (!outline.running() || outlineKind != serverKey(doc)) startLanguageServer(false);
            if (!outline.running() || outlineKind != serverKey(doc)) return;
            const auto cursor = editor->textCursor();
            completionEditor = editor;
            completionPosition = cursor.position();
            completionGeneration = editor->completionGeneration;
            outline.requestCompletions(cursor.blockNumber(), cursor.positionInBlock(), ++completionId);
        };
        connect(doc->source, &QPlainTextEdit::textChanged, this, [this, doc] {
            if (current() != doc || !doc->source->hasFocus()) return;
            QTimer::singleShot(0, doc, [this, doc] {
                if (current() != doc) return;
                const auto cursor = doc->source->textCursor();
                const auto left = cursor.block().text().left(cursor.positionInBlock());
                if (left.endsWith('(') || left.endsWith(',')) requestSignature(false);
                else if (left.endsWith(')') || left.trimmed().isEmpty()) doc->source->hideSignature();
            });
        });
        doc->source->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(doc->source, &QWidget::customContextMenuRequested, this, [this, doc](const QPoint &position) {
            auto menu = std::unique_ptr<QMenu>(doc->source->createStandardContextMenu());
            menu->addSeparator();
            menu->addAction(tr("Find in document…"), this, [this] { showFind(); });
            menu->addAction(tr("Find next"), this, [this] { findNext(); });
            menu->addAction(tr("Go to Definition"), this, [this] { requestDefinition(); });
            menu->exec(doc->source->viewport()->mapToGlobal(position));
        });
        connect(doc->source, &QPlainTextEdit::textChanged, this, [this, doc] {
            if (current() == doc && outline.running()) refreshOutline(false);
        });
        const auto index = tabs.addTab(doc, tr("Untitled"));
        tabs.setCurrentIndex(index);
        connect(doc->source->document(), &QTextDocument::modificationChanged, this, [this, doc] { label(doc); });
        connect(doc->source, &QPlainTextEdit::cursorPositionChanged, this, [this] { updateEditorStatus(); });
        connect(doc->source, &QPlainTextEdit::selectionChanged, this, [this] { updateEditorStatus(); });
        label(doc);
        doc->source->setFocus();
    }
    void updateEditorStatus() {
        const auto *doc = current();
        if (!doc) { editorStatus.clear(); return; }
        const auto cursor = doc->source->textCursor();
        editorStatus.setText(tr("%1   |   Ln %2, Col %3   |   %4 selected   |   %5   |   %6   |   %7 pt")
            .arg(doc->language).arg(cursor.blockNumber() + 1).arg(cursor.positionInBlock() + 1)
             .arg(qAbs(cursor.anchor() - cursor.position()))
            .arg(doc->utf8Bom ? "UTF-8 BOM" : "UTF-8")
            .arg(doc->lineEnding == "\r\n" ? "CRLF" : doc->lineEnding == "\r" ? "CR" : "LF")
            .arg(doc->source->font().pointSize()));
    }
    void label(Document *doc) {
        const auto name = doc->path.isEmpty() ? tr("Untitled") : QFileInfo(doc->path).fileName();
        tabs.setTabText(tabs.indexOf(doc), name + (doc->source->document()->isModified() ? "*" : ""));
        updateTitle();
    }
    void showAbout() {
        QDialog dialog(this);
        dialog.setWindowTitle(tr("About MyEd Native"));
        dialog.resize(490, 270);
        auto *layout = new QVBoxLayout(&dialog);
        auto *pages = new QTabWidget(&dialog);
        layout->addWidget(pages);
        const auto addPage = [pages](const QString &title, const QString &html) {
            auto *page = new QTextBrowser(pages);
            page->setOpenExternalLinks(true);
            page->setHtml(html);
            pages->addTab(page, title);
        };
        addPage(tr("About"), tr("<h2>MyEd Native %1</h2>"
            "<p>Open-source code and Markdown editor</p>"
            "<p>Copyright © 2026 Ahmed Salama</p>"
            "<p><a href='https://www.salamanetwork.com'>www.salamanetwork.com</a><br>"
            "<a href='https://github.com/salamanetwork/MyEd-Native'>MyEd Native on GitHub</a></p>")
            .arg(QCoreApplication::applicationVersion().toHtmlEscaped()));
        addPage(tr("Technology"), tr("<h3>Technology</h3><ul>"
            "<li>C++20 and Qt Widgets (Qt %1)</li>"
            "<li>Windows ConPTY for integrated shell sessions</li>"
            "<li>Language Server Protocol for code navigation and completion</li>"
            "<li>CMake, GitHub Actions and Inno Setup</li>"
            "<li>Fira Code font, SIL Open Font License</li></ul>").arg(QString::fromLatin1(qVersion())));
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
        connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        layout->addWidget(buttons);
        dialog.exec();
    }
    void updateTitle() {
        const auto name = QStringLiteral("MyEd Native %1").arg(QCoreApplication::applicationVersion());
        setWindowTitle(current() ? tabs.tabText(tabs.currentIndex()) + QStringLiteral(" — ") + name : name);
    }
    void openFile(const QString &path, bool report = true) {
        QFileInfo info(path);
        const auto canonical = info.canonicalFilePath();
        for (int i = 0; i < tabs.count(); ++i) {
            if (!canonical.isEmpty() && static_cast<Document *>(tabs.widget(i))->path == canonical) {
                tabs.setCurrentIndex(i);
                return;
            }
        }
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly) || file.size() > 8 * 1024 * 1024) {
            if (report) problem(tr("Could not read file, or it exceeds 8 MiB: %1").arg(path));
            return;
        }
        const auto bytes = file.readAll();
        QStringDecoder decode(QStringDecoder::Utf8);
        const QString text = decode(bytes);
        if (decode.hasError() || text.contains(QChar::Null)) {
            if (report) problem(tr("Only UTF-8 text files are supported by this build."));
            return;
        }
        const auto index = tabs.count() == 1 && current()->path.isEmpty()
            && current()->source->document()->isEmpty() && !current()->source->document()->isModified() ? 0 : -1;
        if (index == 0) closeTab(index);
        addDocument(canonical, text);
        current()->utf8Bom = bytes.startsWith("\xef\xbb\xbf");
        if (bytes.contains("\r\n")) current()->lineEnding = "\r\n";
        else if (bytes.contains('\r')) current()->lineEnding = "\r";
    }
    bool save(Document *doc, bool as = false) {
        auto path = doc->path;
        if (as || path.isEmpty()) path = QFileDialog::getSaveFileName(this, tr("Save File"), path);
        if (path.isEmpty()) return false;
        QSaveFile file(path);
        auto bytes = doc->source->toPlainText().toUtf8();
        if (doc->lineEnding != "\n") bytes.replace("\n", doc->lineEnding);
        if (doc->utf8Bom) bytes.prepend("\xef\xbb\xbf");
        if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
            problem(file.errorString());
            return false;
        }
        const auto previousPath = doc->path;
        doc->path = QFileInfo(path).canonicalFilePath();
        if (QFileInfo(previousPath).suffix() != QFileInfo(doc->path).suffix()) {
            doc->setLanguage(Document::detect(doc->path));
            if (!doc->canPreview()) setMode(true, false);
        }
        updateEditorStatus();
        doc->preview->document()->setBaseUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath() + '/'));
        doc->source->document()->setModified(false);
        label(doc);
        syncConsole();
        refreshOutline();
        return true;
    }
    bool confirm(Document *doc) {
        if (!doc->source->document()->isModified()) return true;
        const auto answer = QMessageBox::question(this, tr("Unsaved Changes"),
            tr("Save changes to %1?").arg(tabs.tabText(tabs.indexOf(doc))),
            QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
        return answer == QMessageBox::Discard || (answer == QMessageBox::Save && save(doc));
    }
    void closeTab(int index) {
        auto *doc = static_cast<Document *>(tabs.widget(index));
        if (doc && confirm(doc)) { tabs.removeTab(index); doc->deleteLater(); }
    }
    void setMode(bool source, bool preview) {
        auto *doc = current();
        if (!doc || (preview && !doc->canPreview())) return;
        doc->source->setVisible(source);
        doc->preview->setVisible(preview);
        if (preview) doc->refresh();
    }
};

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("MyEd Native"));
    app.setApplicationVersion(QStringLiteral("0.1.1"));
    app.setOrganizationName(QStringLiteral("MyEd"));
    QFontDatabase::addApplicationFont(QCoreApplication::applicationDirPath() + "/fonts/FiraCode-Medium.ttf");
    loadSyntaxDefinitions();
    Window window;
    if (app.arguments().contains(QStringLiteral("--smoke"))) {
        if (!window.verifyContexts()) return 5;
        SyntaxDefinition definition;
        const QJsonObject syntax{{"schemaVersion", 1}, {"id", "myed-test"}, {"name", "MyEd Test"},
            {"extensions", QJsonArray{"myed-test"}}, {"keywords", QJsonArray{"sample"}}};
        if (!parseSyntaxDefinition(syntax, definition)) return 25;
        syntaxDefinitions().insert(definition.name, definition);
        Document custom("sample.myed-test", "sample");
        if (custom.language != definition.name || !Syntax::keywords(custom.language).contains("sample")) return 26;
        syntaxDefinitions().remove(definition.name);
        Document json("settings.json", "{\"enabled\":true}");
        json.refresh();
        if (!json.canPreview() || !json.preview->toPlainText().contains("\"enabled\": true")) return 6;
        Document cpp("sample.cpp", "int main() { return 0; }");
        if (cpp.canPreview() || cpp.language != "C/C++") return 7;
        cpp.source->adjustZoom(1);
        if (cpp.source->zoom != 1) return 8;
        cpp.source->setDirection(Qt::RightToLeft);
        if (cpp.source->document()->defaultTextOption().textDirection() != Qt::RightToLeft) return 9;
        Document braces("sample.cpp", "int add(int a, int b) {");
        braces.source->moveCursor(QTextCursor::End);
        QKeyEvent newline(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
        QApplication::sendEvent(braces.source, &newline);
        if (braces.source->toPlainText() != "int add(int a, int b) {\n    ") return 27;
        QKeyEvent closeBrace(QEvent::KeyPress, Qt::Key_BraceRight, Qt::NoModifier, "}");
        QApplication::sendEvent(braces.source, &closeBrace);
        if (braces.source->toPlainText() != "int add(int a, int b) {\n}") return 28;
        Document python("sample.py", "def greet():");
        python.source->moveCursor(QTextCursor::End);
        const auto enter = [&] {
            QKeyEvent key(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
            QApplication::sendEvent(python.source, &key);
        };
        enter();
        if (python.source->textCursor().block().text() != "    ") return 10;
        python.source->insertPlainText("pass");
        enter();
        if (python.source->textCursor().block().text() != "    ") return 11;
        enter();
        if (!python.source->textCursor().block().text().isEmpty()) return 12;
        python.source->setPlainText("def greet():\n\tpass");
        python.source->convertIndentation(true);
        if (python.source->toPlainText() != "def greet():\n    pass") return 13;
        python.source->undo();
        if (python.source->toPlainText() != "def greet():\n\tpass") return 14;
        CommandConsole console;
        if (console.process.state() != QProcess::NotRunning || !console.output.toPlainText().isEmpty())
            return 1;
#ifdef Q_OS_WIN
        if (!TerminalSession::verifyRedraw()) return 29;
        const auto command = QStringLiteral("Write-Output ('MYED_' + 'COMMAND_OK')");
#else
        const auto command = QStringLiteral("printf 'MYED_%s' COMMAND_OK");
#endif
        if (!console.run(command)) return 2;
        QObject::connect(&console.process, &QProcess::finished, &app, [&](int code) {
            app.exit(code == 0 && console.output.toPlainText().count(QStringLiteral("MYED_COMMAND_OK")) == 1 ? 0 : 3);
        });
        QTimer::singleShot(8000, &app, [&] { console.stop(); app.exit(4); });
        return app.exec();
    }
    const bool earlyLayout = QSettings().value("startup/layoutBeforeShow", true).toBool();
    if (earlyLayout) window.restoreLayout();
    window.show();
    QTimer::singleShot(0, &window, [&window, earlyLayout] {
        if (!earlyLayout) window.restoreLayout();
        window.restoreSession();
    });
    return app.exec();
}
