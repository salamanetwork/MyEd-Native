#include "advanced_search.hpp"
#include "git_client.hpp"
#include "recovery_store.hpp"
#include "vt_screen.hpp"
#include "window.hpp"
int verifyBatch151Tools() {
    const auto n = SearchUtilities::normalize(QString::fromUtf8("إِلَى"), true, true);
    if (n.text != QString::fromUtf8("الي") || n.offsets.size() != n.text.size() + 1 ||
        SearchUtilities::fuzzyScore("some_function", "sfn") < 0)
        return 151;
    AdvancedSearch::Options options;
    options.needle = QString::fromUtf8("الى");
    options.ignoreMarks = options.normalizeArabic = true;
    const auto cancel = std::make_shared<std::atomic_bool>(false);
    const auto found = AdvancedSearch::find(QString::fromUtf8("إِلَى"), {"", "Text"}, options,
                                            AdvancedSearch::expression(options), 10, cancel);
    if (found.size() != 1 || found.first().start != 0 || found.first().length < 3)
        return 152;
    if (RecoveryStore::merge("a\nb", "A\nb", "a\nB") != "A\nB" ||
        !RecoveryStore::merge("a", "A", "B").contains("<<<<<<<"))
        return 153;
    const char statusBytes[] = "R  new name\0old name\0 M another\0";
    const auto status = GitTools::status(QByteArray(statusBytes, sizeof(statusBytes) - 1));
    if (status.size() != 2 || status.first().path != "new name" || status.first().original != "old name")
        return 154;
    const auto hunks =
        GitTools::hunks("diff --git a/a b/a\n--- a/a\n+++ b/a\n@@ -1 +1 @@\n-a\n+b\n@@ -3,0 +4,1 @@\n+c\n");
    if (hunks.size() != 2 || hunks[1].oldCount != 0 || !hunks[1].patch.contains("--- a/a"))
        return 155;
    VtScreen screen(4, 20);
    QByteArray keyboard;
    screen.write = [&](const QByteArray &s) {
        keyboard += s;
    };
    screen.feed("hello\r\nworld");
    auto frame = screen.frame();
    if (!frame.first().text.startsWith("hello") || !frame[1].text.startsWith("world"))
        return 156;
    screen.feed("\x1b[?1049h\x1b[2J\x1b[Halternate");
    if (!screen.alternate || !screen.frame().first().text.startsWith("alternate"))
        return 157;
    screen.feed("\x1b[?1049l");
    if (screen.alternate || !screen.frame().first().text.startsWith("hello"))
        return 158;
    screen.feed("\x1b[?2004h");
    keyboard.clear();
    screen.paste("sample", true);
    if (!keyboard.contains("\x1b[200~sample\x1b[201~"))
        return 159;
    screen.resize(6, 30);
    if (screen.rows() != 6 || screen.columns() != 30)
        return 160;
    return 0;
}
