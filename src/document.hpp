#pragma once

#include "editor.hpp"
#include "preview_browser.hpp"
#include <QSplitter>
#include <QPointer>
#include <QShortcut>
#include <QTextBrowser>
#include <QDesktopServices>
#include <QFileInfo>
#include <QDateTime>
#include <QXmlStreamReader>
#include <QCryptographicHash>

class Document : public QSplitter {
public:
    explicit Document(const QString &file, const QString &text) : path(file) {
        source = new Editor(text, this);
        markSaved();
        record(file.isEmpty() ? tr("Created") : tr("Opened"));
        preview = new PreviewBrowser(this);
        preview->headingActivated = [this](int line) {
            const auto block = source->document()->findBlockByNumber(line);
            if (block.isValid()) { source->setTextCursor(QTextCursor(block)); source->ensureCursorVisible(); source->setFocus(); }
        };
        preview->setOpenLinks(false);
        connect(preview, &QTextBrowser::anchorClicked, this, [](const QUrl &url) {
            if (url.scheme() == "https" || url.scheme() == "http") QDesktopServices::openUrl(url);
        });
        setLanguage(detect(path));
        previewSynchronized = QSettings().value("markdown/syncScroll", false).toBool();
        connect(source->verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int value) {
            if (!previewSynchronized || previewScrolling || preview->isHidden()) return;
            previewScrolling = true;
            preview->verticalScrollBar()->setValue(qRound(double(value) / qMax(1, source->verticalScrollBar()->maximum()) * preview->verticalScrollBar()->maximum()));
            previewScrolling = false;
        });
        connect(preview->verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int value) {
            if (!previewSynchronized || previewScrolling || preview->isHidden()) return;
            previewScrolling = true;
            source->verticalScrollBar()->setValue(qRound(double(value) / qMax(1, preview->verticalScrollBar()->maximum()) * source->verticalScrollBar()->maximum()));
            previewScrolling = false;
        });
        previewRefresh.setSingleShot(true);
        previewRefresh.setInterval(150);
        connect(&previewRefresh, &QTimer::timeout, this, [this] { refresh(); });
        editors = new QSplitter(Qt::Horizontal, this);
        editors->addWidget(source);
        lastFocused = source;
        connect(qApp, &QApplication::focusChanged, this, [this](QWidget *, QWidget *now) {
            if (now == source) lastFocused = source;
            for (auto *view : views) if (now == view) lastFocused = view;
        });
        connect(source->verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int value) { syncScroll(source, value); });
        addWidget(editors);
        addWidget(preview);
        if (!path.isEmpty())
            preview->document()->setBaseUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath() + '/'));
        preview->hide();
        connect(source, &QPlainTextEdit::textChanged, this, [this] {
            if (!preview->isHidden()) previewRefresh.start();
        });
    }
    ~Document() override {
        if (!path.isEmpty() && QSettings().value("insight/rememberFolds", true).toBool())
            QSettings().setValue("editor/folds/" + QString::fromUtf8(path.toUtf8().toHex()), QVariantMap{
                {"hash", QCryptographicHash::hash(source->toPlainText().toUtf8(), QCryptographicHash::Sha256)}, {"lines", source->foldedState()}});
        QObject::disconnect(qApp, nullptr, this, nullptr);
    }
    static QString detect(const QString &path) {
        if(QFileInfo(path).fileName()==".gitignore" || QDir::fromNativeSeparators(path).endsWith("/.git/info/exclude"))return "Git Ignore";
        if (QFileInfo(path).fileName().compare("CMakeLists.txt", Qt::CaseInsensitive) == 0) return "CMake";
        const auto ext = QFileInfo(path).suffix().toLower();
        if (!ext.isEmpty()) {
            for (const auto &definition : syntaxDefinitions())
                if (definition.extensions.contains(ext)) return definition.name;
            for (const auto &definition : additionalBuiltInSyntax())
                if (definition.extensions.contains(ext)) return definition.name;
        }
        if (QStringList{"md", "markdown", "mdown"}.contains(ext)) return "Markdown";
        if (QStringList{"edx", "edw", "json"}.contains(ext)) return "JSON";
        if (QStringList{"xml", "xsd", "svg"}.contains(ext)) return "XML";
        if (QStringList{"cpp", "cc", "c", "hpp", "h", "cxx", "hxx"}.contains(ext)) return "C/C++";
        if (ext == "php" || ext == "phtml") return "PHP";
        if (ext == "py" || ext == "pyw" || ext == "pyi") return "Python";
        if (ext == "pl" || ext == "pm") return "Perl";
        return "Text";
    }
    void setLanguage(const QString &next) { language = next; source->setLanguage(next); }
    bool canPreview() const { return language == "Markdown" || language == "JSON" || language == "XML"; }
    void refresh() {
        const auto text = source->toPlainText();
        if (text.size() > 1024 * 1024) { preview->setPlainText(tr("Preview is limited to 1 MiB; the source remains editable.")); return; }
        if (language == "Markdown") {
            preview->setMarkdown(text);
            MarkdownTools::mapHeadings(preview->document(), MarkdownTools::headings(text));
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
    void splitCode(Qt::Orientation orientation, Document *other = nullptr) {
        if (views.size() >= 7) return;
        auto *target = other ? other : this;
        auto *selected = focusedEditor();
        auto *parent = qobject_cast<QSplitter *>(selected->parentWidget());
        if (!parent) return;
        auto *branch = new QSplitter(orientation);
        parent->replaceWidget(parent->indexOf(selected), branch);
        branch->addWidget(selected);
        second = makeView(target, branch);
        branch->addWidget(second); branch->setSizes({1, 1});
        peer = target; lastFocused = second;
        second->setFocus();
    }
    Document *splitTarget() const { return peer.data(); }
    bool referencesDocument(const Document *doc) const {
        for (auto target : viewTargets) if (target == doc) return true;
        return false;
    }
    Document *focusedDocument() {
        auto *view = focusedEditor();
        return view == source ? this : viewTargets.value(view).data();
    }
    QPlainTextEdit *focusedEditor() {
        for (auto *view : views) if (view->hasFocus()) { lastFocused = view; return view; }
        if (source->hasFocus()) lastFocused = source;
        return lastFocused ? lastFocused.data() : source;
    }
    void closeCodeSplit() {
        if (views.isEmpty()) return;
        scrolling = true;
        source->setParent(this);
        delete editors;
        views.clear(); viewTargets.clear(); second = nullptr; peer.clear(); lastFocused = source; scrolling = false;
        editors = new QSplitter(Qt::Horizontal, this); insertWidget(0, editors); editors->addWidget(source);
    }
    void setPreviewSynchronizedScrolling(bool enabled) { previewSynchronized = enabled; }
    void setSynchronizedScrolling(bool enabled) { synchronizedScrolling = enabled; }
    QVariantMap codeSplitState() const {
        if (views.isEmpty()) return {};
        const auto serialize = [&](auto &&self, QWidget *widget) -> QVariantMap {
            if (auto *splitter = qobject_cast<QSplitter *>(widget)) {
                QVariantList children;
                for (int i = 0; i < splitter->count(); ++i) children.append(self(self, splitter->widget(i)));
                return {{"children", children}, {"orientation", int(splitter->orientation())}, {"state", splitter->saveState()}};
            }
            auto *view = qobject_cast<QPlainTextEdit *>(widget);
            if (!view) return {};
            const auto *target = view == source ? this : viewTargets.value(view).data();
            return {{"primary", view == source}, {"file", target && target != this ? target->path : QString()},
                {"cursor", view->textCursor().position()}, {"scroll", view->verticalScrollBar()->value()}};
        };
        return {{"peerFile", peer && peer != this ? peer->path : QString()}, {"tree", serialize(serialize, editors)},
            {"orientation", int(editors->orientation())}, {"paneCount", views.size() + 1}};
    }
    void restoreCodeSplit(const QVariantMap &state, Document *other = nullptr) {
        if (state.isEmpty()) return;
        closeCodeSplit();
        if (!state.contains("tree")) { splitCode(state.value("orientation").toInt() == Qt::Vertical ? Qt::Vertical : Qt::Horizontal, other); return; }
        source->setParent(this); delete editors; editors = nullptr;
        int leaves = 0;
        const auto build = [&](auto &&self, const QVariantMap &node, QWidget *parent, int depth) -> QWidget * {
            if (depth > 8 || leaves > 7) return nullptr;
            if (node.contains("children")) {
                auto *splitter = new QSplitter(node.value("orientation").toInt() == Qt::Vertical ? Qt::Vertical : Qt::Horizontal, parent);
                for (const auto &entry : node.value("children").toList()) if (auto *child = self(self, entry.toMap(), splitter, depth + 1)) splitter->addWidget(child);
                splitter->restoreState(node.value("state").toByteArray()); return splitter;
            }
            const auto file = node.value("file").toString();
            Document *target = file.isEmpty() ? this : other && other->path == file ? other : resolvePeer ? resolvePeer(file) : nullptr;
            if (!target) return nullptr;
            QPlainTextEdit *view = node.value("primary").toBool() ? source : makeView(target, parent);
            ++leaves;
            auto cursor = view->textCursor(); cursor.setPosition(qBound(0, node.value("cursor").toInt(), view->document()->characterCount() - 1));
            view->setTextCursor(cursor); view->verticalScrollBar()->setValue(node.value("scroll").toInt());
            return view;
        };
        editors = qobject_cast<QSplitter *>(build(build, state.value("tree").toMap(), this, 0));
        if (!editors) editors = new QSplitter(Qt::Horizontal, this);
        insertWidget(0, editors);
        if (!editors->isAncestorOf(source)) editors->insertWidget(0, source);
        second = views.isEmpty() ? nullptr : views.last();
        if (second) peer = viewTargets.value(second); else peer.clear();
        lastFocused = source;
    }
    void adoptState(const Document &other) {
        encodingName = other.encodingName; lineEnding = other.lineEnding; utf8Bom = other.utf8Bom;
        savedText = other.savedText; savedLineEnding = other.savedLineEnding; savedBom = other.savedBom; savedEncoding = other.savedEncoding;
        diskFingerprint = other.diskFingerprint; trail = other.trail;
        source->copyHistoryFrom(*other.source);
    }
    void focusSinglePane(bool enabled) {
        auto *chosen = focusedEditor();
        const auto visit = [&](auto &&self, QWidget *widget) -> bool {
            if (auto *splitter = qobject_cast<QSplitter *>(widget)) {
                bool visible = false;
                for (int i = 0; i < splitter->count(); ++i) visible |= self(self, splitter->widget(i));
                widget->setVisible(!enabled || visible); return visible;
            }
            widget->setVisible(!enabled || widget == chosen); return widget == chosen;
        };
        visit(visit, editors);
    }
    void syncViewFonts() { for (auto *view : views) if (auto target = viewTargets.value(view)) view->setFont(target->source->font()); }
    std::function<Document *(const QString &)> resolvePeer;
    void showSource(bool show) { editors->setVisible(show); }
    void replay(bool redo) { focusedDocument()->source->replay(redo, focusedEditor()); }
    const QString &savedContent() const { return savedText; }
    bool hasFormatChanges() const { return lineEnding != savedLineEnding || utf8Bom != savedBom || encodingName != savedEncoding; }
    QString formatChanges() const {
        const auto ending = [](const QByteArray &value) {
            return value == "\r\n" ? QStringLiteral("CRLF") : value == "\r" ? QStringLiteral("CR") : QStringLiteral("LF");
        };
        return tr("File format: %1, %2 → %3, %4").arg(ending(savedLineEnding),
            savedEncoding + (savedBom ? tr(" with BOM") : QString()),
            ending(lineEnding), encodingName + (utf8Bom ? tr(" with BOM") : QString()));
    }
    bool isDirty() const {
        return source->toPlainText() != savedText || lineEnding != savedLineEnding || utf8Bom != savedBom || encodingName != savedEncoding;
    }
    void markSaved() {
        savedText = source->toPlainText();
        savedLineEnding = lineEnding;
        savedBom = utf8Bom;
        savedEncoding = encodingName;
    }
    void markRecovered() { savedText.clear(); }
    void record(const QString &event) {
        if (trail.size() == 100) trail.removeFirst();
        trail.append(QDateTime::currentDateTime().toString(Qt::ISODate) + "   " + event);
    }
    bool lastDirty = false;
    QStringList trail;
    std::function<void(QPlainTextEdit *)> configureSplit;
    int symbolRevision = -1;
    QJsonArray cachedSymbols;
    QString language;
    QTimer previewRefresh;
    QString path;
    QString recoveryPath;
    QTimer recoveryTimer;
    QByteArray lineEnding = "\n";
    QByteArray diskFingerprint;
    QString encodingName = "UTF-8";
    bool utf8Bom = false;
    Editor *source;
    PreviewBrowser *preview;
private:
    QString savedText;
    QByteArray savedLineEnding;
    QString savedEncoding = "UTF-8";
    bool savedBom = false;
    QSplitter *editors;
    QList<QPlainTextEdit *> views;
    QHash<QPlainTextEdit *, QPointer<Document>> viewTargets;
    QPointer<QPlainTextEdit> lastFocused;
    bool synchronizedScrolling = false, scrolling = false;
    bool previewSynchronized = false, previewScrolling = false;
    QPlainTextEdit *makeView(Document *target, QWidget *parent) {
        auto *view = new QPlainTextEdit(parent);
        views.append(view); viewTargets.insert(view, target);
        view->setDocument(target->source->document()); view->setFont(target->source->font());
        view->setReadOnly(target->source->isReadOnly()); view->setLineWrapMode(QPlainTextEdit::NoWrap);
        view->setTabStopDistance(target->source->tabStopDistance());
        view->setTextCursor(target->source->textCursor());
        for (const auto operation : {QKeySequence::Undo, QKeySequence::Redo}) {
            auto *shortcut = new QShortcut(QKeySequence(operation), view); shortcut->setContext(Qt::WidgetShortcut);
            connect(shortcut, &QShortcut::activated, view, [this, operation] { replay(operation == QKeySequence::Redo); });
        }
        connect(view, &QPlainTextEdit::cursorPositionChanged, view, [this, view] { if (view->hasFocus()) lastFocused = view; });
        connect(view->verticalScrollBar(), &QScrollBar::valueChanged, view, [this, view](int value) { syncScroll(view, value); });
        if (configureSplit) configureSplit(view);
        return view;
    }
    void syncScroll(QPlainTextEdit *origin, int value) {
        if (!synchronizedScrolling || scrolling) return;
        scrolling = true;
        const auto ratio = double(value) / qMax(1, origin->verticalScrollBar()->maximum());
        auto all = views; all.prepend(source);
        for (auto *view : all) if (view != origin) view->verticalScrollBar()->setValue(qRound(ratio * view->verticalScrollBar()->maximum()));
        scrolling = false;
    }
    QPlainTextEdit *second = nullptr;
    QPointer<Document> peer;
};
