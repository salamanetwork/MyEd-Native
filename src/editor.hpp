#pragma once
#include "completion_policy.hpp"

#include "syntax.hpp"
#include "content_tools.hpp"
#include "code_structure.hpp"
#include "edit_history.hpp"
#include "spaced_plain_layout.hpp"
#include <QPlainTextEdit>
#include <QStandardItemModel>
#include <QCompleter>
#include <QAbstractItemView>
#include <QTimer>
#include <QLabel>
#include <QFontDatabase>
#include <QSettings>
#include <QToolTip>
#include <QScreen>
#include <QMouseEvent>
#include <QKeyEvent>
#include <QWheelEvent>
#include <QTextBlock>
#include <QScrollBar>
#include <QPainter>
#include <QTextBrowser>
#include <QDesktopServices>
#include <QStyle>
#include <QSet>
#include <QClipboard>
#include <QMimeData>
#include <functional>
#include <algorithm>
#include <climits>

inline QString lspText(const QJsonValue &value) {
    if (value.isString()) return value.toString();
    if (value.isObject()) {
        const auto object = value.toObject();
        const auto text = object.value("value").toString();
        const auto language = object.value("language").toString();
        return language.isEmpty() ? text : "~~~" + language + "\n" + text + "\n~~~";
    }
    QStringList parts;
    for (const auto &part : value.toArray()) {
        const auto text = lspText(part);
        if (!text.isEmpty()) parts.append(text);
    }
    return parts.join("\n\n");
}

inline QIcon codeIcon(QWidget *widget, int kind, bool completion) {
    const bool callable = completion ? kind == 2 || kind == 3 || kind == 4
                                     : kind == 6 || kind == 9 || kind == 12;
    const bool type = completion ? kind == 7 || kind == 8 || kind == 13 || kind == 22
                                 : kind == 5 || kind == 10 || kind == 11 || kind == 23;
    return widget->style()->standardIcon(callable ? QStyle::SP_CommandLink
        : type ? QStyle::SP_DirIcon : QStyle::SP_FileIcon);
}

