#include "window.hpp"
#include <QDockWidget>
#include <QMenu>
#include <QTextLayout>
#include <QToolButton>
#include <cstdio>

int runSmokeTests(QApplication &app, Window &window) {
    if (!window.verifyContexts()) return 5;
    window.show();
    app.processEvents();
    for (auto *panel : window.findChildren<QDockWidget *>(QString(), Qt::FindDirectChildrenOnly)) {
        auto *content = panel->widget();
        auto *header = panel->titleBarWidget();
        auto *pin = header ? header->findChild<QToolButton *>("MyEdPanelPin") : nullptr;
        const auto fail = [panel](int code, const char *stage) {
            std::fprintf(stderr, "Panel %s failed at %s (%d)\n", qPrintable(panel->windowTitle()), stage, code);
            std::fflush(stderr);
            return code;
        };
        if (!content || !pin) return fail(42, "locate content and controls");
        const auto area = window.dockWidgetArea(panel);
        panel->show();
        pin->click();
        app.processEvents();
        if (panel->isVisible() || panel->isFloating() || panel->widget() != content) return fail(43, "auto-hide");
        QToolButton *tab = nullptr;
        for (auto *candidate : window.findChildren<QToolButton *>("MyEdPanelTab"))
            if (candidate->text() == panel->windowTitle() && !candidate->isHidden()) tab = candidate;
        if (!tab) return fail(44, "locate rail button");
        tab->click();
        app.processEvents();
        if (!content->isVisible() || content->window() != &window ||
            panel->geometry().intersects(window.centralWidget()->geometry()))
            return fail(45, "reveal without overlapping the editor");
        for (auto *peer : window.findChildren<QDockWidget *>(QString(), Qt::FindDirectChildrenOnly)) {
            if (peer != panel && peer->isVisible() && !peer->isFloating() && window.dockWidgetArea(peer) == area)
                return fail(52, "switch tools within the same sidebar");
        }
        pin->click();
        if (panel->widget() != content || panel->isFloating() || window.dockWidgetArea(panel) != area) return fail(46, "pin sidebar");
        auto *floating = header->findChild<QToolButton *>("MyEdPanelFloat");
        auto *dismiss = header->findChild<QToolButton *>("MyEdPanelClose");
        if (!floating || !dismiss) return fail(47, "locate float and close controls");
        floating->click();
        if (!panel->isFloating()) return fail(48, "float");
        floating->click();
        if (panel->isFloating()) return fail(49, "return to dock");
        dismiss->click();
        if (panel->isVisible()) return fail(50, "close");
        panel->show();
        if (!panel->isVisible()) return fail(51, "reopen");
    }
    auto *terminal = window.findChild<QDockWidget *>("Terminal");
    if (!terminal || window.dockWidgetArea(terminal) != Qt::BottomDockWidgetArea) return 53;
    QMenu *terminalMenu = nullptr;
    for (auto *button : window.findChildren<QToolButton *>("MyEdPanelTab")) {
        if (button->text() == terminal->windowTitle()) terminalMenu = button->findChild<QMenu *>();
    }
    if (!terminalMenu) return 54;
    const auto activate = [terminalMenu](const QString &label) {
        for (auto *action : terminalMenu->actions())
            if (action->text() == label) { action->trigger(); return true; }
        return false;
    };
    for (const auto &[label, edge] : QList<QPair<QString, Qt::DockWidgetArea>>{
        {"Dock Top", Qt::TopDockWidgetArea}, {"Dock Left", Qt::LeftDockWidgetArea},
        {"Dock Right", Qt::RightDockWidgetArea}, {"Dock Bottom", Qt::BottomDockWidgetArea}}) {
        if (!activate(label) || window.dockWidgetArea(terminal) != edge) return 55;
    }
    if (!activate("Split Below Editor") || terminal->parentWidget() != window.centralWidget()) return 56;
    if (!activate("Dock Bottom") || window.dockWidgetArea(terminal) != Qt::BottomDockWidgetArea) return 57;
    Document php("index.php", "<?php");
    if (php.language != "PHP" || myEdFileIcon("a.c").isNull() || myEdFileIcon("a.hpp").isNull() ||
        myEdFileIcon("app.edw").isNull()) return 58;
    window.hide();
    for (const auto &definition : additionalBuiltInSyntax()) {
        const auto file = QStringLiteral("sample.") + definition.extensions.first();
        const auto keyword = definition.keywords.first();
        QTextDocument text;
        text.setPlainText(keyword + " test " + (definition.lineComment.isEmpty() ? definition.blockStart + " " + keyword + definition.blockEnd : definition.lineComment + " " + keyword));
        Syntax highlighter(&text);
        highlighter.setLanguage(definition.name);
        const auto formats = text.firstBlock().layout()->formats();
        if (Document::detect(file) != definition.name || formats.size() != 2 ||
            formats.first().start != 0 || formats.first().length != keyword.size() ||
            formats.last().start != keyword.size() + 6 ||
            formats.first().format.foreground() == formats.last().format.foreground()) return 59;
    }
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
    Document blank({}, {});
    Document unchanged("existing.cpp", "int value;\n");
    if (blank.isDirty() || unchanged.isDirty()) return 35;
    unchanged.source->moveCursor(QTextCursor::End);
    unchanged.source->insertPlainText(" ");
    if (!unchanged.isDirty()) return 36;
    unchanged.source->undo();
    if (unchanged.isDirty()) return 37;
    unchanged.source->redo();
    if (!unchanged.isDirty()) return 38;
    unchanged.markSaved();
    if (unchanged.isDirty()) return 39;
    unchanged.source->undo();
    if (!unchanged.isDirty()) return 40;
    unchanged.source->redo();
    if (unchanged.isDirty()) return 41;
    Document multi("multi.txt", "one\ntwo");
    multi.source->moveCursor(QTextCursor::Start);
    multi.source->addCaretVertically(false);
    QKeyEvent typed(QEvent::KeyPress, Qt::Key_X, Qt::NoModifier, "x");
    QApplication::sendEvent(multi.source, &typed);
    if (multi.source->toPlainText() != "xone\nxtwo") return 60;
    multi.source->undo();
    if (multi.source->toPlainText() != "one\ntwo") return 61;
    multi.source->redo();
    if (multi.source->toPlainText() != "xone\nxtwo") return 62;
    Document snippet("snippet.cpp", "");
    snippet.source->insertSnippet("int ${1:value} = ${2:0};${0}");
    if (snippet.source->toPlainText() != "int value = 0;" ||
        snippet.source->textCursor().selectedText() != "value") return 63;
    QKeyEvent tabKey(QEvent::KeyPress, Qt::Key_Tab, Qt::NoModifier);
    QApplication::sendEvent(snippet.source, &tabKey);
    if (snippet.source->textCursor().selectedText() != "0") return 64;
    Document history("history.txt", "");
    for (int i = 0; i < 25; ++i) history.source->insertPlainText("x");
    for (int i = 0; i < 25; ++i) history.source->undo();
    if (history.source->toPlainText() != "xxxxx") return 30;
    for (int i = 0; i < 25; ++i) history.source->redo();
    if (history.source->toPlainText() != QString(25, 'x')) return 31;
    history.splitCode(Qt::Horizontal);
    if (history.codeSplitState().isEmpty()) return 32;
    history.closeCodeSplit();
    Document other("other.txt", "peer");
    history.splitCode(Qt::Vertical, &other);
    const auto savedSplit = history.codeSplitState();
    if (history.splitTarget() != &other || savedSplit.value("peerFile").toString() != "other.txt") return 33;
    history.closeCodeSplit();
    history.restoreCodeSplit(savedSplit, &other);
    if (history.splitTarget() != &other) return 34;
    history.closeCodeSplit();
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
