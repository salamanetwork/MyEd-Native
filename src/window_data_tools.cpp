#include "window.hpp"
#include "content_tools.hpp"
#include <QMenu>
#include <QStringConverter>
#include <QStatusBar>
#include <QDialog>
#include <QDialogButtonBox>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QLabel>
#include <QPushButton>
#include <QTableWidget>
#include <QHeaderView>
#include <QInputDialog>
#include <QMessageBox>
#include <QThreadPool>
#include <QTimer>

void Window::addDataTools(QMenu *file, QMenu *edit, QMenu *tools) {
    file->addAction(tr("Open CSV with Encoding and Separator…"), this, [this] { openCsv(); });
    auto *convert = edit->addMenu(tr("Encode / Decode Selection"));
    const auto transform = [this](const std::function<bool(const QString &, QString &)> &operation) {
        if (!current()) return;
        auto *editor = current()->focusedEditor();
        if (editor->isReadOnly()) return;
        auto cursor = editor->textCursor();
        if (!cursor.hasSelection()) { problem(tr("Select text first.")); return; }
        auto text = cursor.selectedText(); text.replace(QChar::ParagraphSeparator, '\n');
        QString result;
        if (!operation(text, result)) { problem(tr("Invalid encoded input. The selection was not changed.")); return; }
        cursor.insertText(result); editor->setTextCursor(cursor);
    };
    convert->addAction(tr("JSON String: Encode"), this, [transform] { transform([](const QString &text, QString &out) {
        out = ContentTools::jsonString(text); return true;
    }); });
    convert->addAction(tr("JSON String: Decode"), this, [transform] { transform(ContentTools::decodeJsonString); });
    convert->addAction(tr("URL: Encode"), this, [transform] { transform([](const QString &text, QString &out) {
        out = QString::fromLatin1(QUrl::toPercentEncoding(text)); return true;
    }); });
    convert->addAction(tr("URL: Decode"), this, [transform] { transform([](const QString &text, QString &out) {
        if (QRegularExpression("%(?![0-9a-fA-F]{2})").match(text).hasMatch()) return false;
        const auto bytes = QByteArray::fromPercentEncoding(text.toUtf8());
        QStringDecoder decode(QStringDecoder::Utf8); out = decode(bytes); return !decode.hasError();
    }); });
    convert->addAction(tr("Base64: Encode"), this, [transform] { transform([](const QString &text, QString &out) {
        out = QString::fromLatin1(text.toUtf8().toBase64()); return true;
    }); });
    convert->addAction(tr("Base64: Decode as UTF-8"), this, [transform] { transform([](const QString &text, QString &out) {
        auto input = text.toLatin1(); input.replace("\r", ""); input.replace("\n", "");
        const auto decoded = QByteArray::fromBase64Encoding(input, QByteArray::AbortOnBase64DecodingErrors);
        if (!decoded) return false;
        QStringDecoder decoder(QStringDecoder::Utf8); out = decoder(decoded.decoded);
        return !decoder.hasError() && !out.contains(QChar::Null);
    }); });
    auto *json = tools->addMenu(tr("JSON"));
    const auto operate = [this](int mode) {
        if (!current()) return;
        auto *editor = current()->focusedEditor();
        auto cursor = editor->textCursor();
        const bool selected = cursor.hasSelection();
        QString text = selected ? cursor.selectedText() : editor->toPlainText();
        text.replace(QChar::ParagraphSeparator, '\n');
        const auto bytes = text.toUtf8();
        QJsonParseError error;
        auto doc = QJsonDocument::fromJson(bytes, &error);
        bool scalar = false;
        if (error.error != QJsonParseError::NoError) {
            QJsonParseError wrappedError;
            const auto wrapped = QJsonDocument::fromJson("[" + bytes + "]", &wrappedError);
            if (wrappedError.error == QJsonParseError::NoError && wrapped.array().size() == 1 &&
                !wrapped.array().first().isObject() && !wrapped.array().first().isArray()) {
                scalar = true; error.error = QJsonParseError::NoError;
            }
        }
        if (error.error != QJsonParseError::NoError) {
            const int origin = selected ? cursor.selectionStart() : 0;
            cursor.setPosition(qMin(editor->document()->characterCount() - 1,
                origin + int(QString::fromUtf8(bytes.left(error.offset)).size())));
            editor->setTextCursor(cursor); editor->setFocus();
            problem(tr("JSON error: %1 (byte %2)").arg(error.errorString()).arg(error.offset)); return;
        }
        if (mode == 0) { statusBar()->showMessage(tr("Valid JSON"), 5000); return; }
        if (editor->isReadOnly()) return;
        if (mode == 3 && !scalar) {
            const auto sorted = ContentTools::sortedJson(doc.isArray() ? QJsonValue(doc.array()) : QJsonValue(doc.object()));
            doc = sorted.isArray() ? QJsonDocument(sorted.toArray()) : QJsonDocument(sorted.toObject());
        }
        const auto formatted = mode == 3 && !scalar ? QString::fromUtf8(doc.toJson(QJsonDocument::Indented))
            : ContentTools::formatJson(text, mode == 2, qBound(1, QSettings().value("editor/indentWidth", 4).toInt(), 8));
        if (!selected) cursor.select(QTextCursor::Document);
        cursor.insertText(formatted); editor->setTextCursor(cursor);
    };
    json->addAction(tr("Validate and Go to Error"), this, [operate] { operate(0); });
    json->addAction(tr("Format"), this, [operate] { operate(1); });
    json->addAction(tr("Minify"), this, [operate] { operate(2); });
    json->addAction(tr("Sort Object Keys Recursively"), this, [operate] { operate(3); });
    tools->addAction(tr("CSV Table Preview / Edit…"), this, [this] { previewCsv(); });
    tools->addAction(tr("Regular Expression Playground…"), this, [this] {
        auto *dialog = new QDialog(this);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->setWindowTitle(tr("Regular Expression Playground")); dialog->resize(800, 600);
        auto *layout = new QVBoxLayout(dialog);
        auto *pattern = new QLineEdit(dialog); pattern->setPlaceholderText(tr("Regular expression with optional named capture groups"));
        auto *input = new QPlainTextEdit(dialog);
        if (current()) {
            auto text = current()->focusedEditor()->textCursor().selectedText(); text.replace(QChar::ParagraphSeparator, '\n');
            input->setPlainText(text.left(65536));
        }
        auto *result = new QPlainTextEdit(dialog); result->setReadOnly(true);
        auto *run = new QPushButton(tr("Match and Explain Captures"), dialog);
        layout->addWidget(pattern); layout->addWidget(input); layout->addWidget(run); layout->addWidget(result);
        connect(run, &QPushButton::clicked, dialog, [=] {
            if (pattern->text().size() > 4096 || input->toPlainText().size() > 65536) {
                result->setPlainText(tr("Limit: 4,096 pattern characters and 65,536 input characters.")); return;
            }
            const auto expression = pattern->text(), sample = input->toPlainText();
            const QPointer<QDialog> owner(dialog);
            run->setEnabled(false); result->setPlainText(tr("Matching in background…"));
            QThreadPool::globalInstance()->start([=] {
                const QRegularExpression regex(expression);
                QString output;
                if (!regex.isValid()) output = QString("Pattern error at %1: %2").arg(regex.patternErrorOffset()).arg(regex.errorString());
                else {
                    const auto names = regex.namedCaptureGroups();
                    output = QString("Capture groups: %1\nGroup 0 is the complete match. Offsets use UTF-16 characters.\n").arg(regex.captureCount());
                    auto matches = regex.globalMatch(sample);
                    int count = 0;
                    while (matches.hasNext() && count < 1000 && output.size() < 200000) {
                        const auto match = matches.next(); ++count;
                        output += QString("\nMatch %1\n").arg(count);
                        for (int group = 0; group <= regex.captureCount(); ++group) {
                            output += QString("  %1 %2 [%3, %4): %5\n").arg(group).arg(names.value(group))
                                .arg(match.capturedStart(group)).arg(match.capturedEnd(group))
                                .arg(match.capturedStart(group) < 0 ? QString("(not matched)") : match.captured(group).left(1000));
                            if (output.size() >= 200000) break;
                        }
                    }
                    output += QString("\n%1 matches shown (maximum 1,000; output capped at 200,000 characters).").arg(count);
                }
                QMetaObject::invokeMethod(qApp, [=] {
                    if (!owner) return;
                    result->setPlainText(output.left(200000)); run->setEnabled(true);
                }, Qt::QueuedConnection);
            });
        });
        dialog->show();
    });
}