class Editor : public QPlainTextEdit {
public:
    Editor(const QString &text, QWidget *parent) : QPlainTextEdit(text, parent), history(document()) {
        auto font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
        font.setPointSize(14);
        setFont(font);
        setLineWrapMode(QPlainTextEdit::NoWrap);
        document()->setDocumentLayout(new SpacedPlainLayout(document()));
        applyIndentSettings();
        gutter.setObjectName("lineNumberGutter");
        connect(this, &QPlainTextEdit::blockCountChanged, this, [this] { updateGutter(); });
        connect(this, &QPlainTextEdit::updateRequest, this, [this](const QRect &, int) { gutter.update(); if (!minimap.isHidden()) minimap.update(); });
        connect(this, &QPlainTextEdit::cursorPositionChanged, this, [this] { markLine(); viewport()->update(); });
        connect(this, &QPlainTextEdit::textChanged, this, [this] {
            if (!foldedLines.isEmpty()) unfoldAll();
            structureRevision = -1;
        });
        completion.setWidget(this);
        completion.setCaseSensitivity(Qt::CaseInsensitive);
        completion.setModel(&suggestions);
        completion.setCompletionRole(Qt::UserRole + 1);
        completion.setMaxVisibleItems(12);
        completion.popup()->setFont(font);
        completion.popup()->installEventFilter(this);
        completionDocs.setReadOnly(true);
        completionDocs.setOpenLinks(false);
        connect(&completionDocs, &QTextBrowser::anchorClicked, this, [](const QUrl &url) {
            if (url.scheme() == "https" || url.scheme() == "http") QDesktopServices::openUrl(url);
        });
        completionDocs.setAutoFillBackground(true);
        completionDocs.setWindowFlags(Qt::ToolTip | Qt::FramelessWindowHint);
        completionDocs.setAttribute(Qt::WA_ShowWithoutActivating);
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
                    if (activeSnippetBodies.contains(word)) {
                        setTextCursor(cursor);
                        insertSnippet(activeSnippetBodies.value(word));
                    } else {
                        cursor.insertText(word);
                        setTextCursor(cursor);
                    }
                });
        completionTimer.setSingleShot(true);
        completionTimer.setInterval(completionDelay(editorLanguage));
        connect(&completionTimer, &QTimer::timeout, this, [this] {
            if (hasFocus() && !textCursor().hasSelection() && semanticCompletion) semanticCompletion(this);
        });
        highlighter = new Syntax(document());
        const bool large=QSettings().value("files/largeFileMode",true).toBool()&&text.size()*qint64(2)>=qBound(128,QSettings().value("files/largeFileThresholdKiB",1024).toInt(),8192)*qint64(1024);
        setProperty("largeFileMode",large);if(large)highlighter->setDocument(nullptr);
        initialized = true;
        setReadingMode(QSettings().value("editor/readingMode", false).toBool());
        updateGutter();
        markLine();
    }

    ~Editor() override { completion.popup()->removeEventFilter(this); }

    void copyHistoryFrom(const Editor &other) { history.copyFrom(other.history); }
    void undo() { replay(false); }
    void redo() { replay(true); }
    bool hasUndo() const { return history.canUndo(); }
    bool hasRedo() const { return history.canRedo(); }
    void replay(bool forward, QPlainTextEdit *target = nullptr) {
        if (isReadOnly()) return;
        extraCarets.clear();
        snippetStops.clear();
        const auto cursor = history.apply(forward);
        if (!cursor.isNull()) (target ? target : this)->setTextCursor(cursor);
    }

    void completeStatement() {
        if (isReadOnly()) return;
        auto cursor = textCursor();
        cursor.movePosition(QTextCursor::EndOfBlock);
        const auto text = cursor.block().text().trimmed();
        const bool semicolon = QStringList{"C/C++", "Java", "JavaScript", "TypeScript", "Rust", "PHP", "Perl"}
            .contains(editorLanguage);
        if (!semicolon || text.isEmpty() || text.endsWith(';') || text.endsWith('{') ||
            text.endsWith('}') || text.startsWith("//") || text.startsWith('#')) return;
        cursor.insertText(";");
        setTextCursor(cursor);
    }
    void addCaretVertically(bool above) {
        auto caret = extraCarets.isEmpty() ? textCursor() : extraCarets.last();
        if (!caret.movePosition(above ? QTextCursor::Up : QTextCursor::Down)) return;
        extraCarets.append(caret);
        normalizeCarets();
        markLine();
    }
    void selectNextOccurrence(bool skip = false) {
        auto caret = textCursor();
        if (!caret.hasSelection()) {
            caret.select(QTextCursor::WordUnderCursor);
            if (!caret.hasSelection()) return;
            setTextCursor(caret);
            return;
        }
        const auto word = caret.selectedText();
        const int start = extraCarets.isEmpty() ? caret.selectionEnd() : extraCarets.last().selectionEnd();
        auto found = document()->find(word, start);
        if (found.isNull()) found = document()->find(word, 0);
        if (found.isNull() || found.selectionStart() == caret.selectionStart()) return;
        if (skip && extraCarets.isEmpty()) { setTextCursor(found); markLine(); return; }
        if (skip) extraCarets.removeLast();
        extraCarets.append(found);
        normalizeCarets();
        markLine();
    }
    void splitSelectionCarets(bool rectangle) {
        extraCarets.clear();
        auto selection = textCursor();
        const int firstPosition = selection.selectionStart(), lastPosition = selection.selectionEnd();
        auto first = document()->findBlock(firstPosition);
        auto last = document()->findBlock(lastPosition);
        if (!first.isValid() || !last.isValid()) return;
        const int from = rectangle ? visualColumn(first.text(), firstPosition - first.position()) : 0;
        const int to = rectangle ? visualColumn(last.text(), lastPosition - last.position()) : 0;
        QList<QTextCursor> cursors;
        for (auto block = first; block.isValid(); block = block.next()) {
            QTextCursor caret(document());
            if (rectangle) {
                caret.setPosition(block.position() + offsetAtColumn(block.text(), qMin(from, to), false));
                caret.setPosition(block.position() + offsetAtColumn(block.text(), qMax(from, to), true), QTextCursor::KeepAnchor);
            } else {
                caret.setPosition(qMax(firstPosition, block.position()));
                caret.setPosition(qMin(lastPosition, block.position() + block.length() - 1), QTextCursor::KeepAnchor);
            }
            cursors.append(caret);
            if (block == last) break;
        }
        if (cursors.isEmpty()) return;
        setTextCursor(cursors.takeFirst());
        extraCarets = cursors;
        markLine();
    }

    int visualColumn(const QString &text, int offset) const {
        int column = 0;
        for (int i = 0; i < qMin(offset, int(text.size())); ++i)
            column += text.at(i) == '\t' ? indentWidth - column % indentWidth : 1;
        return column;
    }
    int offsetAtColumn(const QString &text, int target, bool roundUp) const {
        int column = 0;
        for (int i = 0; i < text.size(); ++i) {
            if (column >= target) return i;
            const int next = column + (text.at(i) == '\t' ? indentWidth - column % indentWidth : 1);
            if (next > target) return roundUp ? i + 1 : i;
            column = next;
        }
        return int(text.size());
    }

    void insertSnippet(const QString &source) {
        if (isReadOnly()) return;
        snippetStops.clear();
        QString expanded;
        const QRegularExpression pattern(R"(\$\{([0-9]+)(?::([^}]*))?\})");
        auto matches = pattern.globalMatch(source);
        qsizetype consumed = 0;
        struct Stop { int order, start, length; };
        QList<Stop> stops;
        while (matches.hasNext()) {
            const auto match = matches.next();
            expanded += source.mid(consumed, match.capturedStart() - consumed);
            const auto value = match.captured(2);
            stops.append({match.captured(1).toInt(), int(expanded.size()), int(value.size())});
            expanded += value;
            consumed = match.capturedEnd();
        }
        expanded += source.mid(consumed);
        auto cursor = textCursor();
        const int start = cursor.selectionStart();
        cursor.insertText(expanded);
        std::stable_sort(stops.begin(), stops.end(), [](const Stop &a, const Stop &b) {
            return (a.order == 0 ? INT_MAX : a.order) < (b.order == 0 ? INT_MAX : b.order);
        });
        for (const auto &stop : stops) {
            QTextCursor target(document());
            target.setPosition(start + stop.start);
            target.setPosition(start + stop.start + stop.length, QTextCursor::KeepAnchor);
            snippetStops.append(target);
        }
        snippetStop = 0;
        setTextCursor(snippetStops.isEmpty() ? cursor : snippetStops.first());
    }

    void setLanguage(const QString &kind) {
        structureRevision = -1; inlayLabels = {};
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

    void setReadingMode(bool enabled) {
        if (readingMode != enabled) {
            if (enabled) { previousWrap = lineWrapMode(); setLineWrapMode(QPlainTextEdit::WidgetWidth); }
            else setLineWrapMode(previousWrap);
            readingMode = enabled;
        }
        updateGutter();
    }
    void applyProjectIndent(int width, bool spaces, int tabs) {
        indentWidth=qBound(1,width,16); useSpaces=spaces;setTabStopDistance(fontMetrics().horizontalAdvance(' ')*qBound(1,tabs,16));
    }
    void applyIndentSettings() {
        history.setLimit(QSettings().value("editor/historyLimit", 20).toInt());
        QSettings settings;
        indentWidth = qBound(1, settings.value("editor/indentWidth", 4).toInt(), 8);
        useSpaces = settings.value("editor/indentSpaces", true).toBool();
        autoIndent = settings.value("editor/autoIndent", true).toBool();
        blankDedent = settings.value("editor/pythonBlankDedent", true).toBool();
        setTabStopDistance(fontMetrics().horizontalAdvance(' ') * indentWidth);
        appliedLineHeight = qBound(100, settings.value("editor/lineHeight", 100).toInt(), 250);
        static_cast<SpacedPlainLayout *>(document()->documentLayout())->setHeightPercent(appliedLineHeight);
        setCursorWidth(qBound(1, settings.value("editor/caretWidth", 1).toInt(), 8));
        caretSpotlight = settings.value("editor/caretSpotlight", false).toBool();
        readingColumns = qBound(40, settings.value("editor/readingColumns", 90).toInt(), 160);
        // The constructor calls this before the gutter has been constructed.
        if (initialized) setReadingMode(settings.value("editor/readingMode", false).toBool());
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
        if (!hasFocus() || isReadOnly() || textCursor().hasSelection())
            return;
        const auto prefix = completionPrefix();
        const QSettings options;
        const bool serverEnabled = completionOption("server", editorLanguage, true).toBool();
        const bool showSources = completionOption("showSources", editorLanguage, false).toBool();
        activeSnippetBodies.clear();
        if (snippetSuggestions && options.value("editor/snippetSuggestions", true).toBool() &&
            completionOption("snippets", editorLanguage, true).toBool())
            activeSnippetBodies = snippetSuggestions(this);
        QSet<QString> snippets;
        for (auto i = activeSnippetBodies.cbegin(); i != activeSnippetBodies.cend(); ++i)
            snippets.insert(i.key());
        CompletionCandidates candidates(prefix, completionLimit(editorLanguage), showSources, snippets);
        if (serverEnabled)
            candidates.append(server, tr("Language Server"));
        if (!candidates.full())
            candidates.append(activeSnippetBodies.keys(), tr("Snippet"));
        const auto cursor = textCursor();
        const auto left = cursor.block().text().left(cursor.positionInBlock() - prefix.size());
        const bool member = left.endsWith('.') || left.endsWith("->") || left.endsWith("::");
        if (!member && !prefix.isEmpty()) {
            if (!candidates.full() && options.value("editor/keywordCompletion", true).toBool() &&
                completionOption("keywords", editorLanguage, true).toBool())
                candidates.append(Syntax::keywords(editorLanguage), tr("Keyword"));
            if (!candidates.full() && options.value("editor/wordCompletion", true).toBool() &&
                completionOption("document", editorLanguage, true).toBool()) {
                static const QRegularExpression identifier(R"([\p{L}_][\p{L}\p{N}_]*)");
                const int start = qMax(0, cursor.position() - 4096);
                QTextCursor nearby(document());
                nearby.setPosition(start);
                nearby.setPosition(qMin(document()->characterCount() - 1, cursor.position() + 2048),
                                   QTextCursor::KeepAnchor);
                const auto text = nearby.selectedText();
                auto matches = identifier.globalMatch(text);
                while (!candidates.full() && matches.hasNext())
                    candidates.add(matches.next().captured(), tr("Document"));
            }
            if (!candidates.full() && workspaceCompletions &&
                completionOption("workspace", editorLanguage, true).toBool())
                candidates.append(workspaceCompletions(editorLanguage), tr("Workspace"));
        }
        const auto &words = candidates.words;
        suggestions.clear();
        for (const auto &word : words) {
            const auto item = serverEnabled ? completionItems.value(word) : QJsonObject{};
            const auto label = activeSnippetBodies.contains(word) ? word + "  ·  Snippet"
                                                                  : item.value("label").toString().trimmed();
            const auto detail = item.value("detail").toString().trimmed();
            auto *row = new QStandardItem(label.isEmpty() ? word : label);
            if (!detail.isEmpty() && !row->text().contains(detail) && !detail.contains('\n'))
                row->setText(row->text() + "  ·  " + detail);
            if (showSources)
                row->setText(
                    row->text() + "  [" +
                    (activeSnippetBodies.contains(word) ? tr("Snippet") : candidates.origins.value(word)) +
                    "]");
            row->setIcon(codeIcon(this, item.value("kind").toInt(), true));
            row->setData(word, Qt::UserRole + 1);
            row->setData(activeSnippetBodies.contains(word)
                             ? "~~~\n" + activeSnippetBodies.value(word) + "\n~~~"
                             : (detail + "\n\n" + lspText(item.value("documentation"))).trimmed(),
                         Qt::UserRole + 2);
            suggestions.appendRow(row);
        }
        completion.setCompletionPrefix(prefix);
        if (!completion.completionCount()) {
            completion.popup()->hide();
            return;
        }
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
        QTextDocument rendered;
        rendered.setMarkdown(text.left(32000));
        QToolTip::showText(viewport()->mapToGlobal(hoverPoint), rendered.toHtml(), viewport());
    }

    std::function<void(Editor *)> semanticCompletion;
    std::function<QStringList(const QString &)> workspaceCompletions;
    std::function<QMap<QString, QString>(Editor *)> snippetSuggestions;

    void setMinimapVisible(bool visible) {
        minimap.setVisible(visible);
        updateGutter();
    }
    void refreshSyntax() {
        const bool contrast = QSettings().value("preferences/highContrast", false).toBool()||property("largeFileMode").toBool();
        highlighter->setDocument(contrast ? nullptr : document());
        if (!contrast) {highlighter->refreshColors();highlighter->rehighlight();}
        markLine();
    }


    const QList<CodeStructure::Range> &structure() {
        if (structureRevision != document()->revision()) {
            structureRevision = document()->revision(); structureCache.clear(); bracketMask.clear(); blockDepths = {0};
            if (document()->characterCount() <= 2 * 1024 * 1024) {
                const auto text = toPlainText(); structureCache = CodeStructure::ranges(text, editorLanguage); bracketMask = CodeStructure::mask(text, editorLanguage);
                int depth = 0; for (auto c : bracketMask) { if ((c == '(' || c == '[' || c == '{')) ++depth; else if ((c == ')' || c == ']' || c == '}')) depth = qMax(0, depth - 1); else if (c == '\n') blockDepths.append(depth); }
            }
        }
        return structureCache;
    }
    int bracketDepth() {
        structure(); const auto cursor = textCursor(); int depth = blockDepths.value(cursor.blockNumber());
        const auto part = bracketMask.mid(cursor.block().position(), cursor.positionInBlock());
        for (auto c : part) { if ((c == '(' || c == '[' || c == '{')) ++depth; else if ((c == ')' || c == ']' || c == '}')) depth = qMax(0, depth - 1); }
        return depth;
    }
    QStringList scopeNames(int line = -1) {
        if (line < 0) line = textCursor().blockNumber();
        QStringList names;
        for (const auto &range : structure()) if (!range.comment && range.first <= line && line <= range.last) names.append(range.title.left(120));
        return names;
    }
    void unfoldAll() {
        foldedLines.clear();
        for (auto block = document()->begin(); block.isValid(); block = block.next()) { block.setVisible(true); block.setLineCount(qMax(1, block.layout()->lineCount())); }
        document()->markContentsDirty(0, document()->characterCount()); viewport()->update(); gutter.update();
    }
    void fold(int mode, int level = 1) {
        const auto values = structure(); unfoldAll(); const int here = textCursor().blockNumber();
        int deepest = -1;
        if (mode == 3) for (int i = 0; i < values.size(); ++i) if (values[i].first <= here && here <= values[i].last) deepest = i;
        for (int i = 0; i < values.size(); ++i) {
            const auto &range = values[i];
            const bool hide = mode == 0 ? range.depth >= level && !range.comment : mode == 1 ? range.comment :
                mode == 2 ? !range.comment && !(range.first <= here && here <= range.last) : i == deepest;
            if (hide) foldedLines.insert(range.first);
        }
        applyFolds();
    }
    void applyFolds() {
        const auto values = structure();
        for (const auto &range : values) if (foldedLines.contains(range.first)) {
            for (int i = range.first + 1; i <= range.last; ++i) { auto block = document()->findBlockByNumber(i); if (block.isValid()) { block.setVisible(false); block.setLineCount(0); } }
        }
        if (!textCursor().block().isVisible()) { auto block = textCursor().block(); while (block.isValid() && !block.isVisible()) block = block.previous(); if (block.isValid()) setTextCursor(QTextCursor(block)); }
        document()->markContentsDirty(0, document()->characterCount()); viewport()->update(); gutter.update();
    }
    QVariantList foldedState() const { QVariantList result; for (int line : foldedLines) result.append(line); return result; }
    void restoreFoldedState(const QVariantList &state) { for (const auto &v : state) if (v.toInt() >= 0 && v.toInt() < blockCount()) foldedLines.insert(v.toInt()); applyFolds(); }
    void revealLine(int line) {
        if (!document()->findBlockByNumber(line).isVisible()) unfoldAll();
    }
    void matchBracket(bool select) {
        if (document()->characterCount() > 2 * 1024 * 1024) return;
        auto cursor = textCursor(); const auto text = toPlainText(); int p = cursor.position();
        int other = CodeStructure::matching(text, p, editorLanguage);
        if (other < 0 && p > 0) { --p; other = CodeStructure::matching(text, p, editorLanguage); }
        if (other < 0) return;
        revealLine(document()->findBlock(other).blockNumber());
        if (select) { cursor.setPosition(qMin(p, other) + 1); cursor.setPosition(qMax(p, other), QTextCursor::KeepAnchor); }
        else cursor.setPosition(other);
        setTextCursor(cursor); ensureCursorVisible();
    }
    void setInlayLabels(const QJsonArray &hints) { inlayLabels = hints; viewport()->update(); }
    void refreshInsightDecorations() { markLine(); viewport()->update(); }
    bool scopeHighlight = false, stickyScope = false, actionsAvailable = false;
    std::function<void()> requestCodeActions;
    QMap<int,QColor> breakpoints; std::function<void(int)> breakpointActivated; int executionLine = -1;
    QMap<int,int> coverage;
    QMap<int,int> gitMarkers; std::function<void(int)> gitLineActivated;
    void updateGitMarkers(const QMap<int,int> &markers) { gitMarkers = markers; gutter.update(); }

    int zoom = 0;

protected:
    void resizeEvent(QResizeEvent *event) override {
        QPlainTextEdit::resizeEvent(event);
        updateGutter();
    }

    void paintEvent(QPaintEvent *event) override {
        QPlainTextEdit::paintEvent(event);
        if(hasFocus()&&QSettings().value("editor/focusIndicator",true).toBool()){QPainter focus(viewport());focus.setPen(QPen(palette().color(QPalette::Highlight),2));focus.drawRect(viewport()->rect().adjusted(1,1,-2,-2));}
        if (stickyScope || !inlayLabels.isEmpty()) {
            QPainter painter(viewport());
            if (stickyScope) {
                const auto names = scopeNames(firstVisibleBlock().blockNumber());
                if (!names.isEmpty()) { painter.fillRect(0, 0, viewport()->width(), fontMetrics().height() + 6, palette().window()); painter.setPen(palette().color(QPalette::WindowText)); painter.drawText(6, fontMetrics().ascent() + 3, names.last()); }
            }
            int shown = 0; QHash<int, int> hintOffsets;
            for (const auto &value : inlayLabels) {
                if (++shown > 400) break;
                const auto hint = value.toObject(); const auto position = hint.value("position").toObject();
                const auto block = document()->findBlockByNumber(position.value("line").toInt(-1));
                if (!block.isValid() || !block.isVisible()) continue;
                const int column = position.value("character").toInt(-1); if (column < 0 || column >= block.length()) continue;
                QTextCursor c(block); c.setPosition(block.position() + column); const auto rect = cursorRect(c); if (!viewport()->rect().intersects(rect)) continue;
                QString label; const auto raw = hint.value("label");
                if (raw.isString()) label = raw.toString(); else for (const auto &part : raw.toArray()) label += part.toObject().value("value").toString();
                c.movePosition(QTextCursor::EndOfBlock); const auto endRect = cursorRect(c);
                const int x = endRect.x() + 16 + hintOffsets.value(block.blockNumber()); const int width = qMin(240, fontMetrics().horizontalAdvance(label.left(80)) + 6);
                hintOffsets[block.blockNumber()] += width + 8;
                painter.fillRect(x, rect.y(), width, rect.height(), palette().alternateBase()); painter.setPen(palette().color(QPalette::PlaceholderText)); painter.drawText(x + 3, rect.y() + fontMetrics().ascent(), label.left(80));
            }
        }
        if (caretSpotlight && hasFocus()) {
            QPainter painter(viewport()); painter.setRenderHint(QPainter::Antialiasing);
            auto color = palette().color(QPalette::Highlight); color.setAlpha(90);
            painter.setBrush(color); painter.setPen(Qt::NoPen);
            painter.drawEllipse(cursorRect().center(), 18, 18);
        }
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
        if (rectangleDragging && (event->buttons() & Qt::LeftButton)) {
            auto end = cursorForPosition(event->position().toPoint());
            end.setPosition(rectangleAnchor, QTextCursor::KeepAnchor);
            setTextCursor(end);
            splitSelectionCarets(true);
            event->accept();
            return;
        }
        updateHover(event->position().toPoint(), event->modifiers());
        QPlainTextEdit::mouseMoveEvent(event);
    }
    void mousePressEvent(QMouseEvent *event) override {
        rectangleDragging = false;
        snippetStops.clear();
        updateHover(event->position().toPoint(), event->modifiers());
        if (event->button() == Qt::LeftButton &&
            event->modifiers() == (Qt::AltModifier | Qt::ShiftModifier)) {
            rectangleAnchor = cursorForPosition(event->position().toPoint()).position();
            rectangleDragging = true;
            extraCarets.clear();
            setTextCursor(cursorForPosition(event->position().toPoint()));
            event->accept();
            return;
        }
        if (event->button() == Qt::LeftButton && event->modifiers() == Qt::AltModifier) {
            extraCarets.append(cursorForPosition(event->position().toPoint()));
            normalizeCarets();
            markLine();
            event->accept();
            return;
        }
        extraCarets.clear();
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
    void mouseReleaseEvent(QMouseEvent *event) override {
        if (rectangleDragging) {
            rectangleDragging = false;
            event->accept();
            return;
        }
        QPlainTextEdit::mouseReleaseEvent(event);
    }
    void insertFromMimeData(const QMimeData *source) override {
        if (extraCarets.isEmpty()) { QPlainTextEdit::insertFromMimeData(source); return; }
        if (isReadOnly() || !source->hasText()) return;
        normalizeCarets();
        auto carets = extraCarets;
        carets.prepend(textCursor());
        std::sort(carets.begin(), carets.end(), [](const QTextCursor &a, const QTextCursor &b) {
            return a.selectionStart() < b.selectionStart();
        });
        QString text = source->text();
        text.replace("\r\n", "\n");
        text.replace('\r', '\n');
        const auto lines = text.split('\n');
        history.beginGroup();
        for (qsizetype i = carets.size(); i-- > 0;)
            carets[i].insertText(lines.size() == carets.size() ? lines.at(i) : text);
        history.endGroup();
        setTextCursor(carets.takeFirst());
        extraCarets = carets;
        markLine();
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
        if (event->key() == Qt::Key_Escape) { extraCarets.clear(); markLine(); }
        if (!extraCarets.isEmpty()) {
            if (event->matches(QKeySequence::Paste)) {
                insertFromMimeData(QApplication::clipboard()->mimeData());
                return;
            }
            const bool copying = event->matches(QKeySequence::Copy);
            const bool cutting = event->matches(QKeySequence::Cut);
            if (copying || cutting) {
                if (cutting && isReadOnly()) return;
                normalizeCarets();
                auto carets = extraCarets;
                carets.prepend(textCursor());
                QStringList selected;
                for (const auto &caret : carets) {
                    auto text = caret.selectedText();
                    text.replace(QChar::ParagraphSeparator, '\n');
                    selected.append(text);
                }
                if (std::none_of(carets.cbegin(), carets.cend(), [](const QTextCursor &c) { return c.hasSelection(); })) return;
                QApplication::clipboard()->setText(selected.join('\n'));
                if (cutting) {
                    history.beginGroup();
                    for (qsizetype i = carets.size(); i-- > 0;) carets[i].removeSelectedText();
                    history.endGroup();
                    setTextCursor(carets.takeFirst());
                    extraCarets = carets;
                    markLine();
                }
                return;
            }
            QTextCursor::MoveOperation operation = QTextCursor::NoMove;
            switch (event->key()) {
            case Qt::Key_Left: operation = QTextCursor::PreviousCharacter; break;
            case Qt::Key_Right: operation = QTextCursor::NextCharacter; break;
            case Qt::Key_Up: operation = QTextCursor::Up; break;
            case Qt::Key_Down: operation = QTextCursor::Down; break;
            case Qt::Key_Home: operation = QTextCursor::StartOfBlock; break;
            case Qt::Key_End: operation = QTextCursor::EndOfBlock; break;
            default: break;
            }
            if (operation != QTextCursor::NoMove && !(event->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))) {
                const auto mode = event->modifiers().testFlag(Qt::ShiftModifier) ? QTextCursor::KeepAnchor : QTextCursor::MoveAnchor;
                auto primary = textCursor();
                primary.movePosition(operation, mode);
                for (auto &caret : extraCarets) caret.movePosition(operation, mode);
                setTextCursor(primary);
                normalizeCarets();
                markLine();
                return;
            }
        }

        if (!extraCarets.isEmpty() && !isReadOnly() &&
            !(event->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))) {
            const bool deletion = event->key() == Qt::Key_Backspace || event->key() == Qt::Key_Delete;
            QString insertion = event->text();
            if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) insertion = "\n";
            if (deletion || (!insertion.isEmpty() && insertion.front().isPrint()) || insertion == "\n") {
                normalizeCarets();
                auto carets = extraCarets;
                carets.prepend(textCursor());
                std::sort(carets.begin(), carets.end(), [](const QTextCursor &a, const QTextCursor &b) {
                    return a.selectionStart() > b.selectionStart();
                });
                history.beginGroup();
                for (auto &caret : carets) {
                    if (deletion) {
                        if (caret.hasSelection()) caret.removeSelectedText();
                        else if (event->key() == Qt::Key_Backspace) caret.deletePreviousChar();
                        else caret.deleteChar();
                    } else caret.insertText(insertion);
                }
                history.endGroup();
                setTextCursor(carets.takeLast());
                extraCarets = carets;
                markLine();
                return;
            }
        }
        if (!snippetStops.isEmpty() && !(event->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) &&
            (event->key() == Qt::Key_Tab || event->key() == Qt::Key_Backtab)) {
            const bool backwards = event->key() == Qt::Key_Backtab || event->modifiers().testFlag(Qt::ShiftModifier);
            snippetStop += backwards ? -1 : 1;
            if (snippetStop >= 0 && snippetStop < snippetStops.size()) {
                setTextCursor(snippetStops.at(snippetStop));
                return;
            }
            snippetStops.clear();
        }
        if (event->key() == Qt::Key_Escape) snippetStops.clear();
        if (event->matches(QKeySequence::Undo)) { undo(); return; }
        if (event->matches(QKeySequence::Redo)) { redo(); return; }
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
        if (!isReadOnly() && event->text() == ">" && (modifiers == Qt::NoModifier || modifiers == Qt::ShiftModifier) &&
            (editorLanguage == "HTML" || editorLanguage == "XML") &&
            QSettings().value("editor/closeMarkupTags", false).toBool()) {
            auto cursor = textCursor();
            QTextCursor before(document());
            before.setPosition(qMax(0, cursor.position() - 2048));
            before.setPosition(cursor.position(), QTextCursor::KeepAnchor);
            const auto text = before.selectedText();
            const auto tag = QRegularExpression(R"(<([A-Za-z_][\w:.-]*)\b(?:"[^"]*"|'[^']*'|[^'"<>])*$)").match(text);
            if (!cursor.hasSelection() && tag.hasMatch() && !text.endsWith('/') &&
                !(editorLanguage == "HTML" && ContentTools::voidTag(tag.captured(1))) &&
                text.lastIndexOf("<!--") <= text.lastIndexOf("-->")) {
                const auto closing = "</" + tag.captured(1) + ">";
                QTextCursor after = cursor;
                after.setPosition(qMin(document()->characterCount() - 1, cursor.position() + int(closing.size())), QTextCursor::KeepAnchor);
                const bool alreadyClosed = after.selectedText() == closing;
                cursor.beginEditBlock();
                cursor.insertText(">");
                const int middle = cursor.position();
                if (!alreadyClosed) cursor.insertText(closing);
                cursor.endEditBlock();
                cursor.setPosition(middle); setTextCursor(cursor);
                return;
            }
        }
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
            completionTimer.setInterval(completionDelay(editorLanguage));completionTimer.start();
        } else completion.popup()->hide();
    }

