#pragma once
#include <QAction>
#include <QCryptographicHash>
#include <QPointer>
#include <QStringList>
struct EditorCommand {
    QString id, title, category, legacyKey;
    QStringList aliases;
    QPointer<QAction> action;
};
inline QString cleanCommandText(QString text) {
    text.remove('&');
    return text.trimmed();
}
inline QString commandId(const QString &key) {
    return QString::fromLatin1(QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Sha256).toHex());
}
inline QString commandCategory(const QString &key) {
    const auto lower = key.toLower();
    if (lower.endsWith(" / command palette…"))
        return "Tools";
    if (lower.endsWith(" / go to definition") || lower.endsWith(" / go to declaration") ||
        lower.endsWith(" / find references"))
        return "Go";
    if (lower.endsWith(" / rename symbol…"))
        return "Code";
    if (lower.startsWith("selection /") || lower.contains("selection tools /") ||
        lower.contains("selection operations /") || lower.contains("multiple cursors /"))
        return "Selection";
    if (lower.endsWith(" / show menu bar"))
        return "View";
    if (lower.startsWith("git /"))
        return "Git";
    if (lower.contains("debugger") || lower.contains("tests and coverage") || lower.contains("task flows") ||
        lower.contains("project tasks") || lower.contains("project runtime and tasks"))
        return "Run";
    if (lower.startsWith("development /") || lower.startsWith("lsp client /") ||
        lower.contains("syntax highlighting /") || lower.contains("formatting /"))
        return "Code";
    if (lower.contains("workspace roots") || lower.contains("explorer tools") || lower.contains("indexing") ||
        lower.startsWith("workspace /"))
        return "Workspace";
    if (lower.contains("preferences") || lower.contains("settings") || lower.contains("keyboard shortcuts") ||
        lower.contains("theme") || lower.contains("toolbar appearance"))
        return "Settings";
    if (lower.startsWith("file /"))
        return "File";
    if (lower.startsWith("edit /"))
        return "Edit";
    if (lower.startsWith("view /"))
        return "View";
    if (lower.startsWith("go /"))
        return "Go";
    if (lower.startsWith("terminal /"))
        return "Terminal";
    if (lower.startsWith("help /"))
        return "Help";
    return "Tools";
}
inline QStringList commandMenuNames() {
    return {"File", "Edit", "Selection", "View",  "Go",       "Code", "Workspace",
            "Run",  "Git",  "Terminal",  "Tools", "Settings", "Help"};
}
