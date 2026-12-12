#include "window.hpp"
#include <QMenu>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QVBoxLayout>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QListWidget>
#include <QPushButton>
#include <QLabel>
#include <QFileDialog>
#include <QInputDialog>
#include <QSaveFile>
#include <QJsonDocument>
#include <QDateTime>
#include <QRegularExpression>

void Window::snippetLibrary(bool project) {
    const auto key = project ? QStringLiteral("snippets/projects/%1")
        .arg(QString::fromLatin1(activeRoot.toUtf8().toHex())) : QStringLiteral("snippets/global");
    if (project && activeRoot.isEmpty()) { problem(tr("Open a project or folder first.")); return; }
    QSettings settings;
    auto entries = settings.value(key).toMap();
    auto languages = settings.value(key + "/languages").toMap();
    QDialog dialog(this);
    dialog.setWindowTitle(project ? tr("Project Snippets") : tr("Snippets"));
    dialog.resize(680, 490);
    auto *layout = new QVBoxLayout(&dialog);
    auto *list = new QListWidget(&dialog);
    layout->addWidget(list);
    auto *name = new QLineEdit(&dialog);
    name->setPlaceholderText(tr("Snippet name"));
    layout->addWidget(name);
    auto *language = new QComboBox(&dialog);
    language->addItem(tr("All languages"), "");
    QStringList kinds{"C/C++", "Java", "JavaScript", "TypeScript", "Python", "PHP", "Rust", "Ruby", "Perl", "Go", "HTML", "XML", "CSS", "JSON", "Markdown", "Text"};
    for (const auto &kind : kinds) language->addItem(kind, kind);
    layout->addWidget(language);
    auto *body = new QPlainTextEdit(&dialog);
    body->setFont(codeFont());
    body->setPlaceholderText(tr("Use ${1:placeholder}, ${2:next}, ${0}, ${FILE_NAME}, ${DATE}"));
    layout->addWidget(body);
    auto *preview = new QPlainTextEdit(&dialog);
    preview->setReadOnly(true);
    preview->setFont(codeFont());
    preview->setMaximumHeight(100);
    layout->addWidget(new QLabel(tr("Preview"), &dialog));
    layout->addWidget(preview);
    const auto expand = [this](QString text) {
        text.replace("${FILE_NAME}", current() ? QFileInfo(current()->path).fileName() : QString());
        text.replace("${DATE}", QDate::currentDate().toString(Qt::ISODate));
        return text;
    };
    connect(body, &QPlainTextEdit::textChanged, &dialog, [body, preview, expand] {
        auto text = expand(body->toPlainText());
        text.replace(QRegularExpression(R"(\$\{[0-9]+:([^}]*)\})"), "\\1");
        text.remove(QRegularExpression(R"(\$\{[0-9]+\})"));
        preview->setPlainText(text);
    });
    const auto reload = [&] {
        list->clear();
        list->addItems(entries.keys());
    };
    reload();
    connect(list, &QListWidget::currentTextChanged, &dialog, [&](const QString &selected) {
        name->setText(selected);
        language->setCurrentIndex(qMax(0, language->findData(languages.value(selected).toString())));
        body->setPlainText(entries.value(selected).toString());
    });
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    auto *store = buttons->addButton(tr("Save Snippet"), QDialogButtonBox::ActionRole);
    auto *remove = buttons->addButton(tr("Remove"), QDialogButtonBox::ActionRole);
    auto *insert = buttons->addButton(tr("Insert"), QDialogButtonBox::ActionRole);
    auto *import = buttons->addButton(tr("Import…"), QDialogButtonBox::ActionRole);
    auto *exportFile = buttons->addButton(tr("Export…"), QDialogButtonBox::ActionRole);
    layout->addWidget(buttons);
    connect(store, &QPushButton::clicked, &dialog, [&] {
        const auto title = name->text().trimmed();
        if (title.isEmpty() || body->toPlainText().size() > 65536) return;
        entries.insert(title, body->toPlainText());
        languages.insert(title, language->currentData());
        settings.setValue(key + "/languages", languages);
        settings.setValue(key, entries);
        reload();
    });
    connect(remove, &QPushButton::clicked, &dialog, [&] {
        if (!list->currentItem()) return;
        languages.remove(list->currentItem()->text());
        settings.setValue(key + "/languages", languages);
        entries.remove(list->currentItem()->text());
        settings.setValue(key, entries);
        reload();
    });
    connect(insert, &QPushButton::clicked, &dialog, [&] {
        if (!current() || current()->focusedEditor()->isReadOnly()) return;
        auto *document = current()->focusedDocument();
        if (current()->focusedEditor() != document->source) {
            problem(tr("Insert snippets from the primary editor pane."));
            return;
        }
        document->source->insertSnippet(expand(body->toPlainText()));
        dialog.accept();
    });
    connect(exportFile, &QPushButton::clicked, &dialog, [&] {
        const auto path = QFileDialog::getSaveFileName(&dialog, tr("Export Snippets"), "MyEd-snippets.json");
        if (path.isEmpty()) return;
        QSaveFile file(path);
        const auto bytes = QJsonDocument(QJsonObject{{"schemaVersion", 2},
            {"snippets", QJsonObject::fromVariantMap(entries)},
            {"languages", QJsonObject::fromVariantMap(languages)}}).toJson();
        if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) problem(file.errorString());
    });
    connect(import, &QPushButton::clicked, &dialog, [&] {
        const auto path = QFileDialog::getOpenFileName(&dialog, tr("Import Snippets"), {}, tr("JSON (*.json)"));
        if (path.isEmpty()) return;
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly) || file.size() > 1024 * 1024) { problem(tr("Could not read snippets.")); return; }
        const auto object = QJsonDocument::fromJson(file.readAll());
        if (!object.isObject()) { problem(tr("Expected a JSON object of snippet names and bodies.")); return; }
        const bool versioned = object.object().value("schemaVersion").isDouble();
        if (versioned && (object.object().value("schemaVersion").toInt() != 2 ||
            !object.object().value("snippets").isObject() || !object.object().value("languages").isObject())) {
            problem(tr("Unsupported snippet schema.")); return;
        }
        const auto imported = (versioned ? object.object().value("snippets").toObject() : object.object()).toVariantMap();
        const auto importedLanguages = object.object().value("languages").toObject().toVariantMap();
        for (auto entry = importedLanguages.cbegin(); entry != importedLanguages.cend(); ++entry) {
            if (entry.value().metaType().id() != QMetaType::QString) { problem(tr("Invalid snippet language.")); return; }
        }
        for (auto entry = imported.cbegin(); entry != imported.cend(); ++entry) {
            if (entry.key().trimmed().isEmpty() || entry.value().metaType().id() != QMetaType::QString ||
                entry.value().toString().size() > 65536) { problem(tr("Invalid snippet entry.")); return; }
        }
        for (auto entry = imported.cbegin(); entry != imported.cend(); ++entry) {
            entries.insert(entry.key(), entry.value());
            if (versioned) languages.insert(entry.key(), importedLanguages.value(entry.key()).toString());
        }
        settings.setValue(key + "/languages", languages);
        settings.setValue(key, entries);
        reload();
    });
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    dialog.exec();
}