private:
    QString bracketMask; QList<int> blockDepths;
    QList<CodeStructure::Range> structureCache;
    int structureRevision = -1;
    QSet<int> foldedLines;
    QJsonArray inlayLabels;
    bool rectangleDragging = false;
    int rectangleAnchor = 0;
    QList<QTextCursor> extraCarets;
    void normalizeCarets() {
        auto carets = extraCarets;
        carets.append(textCursor());
        std::sort(carets.begin(), carets.end(), [](const QTextCursor &a, const QTextCursor &b) {
            return a.selectionStart() < b.selectionStart();
        });
        QList<QTextCursor> unique;
        for (const auto &caret : carets) {
            if (!unique.isEmpty() && caret.selectionStart() <= unique.last().selectionEnd()) {
                if (caret.selectionStart() == unique.last().selectionEnd() && caret.hasSelection() && unique.last().hasSelection()) {
                    unique.append(caret);
                    continue;
                }
                auto merged = unique.takeLast();
                const int start = qMin(merged.selectionStart(), caret.selectionStart());
                const int end = qMax(merged.selectionEnd(), caret.selectionEnd());
                merged.setPosition(start);
                merged.setPosition(end, QTextCursor::KeepAnchor);
                unique.append(merged);
            } else unique.append(caret);
        }
        if (unique.isEmpty()) return;
        setTextCursor(unique.takeFirst());
        extraCarets = unique;
    }
    QMap<QString, QString> activeSnippetBodies;
    QList<QTextCursor> snippetStops;
    int snippetStop = 0;
    EditHistory history;
    QTimer completionTimer;
    int indentWidth = 4;
    int appliedLineHeight = 100;
    bool useSpaces = true, autoIndent = true, blankDedent = true;
    bool initialized = false, readingMode = false, caretSpotlight = false;
    int readingColumns = 90;
    QPlainTextEdit::LineWrapMode previousWrap = QPlainTextEdit::NoWrap;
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
        void paintEvent(QPaintEvent *) override {
            owner->paintNumbers(this);
            QPainter points(this); auto pointBlock = owner->firstVisibleBlock(); while (pointBlock.isValid()) { const int y = qRound(owner->blockBoundingGeometry(pointBlock).translated(owner->contentOffset()).top()); if (y > height()) break; const int n = pointBlock.blockNumber(); if (owner->breakpoints.contains(n)) { points.setPen(owner->breakpoints[n]); points.setBrush(owner->breakpoints[n]); points.drawEllipse(QPoint(11,y+owner->fontMetrics().height()/2),5,5); } if (owner->executionLine == n) { points.setBrush(QColor("#ffcc00")); points.drawRect(18,y+2,7,7); } if (owner->coverage.contains(n)) points.fillRect(26,y,3,owner->fontMetrics().height(),owner->coverage[n] > 0 ? QColor("#3fb950") : QColor("#f85149")); pointBlock = pointBlock.next(); }
            QPainter marker(this); auto block = owner->firstVisibleBlock();
            while (block.isValid()) { const int top = qRound(owner->blockBoundingGeometry(block).translated(owner->contentOffset()).top()); if (top > height()) break; const int kind = owner->gitMarkers.value(block.blockNumber()); if (kind && block.isVisible()) marker.fillRect(0, top, 4, qMax(3, qRound(owner->blockBoundingRect(block).height())), kind == 1 ? QColor("#3fb950") : kind == 2 ? QColor("#58a6ff") : QColor("#f85149")); block = block.next(); }

            if (owner->actionsAvailable) { QPainter p(this); p.setPen(Qt::NoPen); p.setBrush(palette().color(QPalette::Highlight)); p.drawEllipse(QPoint(22, owner->cursorRect().center().y()), 4, 4); }
        }
        void mousePressEvent(QMouseEvent *event) override {
            if (event->position().x() < 5 && owner->gitLineActivated) { const int line = owner->cursorForPosition(QPoint(0, event->position().y())).blockNumber(); if (owner->gitMarkers.contains(line)) owner->gitLineActivated(line); return; }
            if (event->position().x() >= 5 && event->position().x() <= 17 && owner->breakpointActivated) { owner->breakpointActivated(owner->cursorForPosition(QPoint(0,event->position().y())).blockNumber()); return; }
            if (event->position().x() >= 18 && event->position().x() < 29 && qAbs(event->position().y() - owner->cursorRect().center().y()) < owner->fontMetrics().height() && owner->actionsAvailable && owner->requestCodeActions) owner->requestCodeActions();
        }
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
    QTextBrowser completionDocs{this};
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
        completionDocs.setMarkdown(text.isEmpty() ? tr("No documentation for this suggestion.") : text.left(32000));
        const auto geometry = completion.popup()->frameGeometry();
        const auto *display = QGuiApplication::screenAt(geometry.center());
        if (!display) return;
        const auto bounds = display->availableGeometry();
        const int width = qMin(350, qMax(160, bounds.width() - geometry.width() - 16));
        completionDocs.document()->setTextWidth(width - 24);
        completionDocs.resize(width, qBound(90, int(completionDocs.document()->size().height()) + 24, 360));
        int x = geometry.right() + 6;
        if (x + width > bounds.right()) x = geometry.left() - width - 6;
        completionDocs.move(qMax(bounds.left(), x),
            qMax(bounds.top(), qMin(geometry.top(), bounds.bottom() - completionDocs.height())));
        completionDocs.show();
    }
    QCompleter completion;
    Syntax *highlighter;

    void updateGutter() {
        const auto width = 32 + fontMetrics().horizontalAdvance('9') * QString::number(blockCount()).size();
        const int mapWidth = minimap.isHidden() ? 0 : 86;
        const int padding = readingMode ? qMax(0, (contentsRect().width() - int(width) - mapWidth - fontMetrics().horizontalAdvance('M') * readingColumns) / 2) : 0;
        if (viewportMargins().left() != width + padding || viewportMargins().right() != mapWidth + padding)
            setViewportMargins(width + padding, 0, mapWidth + padding, 0);
        const auto area = contentsRect();
        gutter.setGeometry(area.left() + padding, area.top(), width, area.height());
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
        const bool colors = QSettings().value("editor/cssColorPreview", true).toBool() &&
            (editorLanguage == "CSS" || editorLanguage == "HTML");
        static const QRegularExpression colorPattern("#[0-9a-fA-F]{6}\\b|#[0-9a-fA-F]{3}\\b");
        auto block = firstVisibleBlock();
        while (block.isValid()) {
            const auto bounds = blockBoundingGeometry(block).translated(contentOffset());
            if (bounds.top() > target->height()) break;
            if (block.isVisible()) {
                const bool active = block.blockNumber() == textCursor().blockNumber();
                if (colors) {
                    const auto match = colorPattern.match(block.text());
                    const QColor color(match.captured());
                    if (color.isValid()) painter.fillRect(1, int(bounds.top()) + 3, 8, qMax(8, fontMetrics().height() - 6), color);
                }
                painter.setPen(palette().color(active ? QPalette::Text : QPalette::PlaceholderText));
                painter.drawText(0, int(bounds.top()), target->width() - 6, fontMetrics().height() * appliedLineHeight / 100,
                                 Qt::AlignRight | Qt::AlignVCenter, QString::number(block.blockNumber() + 1));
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
        QList<QTextEdit::ExtraSelection> selections{line};
        for (const auto &caret : extraCarets) {
            QTextEdit::ExtraSelection extra;
            extra.cursor = caret;
            if (!extra.cursor.hasSelection()) extra.cursor.movePosition(QTextCursor::NextCharacter, QTextCursor::KeepAnchor);
            extra.format.setBackground(palette().highlight());
            extra.format.setForeground(palette().highlightedText());
            selections.append(extra);
        }
        if (scopeHighlight) {
            const int here = textCursor().blockNumber();
            for (const auto &range : structure()) if (!range.comment && range.first <= here && here <= range.last) {
                auto a = document()->findBlockByNumber(range.first), b = document()->findBlockByNumber(range.last);
                QTextEdit::ExtraSelection scope; scope.cursor = QTextCursor(a); scope.cursor.setPosition(b.position() + b.length() - 1, QTextCursor::KeepAnchor);
                auto color = palette().color(QPalette::Highlight); color.setAlpha(18); scope.format.setBackground(color); selections.prepend(scope);
            }
        }
        setExtraSelections(selections);
        gutter.update();
    }
};
