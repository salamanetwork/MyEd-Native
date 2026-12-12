#pragma once

#include "editor.hpp"
#include <QSplitter>
#include <QPointer>
#include <QShortcut>
#include <QTextBrowser>
#include <QDesktopServices>
#include <QFileInfo>
#include <QDateTime>
#include <QXmlStreamReader>

class Document : public QSplitter {
public:
    explicit Document(const QString &file, const QString &text) : path(file) {
        source = new Editor(text, this);
        markSaved();
        record(file.isEmpty() ? tr("Created") : tr("Opened"));
        preview = new QTextBrowser(this);
        preview->setOpenLinks(false);
        connect(preview, &QTextBrowser::anchorClicked, this, [](const QUrl &url) {
            if (url.scheme() == "https" || url.scheme() == "http") QDesktopServices::openUrl(url);
        });
        setLanguage(detect(path));
        previewRefresh.setSingleShot(true);
        previewRefresh.setInterval(150);
        connect(&previewRefresh, &QTimer::timeout, this, [this] { refresh(); });
        editors = new QSplitter(Qt::Horizontal, this);
        editors->addWidget(source);
        addWidget(editors);
        addWidget(preview);
        if (!path.isEmpty())
            preview->document()->setBaseUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath() + '/'));
        preview->hide();
        connect(source, &QPlainTextEdit::textChanged, this, [this] {
            if (!preview->isHidden()) previewRefresh.start();
        });
    }
    static QString detect(const QString &path) {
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
    void splitCode(Qt::Orientation orientation, Document *other = nullptr) {
        auto *target = other ? other : this;
        if (second && splitTarget() != target) closeCodeSplit();
        editors->setOrientation(orientation);
        if (!second) {
            second = new QPlainTextEdit(editors);
            peer = target;
            second->setDocument(target->source->document());
            second->setFont(target->source->font());
            second->setReadOnly(target->source->isReadOnly());
            for (const auto operation : {QKeySequence::Undo, QKeySequence::Redo}) {
                auto *shortcut = new QShortcut(QKeySequence(operation), second);
                shortcut->setContext(Qt::WidgetShortcut);
                connect(shortcut, &QShortcut::activated, second, [this, operation] {
                    replay(operation == QKeySequence::Redo);
                });
            }
            second->setLineWrapMode(QPlainTextEdit::NoWrap);
            second->setTabStopDistance(target->source->tabStopDistance());
            second->setTextCursor(target->source->textCursor());
            editors->addWidget(second);
            if (configureSplit) configureSplit(second);
        }
        editors->setSizes({1, 1});
        second->setFocus();
    }
    Document *splitTarget() const { return peer.data(); }
    Document *focusedDocument() { return second && second->hasFocus() && peer ? peer.data() : this; }
    QPlainTextEdit *focusedEditor() { return second && second->hasFocus() ? second : source; }
    void closeCodeSplit() { delete second; second = nullptr; peer.clear(); }

    QVariantMap codeSplitState() const {
        if (!second || !peer || (peer != this && peer->path.isEmpty())) return {};
        return {{"peerFile", peer != this ? peer->path : QString()}, {"layout", editors->saveState()}, {"firstCursor", source->textCursor().position()},
            {"secondCursor", second->textCursor().position()}, {"firstScroll", source->verticalScrollBar()->value()},
            {"secondScroll", second->verticalScrollBar()->value()}, {"orientation", int(editors->orientation())}};
    }
    void restoreCodeSplit(const QVariantMap &state, Document *other = nullptr) {
        if (state.isEmpty()) return;
        splitCode(state.value("orientation").toInt() == Qt::Vertical ? Qt::Vertical : Qt::Horizontal, other);
        editors->restoreState(state.value("layout").toByteArray());
        const auto restoreView = [&](QPlainTextEdit *editor, const QString &caret, const QString &scroll) {
            auto cursor = editor->textCursor();
            cursor.setPosition(qBound(0, state.value(caret).toInt(), editor->document()->characterCount() - 1));
            editor->setTextCursor(cursor);
            editor->verticalScrollBar()->setValue(state.value(scroll).toInt());
        };
        restoreView(source, "firstCursor", "firstScroll");
        restoreView(second, "secondCursor", "secondScroll");
    }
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
    QTextBrowser *preview;
private:
    QString savedText;
    QByteArray savedLineEnding;
    QString savedEncoding = "UTF-8";
    bool savedBom = false;
    QSplitter *editors;
    QPlainTextEdit *second = nullptr;
    QPointer<Document> peer;
};