void Window::previewCsv() {
    if (!current()) return;
    const QPointer<QPlainTextEdit> editor = current()->focusedEditor();
    const auto snapshot = editor->toPlainText();
    bool ok = false;
    const auto delimiter = QInputDialog::getItem(this, tr("CSV Separator"), tr("Separator"),
        {tr("Comma"), tr("Semicolon"), tr("Tab"), tr("Pipe")}, 0, false, &ok);
    if (!ok) return;
    const QChar separator = delimiter == tr("Tab") ? '\t' : delimiter == tr("Semicolon") ? ';' : delimiter == tr("Pipe") ? '|' : ',';
    QList<QStringList> rows; QString error;
    if (!ContentTools::parseCsv(snapshot, separator, rows, error)) { problem(error); return; }
    int width = 0;
    for (const auto &row : rows) width = qMax(width, int(row.size()));
    if (qint64(rows.size()) * width > 20000) { problem(tr("CSV table is limited to 20,000 cells.")); return; }
    QDialog dialog(this); dialog.setWindowTitle(tr("CSV Table — Apply to Update Source")); dialog.resize(850, 550);
    QVBoxLayout layout(&dialog);
    auto *table = new QTableWidget(rows.size(), width, &dialog);
    for (int row = 0; row < rows.size(); ++row)
        for (int col = 0; col < rows.at(row).size(); ++col) table->setItem(row, col, new QTableWidgetItem(rows.at(row).at(col)));
    if (editor->isReadOnly()) table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    layout.addWidget(table);
    QDialogButtonBox buttons(QDialogButtonBox::Apply | QDialogButtonBox::Close, &dialog); layout.addWidget(&buttons);
    buttons.button(QDialogButtonBox::Apply)->setEnabled(!editor->isReadOnly());
    connect(buttons.button(QDialogButtonBox::Apply), &QPushButton::clicked, &dialog, [&] {
        if (!editor || editor->isReadOnly() || editor->toPlainText() != snapshot) {
            problem(tr("The source changed or closed. Reopen the table preview before applying.")); return;
        }
        auto edited = rows;
        for (int row = 0; row < table->rowCount(); ++row) {
            auto &values = edited[row];
            for (int col = 0; col < table->columnCount(); ++col) {
                const auto value = table->item(row, col) ? table->item(row, col)->text() : QString();
                if (col < values.size()) values[col] = value;
                else if (!value.isEmpty()) { while (values.size() <= col) values.append(QString()); values[col] = value; }
            }
        }
        auto cursor = editor->textCursor(); cursor.select(QTextCursor::Document);
        cursor.insertText(ContentTools::writeCsv(edited, separator, snapshot.endsWith('\n')));
        editor->setTextCursor(cursor); dialog.accept();
    });
    connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    dialog.exec();
}
