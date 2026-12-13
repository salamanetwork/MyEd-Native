#include "window.hpp"
#include "markdown_tools.hpp"
#include "print_tools.hpp"
#include "project_preferences.hpp"
#include <QPdfWriter>
#include <QBuffer>
#include <QAbstractTextDocumentLayout>
#include "project_operations.hpp"
#include <QTemporaryDir>
#include "text_operations.hpp"
#include "content_tools.hpp"
#include <QStringConverter>
#include <QDockWidget>
#include <QMenu>
#include <QTextLayout>
#include <QToolButton>
#include <cstdio>

int verifyParallelLanguageServers(QApplication &app);
int verifyExtensionsAndTasks(QApplication &app);
int verifyInsightTools(QApplication &app);
int verifyBatch151Tools();
int verifyNextBatch(QApplication &app);
int verifyDebugAndTasks(QApplication &app);
int runSmokeTests(QApplication &app, Window &window) {
    if (const int failure = verifyParallelLanguageServers(app)) return failure;
    if (const int failure = verifyExtensionsAndTasks(app)) return failure;
    if (const int failure = verifyInsightTools(app)) return failure;
    if (const int failure = verifyNextBatch(app)) return failure;
    if (const int failure = verifyBatch151Tools()) return failure;
    if (const int failure = verifyDebugAndTasks(app)) return failure;
    const auto headingValues = MarkdownTools::headings("# First\n```\n# Not a heading\n```\nSecond\n======\n");
    if (headingValues.size() != 2 || headingValues.at(1).line != 4) return 111;
    const auto tableValues = MarkdownTools::tables("| Name | Value |\n| --- | :---: |\n| a\\|b | c |\n");
    if (tableValues.size() != 1 || tableValues.first().rows.at(1).first() != "a|b" ||
        MarkdownTools::tables(MarkdownTools::serializeTable(tableValues.first().rows, tableValues.first().separators)).size() != 1) return 112;
    QTextDocument rich; rich.setMarkdown("# Heading\nText"); MarkdownTools::mapHeadings(&rich, {{"Heading", 0, 1}});
    if (!rich.firstBlock().blockFormat().property(MarkdownTools::SourceLineProperty).isValid() || rich.firstBlock().blockFormat().property(MarkdownTools::SourceLineProperty).toInt() != 0) return 113;
    QImage image(2, 2, QImage::Format_RGB32); image.fill(Qt::red);
    QTextDocument html; html.addResource(QTextDocument::ImageResource, QUrl("image.png"), image); QTextCursor imageCursor(&html); imageCursor.insertImage("image.png");
    QString htmlError; const auto standalone = MarkdownTools::standaloneHtml(&html, htmlError);
    if (!htmlError.isEmpty() || !standalone.contains("data:image/png;base64,")) return 114;
    QByteArray pdf; QBuffer pdfOutput(&pdf); pdfOutput.open(QIODevice::WriteOnly);
    QTextDocument printable; printable.setPlainText(QString("Printable line\n").repeated(200)); QString printError;
    { QPdfWriter writer(&pdfOutput); writer.setResolution(96); if (!PrintTools::render(&printable, &writer, "sample.txt", "${FILE_NAME} ${PAGE}/${PAGES}", printError)) return 115; }
    if (!pdf.startsWith("%PDF") || printable.pageCount() < 2) return 116;
    QVariantMap environment; QString configError;
    if (!ProjectPreferences::parseEnvironment("NAME=a=b\nOTHER=value", environment, configError) || environment.value("NAME").toString() != "a=b" ||
        ProjectPreferences::parseEnvironment("INVALID-NAME=value", environment, configError)) return 117;
    const QJsonObject config{{"schemaVersion", 1}, {"toolchain", QJsonObject{{"program", "python"}, {"arguments", QJsonArray{"-u"}}}}};
    if (!ProjectPreferences::validate(config, configError) || ProjectPreferences::validate({{"schemaVersion", 999}}, configError)) return 118;
    Editor typography("line one\nline two", nullptr);
    auto *spacingLayout = static_cast<SpacedPlainLayout *>(typography.document()->documentLayout());
    const auto firstBlock = typography.document()->firstBlock();
    spacingLayout->setHeightPercent(100); const auto normalHeight = spacingLayout->blockBoundingRect(firstBlock).height();
    spacingLayout->setHeightPercent(180); const auto spacedHeight = spacingLayout->blockBoundingRect(firstBlock).height();
    if (spacedHeight < normalHeight * 1.7 || typography.toPlainText() != "line one\nline two") return 119;
    spacingLayout->setHeightPercent(100);
    const auto presets = languageServerPresets();
    if (presets.value("HTML").key == presets.value("JavaScript").key || presets.value("CSS").key == presets.value("Python").key) return 88;
    QTemporaryDir fixture;
    QDir().mkpath(fixture.filePath("skip"));
    QFile input(fixture.filePath("keep.txt")); input.open(QIODevice::WriteOnly); input.write("original"); input.close();
    QFile skipped(fixture.filePath("skip/a.txt")); skipped.open(QIODevice::WriteOnly); skipped.write("ignored"); skipped.close();
    const auto cancellation = std::make_shared<std::atomic_bool>(false);
    const auto listed = collectProjectFiles(fixture.path(), {"skip"}, false, false, cancellation);
    if (listed.size() != 1 || !listed.first().endsWith("keep.txt") || ProjectOperations::inside(fixture.path(), fixture.path() + "/../outside")) return 89;
    QString writeError;
    if (ProjectOperations::applyWrites({{input.fileName(), "wrong baseline", "bad", true}}, writeError) ||
        ProjectOperations::digest(input.fileName()) != QCryptographicHash::hash("original", QCryptographicHash::Sha256)) return 90;
    const auto origin = fixture.filePath("a.md"), oldTarget = fixture.filePath("old.txt"), newTarget = fixture.filePath("nested/new.txt");
    if (ProjectOperations::relocateMarkdown("[link](old.txt#section)", origin, oldTarget, newTarget) != "[link](nested/new.txt#section)") return 91;
    if (!window.verifyContexts()) return 5;
    if (!window.verifyWindowTools()) return 94;
    window.show();
    app.processEvents();
    if(!window.verifyRefinedUx(app))return 197;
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
    if (TextOperations::sortLines("b\na\n") != "a\nb\n" ||
        TextOperations::sortLines("b\na") != "a\nb" ||
        TextOperations::sortLines("b\na\na\n", true) != "a\nb\n" ||
        TextOperations::sortLines("a\nB\n", false, true, Qt::CaseInsensitive) != "B\na\n") return 65;
    if (TextOperations::alignLines("    a=1\n  longer=2\n", "=") !=
        "    a    =1\n  longer =2\n") return 66;
    Document rectangle("rectangle.txt", "\talpha\n    bravo\nxy");
    auto *rect = rectangle.source;
    if (rect->visualColumn("\talpha", 1) != 4 || rect->offsetAtColumn("\talpha", 4, false) != 1 ||
        rect->offsetAtColumn("\talpha", 2, false) != 0 ||
        rect->offsetAtColumn("\talpha", 2, true) != 1) return 67;
    auto selection = rect->textCursor();
    selection.setPosition(1);
    selection.setPosition(12, QTextCursor::KeepAnchor);
    rect->setTextCursor(selection);
    rect->splitSelectionCarets(true);
    QApplication::sendEvent(rect, &typed);
    if (rect->toPlainText() != "\txlpha\n    xravo\nxy") return 68;
    rect->undo();
    if (rect->toPlainText() != "\talpha\n    bravo\nxy") return 69;
    QString decoded;
    const auto originalString = QString::fromUtf8("Arabic عربي \" \n\t");
    if (!ContentTools::decodeJsonString(ContentTools::jsonString(originalString), decoded) || decoded != originalString ||
        ContentTools::decodeJsonString("123", decoded)) return 70;
    QList<QStringList> csv; QString csvError;
    const auto csvText = QString("a,b\n\"x,y\",\"line1\nline2\"\n");
    if (!ContentTools::parseCsv(csvText, ',', csv, csvError) || csv.size() != 2 || csv.at(1).at(0) != "x,y" ||
        ContentTools::writeCsv(csv, ',', true) != csvText || ContentTools::parseCsv("\"unclosed", ',', csv, csvError)) return 71;
    if (ContentTools::expandHtml("ul>li.item*2") != "<ul><li class=\"item\"></li><li class=\"item\"></li></ul>" ||
        !ContentTools::expandHtml("li*999999").isEmpty() || ContentTools::expandHtml("img") != "<img>") return 72;
    const auto oldTags = QSettings().value("editor/closeMarkupTags");
    QSettings().setValue("editor/closeMarkupTags", true);
    Document markup("sample.xml", "<root"); markup.source->moveCursor(QTextCursor::End);
    QKeyEvent angle(QEvent::KeyPress, Qt::Key_Greater, Qt::NoModifier, ">");
    QApplication::sendEvent(markup.source, &angle);
    if (oldTags.isValid()) QSettings().setValue("editor/closeMarkupTags", oldTags); else QSettings().remove("editor/closeMarkupTags");
    if (markup.source->toPlainText() != "<root></root>" || markup.source->textCursor().position() != 6) return 73;
    markup.source->undo();
    if (markup.source->toPlainText() != "<root") return 74;
    Document encoded("encoding.txt", "text"); encoded.encodingName = "UTF-16LE";
    if (!encoded.isDirty() || !encoded.hasFormatChanges()) return 75;
    encoded.markSaved(); if (encoded.isDirty()) return 76;
    Document occurrences("occurrences.txt", "one one one");
    occurrences.source->moveCursor(QTextCursor::Start);
    occurrences.source->selectNextOccurrence();
    occurrences.source->selectNextOccurrence(true);
    if (occurrences.source->textCursor().selectionStart() != 4) return 77;
    QApplication::sendEvent(occurrences.source, &typed);
    if (occurrences.source->toPlainText() != "one x one") return 78;
    const QString ordered = "{\"z\":1,\"a\":\"space inside\"}";
    const auto formattedJson = ContentTools::formatJson(ordered, false, 2);
    if (ContentTools::formatJson(formattedJson, true) != ordered || formattedJson.indexOf("z") > formattedJson.indexOf("a")) return 79;
    if (ContentTools::expandHtml("div>span+a") != "<div><span></span><a></a></div>") return 80;
    Document history("history.txt", "");
    for (int i = 0; i < 25; ++i) history.source->insertPlainText("x");
    for (int i = 0; i < 25; ++i) history.source->undo();
    if (history.source->toPlainText() != "xxxxx") return 30;
    for (int i = 0; i < 25; ++i) history.source->redo();
    if (history.source->toPlainText() != QString(25, 'x')) return 31;
    history.splitCode(Qt::Horizontal);
    if (history.codeSplitState().isEmpty()) return 32;
    history.splitCode(Qt::Vertical);
    if (history.codeSplitState().value("paneCount").toInt() != 3) return 92;
    const auto nested = history.codeSplitState();
    history.closeCodeSplit(); history.restoreCodeSplit(nested);
    if (history.codeSplitState().value("paneCount").toInt() != 3) return 93;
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
