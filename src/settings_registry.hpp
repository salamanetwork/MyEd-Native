#pragma once
#include <QColor>
#include <QFont>
#include <QJsonArray>
#include <QJsonObject>
#include <QKeySequence>
#include <QSettings>
struct SettingSpec {
    QString key;
    QVariant fallback;
    QString note;
};
inline QList<SettingSpec> settingSpecs() {
    return {
        {"completion/delayMs", 20, "Completion delay 0–1000 ms; per-language override available"},
        {"completion/resultLimit", 100, "Completion results 20–500; per-language override available"},
        {"completion/showSources", false, "Show each suggestion's source"},
        {"completion/server", true, "Include language server suggestions"},
        {"completion/workspace", true, "Include workspace-index suggestions"},
        {"completion/document", true, "Include nearby document words"},
        {"completion/keywords", true, "Include language keywords"},
        {"completion/snippets", true, "Include snippets"},
        {"lsp/metrics", true, "Keep up to 200 response timings per server; no source text"},
        {"lsp/autoRestart", false, "Automatically restart unexpectedly stopped servers"},
        {"lsp/restartLimit", 2, "Automatic restart limit 0–5"},
        {"lsp/restartAfterTimeouts", 0,
         "Restart a stalled server after 1–10 consecutive request timeouts; 0 disables; autoRestart also "
         "required"},
        {"lsp/requestTimeoutMs", 15000, "Request timeout 1000–60000 ms"},
        {"lsp/initializeTimeoutMs", 15000, "Initialization timeout 1000–60000 ms"},
        {"diagnostics/trackUncleanExit", true, "Track unclean shutdowns without storing source text"},
        {"diagnostics/localReports", true, "Keep local unclean-exit metadata; never upload automatically"},
        {"diagnostics/suggestSafeMode", true, "Offer diagnostic mode after an unclean exit"},
        {"diagnostics/crashDumps", false,
         "Windows: opt in to local minidumps; may contain sensitive memory; restart required"},
        {"diagnostics/performanceEnabled", true, "Keep up to 500 local timing samples"},
        {"diagnostics/lagThresholdMs", 200, "UI delay threshold in milliseconds"},
        {"startup/safeModeNext", false, "Open next launch in diagnostic mode"},
        {"files/largeFileMode", true, "Automatically reduce syntax work for large files"},
        {"files/largeFileThresholdKiB", 1024, "Large-file threshold 128–8192 KiB of decoded text"},
        {"files/largeFileSkipServices", true, "Skip automatic language-service startup in large-file mode"},
        {"index/enabled", true, "Enable background project indexing"},
        {"index/cancelGraceMs", 500,
         "Cooperative cancellation grace 0–3000 ms; 0 forces immediate termination"},
        {"index/verifyContentHashes", false,
         "Verify cached source content with SHA-256 in the worker; adds file reads each indexing pass"},
        {"index/autoPauseHighCpu", false,
         "Pause indexing when sampled overall CPU is high; manual pause is preserved"},
        {"index/cpuPauseThreshold", 90, "Pause threshold 50–99%; resume 15 points below it"},
        {"extensions/logRetention", 10, "Keep 1–50 log sessions per extension"},
        {"index/throttleMs", 0, "Delay 0–20 ms per indexed file to reduce background load"},
        {"extensions/stopOnTimeout", true, "Stop only an unresponsive extension after its command timeout"},
        {"extensions/logLimitMiB", 2, "Per-extension log rotation limit 1–16 MiB"},
        {"updates/channel", "stable", "stable or preview; checks run only when requested"},
        {"startup/restoreEditors", true, "Restore previous session"},
        {"startup/layoutBeforeShow", true, "Restore layout before showing"},
        {"preferences/theme", "System", "System, Light or Dark"},
        {"preferences/rtl", false, "Mirror UI direction"},
        {"preferences/uiZoom", 0, "UI font adjustment -5 to12"},
        {"editor/historyLimit", 20, "Undo history1–10000"},
        {"editor/indentWidth", 4, "Indent1–8"},
        {"editor/indentSpaces", true, "Spaces rather than tabs"},
        {"editor/autoIndent", true, "Automatic indentation"},
        {"editor/braceIndent", true, "Indent brace blocks"},
        {"editor/pairParens", false, "Pair parentheses"},
        {"editor/pairSquares", false, "Pair brackets"},
        {"editor/pairBraces", false, "Pair braces"},
        {"editor/braceStyle", "asTyped", "asTyped or allman"},
        {"editor/closeMarkupTags", false, "Close HTML/XML tags"},
        {"editor/automaticCompletion", true, "Completion while typing"},
        {"editor/completionChars", 2, "Minimum prefix1–3"},
        {"editor/completionDocs", true, "Completion documentation"},
        {"editor/symbolHover", true, "Symbol documentation"},
        {"editor/keywordCompletion", true, "Keyword suggestions"},
        {"editor/wordCompletion", true, "Document words"},
        {"editor/snippetSuggestions", true, "Context snippets"},
        {"editor/selectFirstCompletion", true, "Select first suggestion"},
        {"editor/lineHeight", 100, "Line height100–250%"},
        {"editor/caretWidth", 1, "Caret1–8px"},
        {"editor/caretBlink", 1000, "Blink0–3000ms"},
        {"editor/readingMode", false, "Reading width"},
        {"editor/readingColumns", 90, "Reading40–160columns"},
        {"editor/focusIndicator", true, "Outline focused editor/panel"},
        {"index/memoryMiB", 128, "Estimated index payload budget16–1024MiB"},
        {"files/openBudgetMiB", 256, "Estimated open text budget32–4096MiB"},
        {"index/followSymlinks", false, "Follow symlinks inside root; deduplicate targets"},
        {"index/watchEnabled", true, "Watch source changes"},
        {"index/allWorkspaceRoots", true, "Index all workspace roots"},
        {"project/respectGitignore", true, "Respect Git ignore"},
        {"project/revealExcluded", false, "Include excluded files"},
        {"project/editorConfig", true, "Honor EditorConfig"},
        {"terminal/loadPowerShellProfile", false, "Load PowerShell profile"},
        {"terminal/confirmMultilinePaste", true, "Confirm multiline paste"},
        {"tasks/killDescendantsOnStop", true, "Stop descendant processes when supported"},
        {"recovery/watchExternal", true, "Watch external changes"},
        {"recovery/warnOtherWindow", true, "Duplicate file warning"},
        {"explorer/showSize", true, "Show file sizes"},
        {"explorer/sortColumn", 0, "Sort column0name1size2type3date"},
        {"explorer/sortDescending", false, "Descending sort"},
        {"ui/customPalette", false, "Use customized theme colors"},
        {"ui/windowColor", QColor("#232323"), "Window color"},
        {"ui/baseColor", QColor("#191919"), "Editor background"},
        {"ui/textColor", QColor("#eeeeee"), "Text color"},
        {"ui/buttonColor", QColor("#303030"), "Button background"},
        {"ui/accentColor", QColor("#365887"), "Selection/accent"},
        {"syntax/function", QColor(), "Function-like identifier color (lexical)"},
        {"syntax/number", QColor(), "Number color"},
        {"syntax/key", QColor(), "Keyword / tag color (empty uses theme)"},
        {"syntax/value", QColor(), "String / value color"},
        {"syntax/comment", QColor(), "Comment color"}};
}
inline QJsonObject settingsSnapshot() {
    QSettings s;
    QJsonObject values;
    for (const auto &spec : settingSpecs()) {
        auto v = s.value(spec.key, spec.fallback);
        if (spec.fallback.metaType().id() == QMetaType::QColor)
            values.insert(spec.key,
                          v.value<QColor>().isValid() ? v.value<QColor>().name(QColor::HexArgb) : QString());
        else
            values.insert(spec.key, QJsonValue::fromVariant(v));
    }
    return {{"schemaVersion", 1}, {"values", values}};
}
inline bool parseSettings(const QJsonObject &document, QVariantMap &result, QString &error) {
    if (document.value("schemaVersion").toInt() != 1 || !document.value("values").isObject()) {
        error = "Expected settings schemaVersion1 and values object";
        return false;
    }
    const auto values = document.value("values").toObject();
    QMap<QString, SettingSpec> known;
    for (const auto &s : settingSpecs())
        known.insert(s.key, s);
    for (auto i = values.begin(); i != values.end(); ++i) {
        if (!known.contains(i.key())) {
            error = "Unknown setting: " + i.key();
            return false;
        }
        const auto spec = known.value(i.key());
        const auto type = spec.fallback.metaType().id();
        QVariant value;
        if (type == QMetaType::QColor) {
            if (!i.value().isString()) {
                error = "Expected color string";
                return false;
            }
            QColor c(i.value().toString());
            if (!i.value().toString().isEmpty() && !c.isValid()) {
                error = "Invalid color";
                return false;
            }
            value = c;
        } else if (type == QMetaType::Bool) {
            if (!i.value().isBool()) {
                error = "Expected boolean: " + i.key();
                return false;
            }
            value = i.value().toBool();
        } else if (type == QMetaType::Int) {
            if (!i.value().isDouble() || i.value().toDouble() != i.value().toInt()) {
                error = "Expected integer: " + i.key();
                return false;
            }
            value = i.value().toInt();
        } else {
            if (!i.value().isString() || i.value().toString().size() > 4096) {
                error = "Expected bounded string";
                return false;
            }
            value = i.value().toString();
        }
        if (type == QMetaType::Int) {
            const QMap<QString, QPair<int, int>> ranges{{"editor/historyLimit", {1, 10000}},
                                                        {"editor/indentWidth", {1, 8}},
                                                        {"editor/completionChars", {1, 3}},
                                                        {"editor/lineHeight", {100, 250}},
                                                        {"editor/caretWidth", {1, 8}},
                                                        {"editor/caretBlink", {0, 3000}},
                                                        {"editor/readingColumns", {40, 160}},
                                                        {"preferences/uiZoom", {-5, 12}},
                                                        {"index/memoryMiB", {16, 1024}},
                                                        {"index/cancelGraceMs", {0, 3000}},
                                                        {"files/openBudgetMiB", {32, 4096}},
                                                        {"completion/delayMs", {0, 1000}},
                                                        {"completion/resultLimit", {20, 500}},
                                                        {"lsp/restartLimit", {0, 5}},
                                                        {"lsp/restartAfterTimeouts", {0, 10}},
                                                        {"lsp/requestTimeoutMs", {1000, 60000}},
                                                        {"lsp/initializeTimeoutMs", {1000, 60000}},
                                                        {"explorer/sortColumn", {0, 3}},
                                                        {"diagnostics/lagThresholdMs", {50, 10000}},
                                                        {"index/throttleMs", {0, 20}},
                                                        {"index/cpuPauseThreshold", {50, 99}},
                                                        {"extensions/logRetention", {1, 50}},
                                                        {"files/largeFileThresholdKiB", {128, 8192}},
                                                        {"extensions/logLimitMiB", {1, 16}}};
            if (ranges.contains(i.key()) && (value.toInt() < ranges.value(i.key()).first ||
                                             value.toInt() > ranges.value(i.key()).second)) {
                error = "Out of range: " + i.key();
                return false;
            }
        }
        if (i.key() == "preferences/theme" &&
            !QStringList{"System", "Light", "Dark"}.contains(value.toString())) {
            error = "Unknown theme";
            return false;
        }
        if (i.key() == "editor/braceStyle" && !QStringList{"asTyped", "allman"}.contains(value.toString())) {
            error = "Unknown brace style";
            return false;
        }
        if (i.key() == "updates/channel" && !QStringList{"stable", "preview"}.contains(value.toString())) {
            error = "Unknown update channel";
            return false;
        }
        result.insert(i.key(), value);
    }
    return true;
}
inline bool shortcutsConflict(const QKeySequence &a, const QKeySequence &b) {
    return !a.isEmpty() && !b.isEmpty() &&
           (a.matches(b) != QKeySequence::NoMatch || b.matches(a) != QKeySequence::NoMatch);
}
