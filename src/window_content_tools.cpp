#include "window.hpp"
#include "content_tools.hpp"
#include <QMenu>
#include <QInputDialog>
#include <QMessageBox>
#include <QColorDialog>
#include <QDialogButtonBox>
#include <QVBoxLayout>
#include <QComboBox>
#include <QLineEdit>
#include <QPushButton>
#include <QDate>
#include <QFileInfo>

void Window::addContentTools(QMenu *file, QMenu *edit, QMenu *tools) {
    auto *templates = file->addMenu(tr("New from Template"));
    templates->addAction(tr("Configure Author…"), this, [this] {
        QSettings settings; bool ok = false;
        const auto author = QInputDialog::getText(this, tr("Template Author"), tr("Author"), QLineEdit::Normal,
            settings.value("templates/author").toString(), &ok);
        if (ok) settings.setValue("templates/author", author);
    });
    templates->addAction(tr("Configure License Header…"), this, [this] {
        QSettings settings;
        bool ok = false;
        const auto text = QInputDialog::getMultiLineText(this, tr("License Header"),
            tr("Include comment markers. Variables: ${YEAR}, ${AUTHOR}, ${FILE_NAME}"),
            settings.value("templates/license").toString(), &ok);
        if (ok) settings.setValue("templates/license", text);
    });
    templates->addAction(tr("Configure Template…"), this, [this] {
        bool ok = false;
        const auto name = QInputDialog::getText(this, tr("Template"), tr("Name, e.g. Python test"), QLineEdit::Normal, {}, &ok).trimmed();
        if (!ok || name.isEmpty()) return;
        QSettings settings;
        auto values = settings.value("templates/custom").toMap();
        const auto body = QInputDialog::getMultiLineText(this, tr("Template"),
            tr("Body. Variables: ${NAME}, ${DATE}, ${YEAR}, ${AUTHOR}. Snippet fields: ${1:name}, ${0}"),
            values.value(name).toString(), &ok);
        if (!ok) return;
        if (body.isEmpty()) values.remove(name); else values.insert(name, body);
        settings.setValue("templates/custom", values);
    });
    templates->addAction(tr("Create File…"), this, [this] {
        QMap<QString, QString> builtins{
            {"C source", "#include <stdio.h>\n\nint main(void) {\n    ${0}\n    return 0;\n}\n"},
            {"C++ source", "#include <iostream>\n\nint main() {\n    ${0}\n    return 0;\n}\n"},
            {"C++ class", "#pragma once\n\nclass ${1:ClassName}\n{\npublic:\n    ${0}\n};\n"},
            {"Java class", "public class ${1:ClassName} {\n    ${0}\n}\n"},
            {"Java interface", "public interface ${1:InterfaceName} {\n    ${0}\n}\n"},
            {"Python source", "def main():\n    ${1:pass}\n\n\nif __name__ == \"__main__\":\n    main()\n${0}"},
            {"Python test", "import unittest\n\n\nclass ${1:ExampleTest}(unittest.TestCase):\n    def test_${2:example}(self):\n        self.assertEqual(${3:1}, ${4:1})\n${0}"},
            {"Python class", "class ${1:ClassName}:\n    def __init__(self):\n        ${0:pass}\n"},
            {"Rust source", "fn main() {\n    ${0}\n}\n"},
            {"Rust test", "#[test]\nfn ${1:example}() {\n    assert_eq!(${2:1}, ${3:1});\n}\n${0}"},
            {"Go source", "package main\n\nfunc main() {\n    ${0}\n}\n"},
            {"Ruby class", "class ${1:ClassName}\n  ${0}\nend\n"},
            {"JavaScript test", "import { test } from 'node:test';\nimport assert from 'node:assert/strict';\n\ntest('${1:example}', () => {\n    assert.equal(${2:1}, ${3:1});\n});\n${0}"},
            {"TypeScript interface", "export interface ${1:InterfaceName} {\n    ${0}\n}\n"},
            {"HTML document", "<!doctype html>\n<html lang=\"en\">\n<head>\n    <meta charset=\"utf-8\">\n    <title>${1:Title}</title>\n</head>\n<body>\n    ${0}\n</body>\n</html>\n"},
            {"XML document", "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<${1:root}>\n    ${0}\n</root>\n"},
            {"PHP class", "<?php\n\nclass ${1:ClassName}\n{\n    ${0}\n}\n"},
            {"Perl source", "use strict;\nuse warnings;\n\n${0}\n"}
        };
        QSettings settings;
        const auto custom = settings.value("templates/custom").toMap();
        for (auto item = custom.cbegin(); item != custom.cend(); ++item) builtins.insert(item.key(), item.value().toString());
        bool ok = false;
        const auto name = QInputDialog::getItem(this, tr("New from Template"), tr("Template"), builtins.keys(), 0, false, &ok);
        if (!ok) return;
        const auto filename = QInputDialog::getText(this, tr("New from Template"), tr("Suggested filename, e.g. example.py"), QLineEdit::Normal, {}, &ok);
        if (!ok) return;
        auto body = builtins.value(name);
        auto license = settings.value("templates/license").toString();
        if (!license.isEmpty()) body.prepend(license + "\n\n");
        body.replace("${YEAR}", QString::number(QDate::currentDate().year()));
        body.replace("${DATE}", QDate::currentDate().toString(Qt::ISODate));
        body.replace("${AUTHOR}", settings.value("templates/author").toString());
        body.replace("${NAME}", QFileInfo(filename).completeBaseName());
        body.replace("${FILE_NAME}", filename);
        addDocument({}, {});
        current()->setLanguage(Document::detect(filename));
        current()->source->insertSnippet(body);
        current()->setProperty("suggestedFilename", filename);
    });
    auto *markup = edit->addMenu(tr("Markup and Documentation"));
    markup->addAction(tr("Generate Function Documentation…"), this, [this] {
        if (!current()) return;
        auto *editor = current()->focusedEditor();
        if (editor->isReadOnly()) return;
        auto cursor = editor->textCursor();
        const auto signature = cursor.block().text();
        const auto match = QRegularExpression(R"(([\w$]+)\s*\(([^()]*)\))").match(signature);
        if (!match.hasMatch()) { problem(tr("Place the cursor on a single-line function declaration.")); return; }
        QStringList parameters;
        for (auto parameter : match.captured(2).split(',')) {
            parameter = parameter.section('=', 0, 0).trimmed();
            if (parameter.isEmpty() || parameter == "void" || parameter == "self" || parameter == "cls") continue;
            const auto token = QRegularExpression(R"(([\w$]+)\s*(?:\[\])?$)").match(parameter);
            if (token.hasMatch()) parameters.append(token.captured(1));
        }
        const auto indent = QRegularExpression(R"(^\s*)").match(signature).captured();
        QString body;
        if (current()->language == "Python") {
            body = "\"\"\"" + match.captured(1) + ".\n\nArgs:\n";
            for (const auto &p : parameters) body += "    " + p + ": Description.\n";
            body += "\nReturns:\n    Description.\n\"\"\"";
        } else {
            body = "/**\n * " + match.captured(1) + ".\n";
            for (const auto &p : parameters) body += " * @param " + p + " Description.\n";
            body += " * @return Description.\n */";
        }
        bool ok = false;
        body = QInputDialog::getMultiLineText(this, tr("Review Documentation"), tr("Check parameter names and return information before inserting."), body, &ok);
        if (!ok) return;
        auto lines = body.split('\n');
        const bool python = current()->language == "Python";
        const auto level = QSettings().value("editor/indentSpaces", true).toBool()
            ? QString(qBound(1, QSettings().value("editor/indentWidth", 4).toInt(), 8), ' ') : QString("\t");
        const auto prefix = indent + (python ? level : QString());
        for (auto &line : lines) line.prepend(prefix);
        cursor.beginEditBlock();
        if (python) { cursor.movePosition(QTextCursor::EndOfBlock); cursor.insertText("\n" + lines.join('\n')); }
        else { cursor.movePosition(QTextCursor::StartOfBlock); cursor.insertText(lines.join('\n') + "\n"); }
        cursor.endEditBlock(); editor->setTextCursor(cursor);
    });
    markup->addAction(tr("Expand HTML Abbreviation…"), this, [this] {
        if (!current()) return;
        auto *editor = current()->focusedEditor();
        if (editor->isReadOnly()) return;
        auto cursor = editor->textCursor();
        bool ok = false;
        const auto text = QInputDialog::getText(this, tr("HTML Abbreviation"),
            tr("Supported: tag, .class, #id, >, +, *N. Example: ul>li.item*3"), QLineEdit::Normal, cursor.selectedText(), &ok);
        if (!ok) return;
        const auto expanded = ContentTools::expandHtml(text);
        if (expanded.isEmpty()) { problem(tr("Unsupported or oversized HTML abbreviation.")); return; }
        cursor.insertText(expanded); editor->setTextCursor(cursor);
    });
    markup->addAction(tr("Rename Matching Tag…"), this, [this] { renameMarkupTag(); });
    auto *colors = tools->addMenu(tr("Colors"));
    for (const auto &format : QStringList{"HEX", "RGB", "HSL"}) colors->addAction(tr("Insert or Replace Color as %1…").arg(format), this, [this, format] {
        if (!current()) return;
        auto *editor = current()->focusedEditor();
        if (editor->isReadOnly()) return;
        auto cursor = editor->textCursor();
        const auto initial = QColor(cursor.selectedText());
        const auto color = QColorDialog::getColor(initial.isValid() ? initial : QColor(Qt::white), this, tr("Color"), QColorDialog::ShowAlphaChannel);
        if (!color.isValid()) return;
        QString value;
        if (format == "HEX") value = color.alpha() == 255 ? color.name(QColor::HexRgb) :
            color.name(QColor::HexRgb) + QString::number(color.alpha(), 16).rightJustified(2, '0');
        else if (format == "RGB") value = QString("rgba(%1, %2, %3, %4)").arg(color.red()).arg(color.green()).arg(color.blue()).arg(color.alphaF(), 0, 'f', 3);
        else value = QString("hsla(%1, %2%, %3%, %4)").arg(qMax(0, color.hslHue())).arg(qRound(color.hslSaturationF() * 100)).arg(qRound(color.lightnessF() * 100)).arg(color.alphaF(), 0, 'f', 3);
        cursor.insertText(value); editor->setTextCursor(cursor);
    });
    addDataTools(file, edit, tools);
    addFileInspectionTools(file, tools);
}

