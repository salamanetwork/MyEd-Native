#include "window.hpp"
#include "advanced_search.hpp"
#include <QEventLoop>
#include <QTemporaryDir>

static bool waitInsight(const std::function<bool()> &done) {
    if (done()) return true;
    QEventLoop loop; QTimer tick, timeout; tick.setInterval(20); timeout.setSingleShot(true);
    QObject::connect(&tick, &QTimer::timeout, &loop, [&] { if (done()) loop.quit(); });
    QObject::connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit); tick.start(); timeout.start(4000); loop.exec(); return done();
}
int verifyInsightTools(QApplication &app) {
    const auto source = QString("int f() {\n  const char *s = \"}\";\n  if (true) {\n    return 1;\n  }\n}\n");
    const auto ranges = CodeStructure::ranges(source, "C/C++");
    if (ranges.size() != 2 || ranges.first().first != 0 || ranges.first().last != 5) return 121;
    const int open = source.indexOf('{'), close = source.lastIndexOf('}');
    if (CodeStructure::matching(source, open, "C/C++") != close || CodeStructure::matching(source, close, "C/C++") != open) return 122;
    const auto py = CodeStructure::ranges("def f():\n    if True:\n        pass\nnext_value = 1", "Python");
    if (py.size() != 2 || py.first().last != 2) return 123;
    Document doc("fold.cpp", source); const auto before = doc.source->toPlainText(); doc.source->fold(0, 1);
    if (doc.source->document()->findBlockByNumber(2).isVisible() || doc.source->foldedState().isEmpty() || doc.isDirty() || doc.source->toPlainText() != before) return 124;
    const auto folded = doc.source->foldedState(); doc.source->unfoldAll(); doc.source->restoreFoldedState(folded);
    if (doc.source->document()->findBlockByNumber(3).isVisible()) return 125;
    doc.source->revealLine(3); if (!doc.source->document()->findBlockByNumber(3).isVisible()) return 126;
    AdvancedSearch::Options o; o.needle = "foo\nbar"; o.replacement = "replacement";
    auto cancel = std::make_shared<std::atomic_bool>(false);
    auto found = AdvancedSearch::find("start\nfoo\nbar\nend", {"", "Text"}, o, AdvancedSearch::expression(o), 10, cancel);
    if (found.size() != 1 || found.first().line != 1 || found.first().column != 0 || found.first().after != "replacement") return 127;
    o.regex = true; o.needle = "(foo)\\s+(bar)"; o.replacement = "$2:$1";
    found = AdvancedSearch::find("foo bar", {"", "Text"}, o, AdvancedSearch::expression(o), 10, cancel);
    if (found.size() != 1 || found.first().after != "bar:foo") return 128;
    o.regex = false; o.needle = "needle"; o.skipNonCode = true;
    found = AdvancedSearch::find("needle // needle\n\"needle\"", {"", "C/C++"}, o, AdvancedSearch::expression(o), 10, cancel);
    if (found.size() != 1 || found.first().start != 0) return 129;
    o.skipNonCode = false; o.whole = true;
    found = AdvancedSearch::find("needle needleSuffix", {"", "Text"}, o, AdvancedSearch::expression(o), 10, cancel);
    if (found.size() != 1) return 130;
    cancel->store(true); if (!AdvancedSearch::find("needle", {"", "Text"}, o, AdvancedSearch::expression(o), 10, cancel).isEmpty()) return 131;
    QTemporaryDir folder; OutlineClient client(&app); client.start(QCoreApplication::applicationFilePath(), {"--mock-lsp", "insight"}, folder.path()); client.update(folder.filePath("sample.cpp"), "cpp", "int x;");
    if (!waitInsight([&] { return client.initialized(); })) return 132;
    if (!client.supports("codeActionProvider") || client.initializationMs < 0) return 133;
    bool received = false; QJsonObject response;
    client.request("textDocument/inlayHint", {}, "inlayHintProvider", [&](const QJsonObject &r) { received = true; response = r; });
    if (!waitInsight([&] { return received; }) || !response.value("result").isArray() || client.lastLatency < 0) return 134;
    received = false; client.request("textDocument/unsupported", {}, "nonexistentProvider", [&](const QJsonObject &r) { received = r.contains("error"); });
    if (!received) return 135;
    received = false; client.request("textDocument/definition", {}, "definitionProvider", [&](const QJsonObject &r) { received = true; response = r; }); client.update(folder.filePath("sample.cpp"), "cpp", "int changed;");
    if (!waitInsight([&] { return received; }) || !response.contains("error")) return 136;
    bool reviewed = false; client.applyEdit = [&](const QJsonObject &edit, std::function<void(bool)> reply) { reviewed = edit.contains("changes"); reply(false); };
    client.request("workspace/executeCommand", {{"command", "test"}}, "executeCommandProvider", [](const QJsonObject &) {});
    if (!waitInsight([&] { return reviewed; })) return 137;
    client.stop(); return 0;
}
