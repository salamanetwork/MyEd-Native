#pragma once

#include "editor.hpp"
#include <QSplitter>
#include <QTextBrowser>
#include <QDesktopServices>
#include <QFileInfo>
#include <QXmlStreamReader>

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