void Window::renameMarkupTag() {
    if (!current()) return;
    auto *editor = current()->focusedEditor();
    if (editor->isReadOnly()) return;
    const auto text = editor->toPlainText();
    const int position = editor->textCursor().position();
    const QRegularExpression tokens(R"(<!--[\s\S]*?-->|<!\[CDATA\[[\s\S]*?\]\]>|<(/?)([A-Za-z_][\w:.-]*)\b(?:"[^"]*"|'[^']*'|[^'">])*>)");
    struct Tag { QString name; int start, length, offset; bool close, self; };
    QList<Tag> tags;
    auto matches = tokens.globalMatch(text);
    int chosen = -1;
    while (matches.hasNext()) {
        const auto match = matches.next();
        if (match.captured(2).isEmpty()) continue;
        const bool self = match.captured().endsWith("/>") || (current()->language == "HTML" && ContentTools::voidTag(match.captured(2)));
        if (position >= match.capturedStart() && position <= match.capturedEnd()) chosen = tags.size();
        tags.append({match.captured(2), int(match.capturedStart()), int(match.capturedLength()), int(match.capturedStart(2)), !match.captured(1).isEmpty(), self});
    }
    if (chosen < 0 || tags.at(chosen).self) { problem(tr("Place the cursor inside a paired opening or closing tag.")); return; }
    const auto tag = tags.at(chosen);
    int depth = 0, partner = -1;
    const int direction = tag.close ? -1 : 1;
    for (int i = chosen; i >= 0 && i < tags.size(); i += direction) {
        const auto &next = tags.at(i);
        if (next.self || next.name != tag.name) continue;
        depth += next.close == tag.close ? 1 : -1;
        if (!depth) { partner = i; break; }
    }
    if (partner < 0) { problem(tr("No matching tag found. Check the document structure.")); return; }
    bool ok = false;
    const auto name = QInputDialog::getText(this, tr("Rename Tag"), tr("New tag name"), QLineEdit::Normal, tag.name, &ok);
    if (!ok || !QRegularExpression(R"(^[A-Za-z_][\w:.-]*$)").match(name).hasMatch()) return;
    QTextCursor cursor(editor->document());
    cursor.beginEditBlock();
    for (const int i : {qMax(chosen, partner), qMin(chosen, partner)}) {
        cursor.setPosition(tags.at(i).offset); cursor.setPosition(tags.at(i).offset + tag.name.size(), QTextCursor::KeepAnchor); cursor.insertText(name);
    }
    cursor.endEditBlock(); editor->setTextCursor(cursor);
}
