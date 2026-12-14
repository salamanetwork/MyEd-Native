#include "language_servers.hpp"
#include <QApplication>
#include <QTemporaryDir>
#include <QEventLoop>
#include <QElapsedTimer>
#include <iostream>
#include <cstdio>
#ifdef Q_OS_WIN
#include <io.h>
#include <fcntl.h>
#endif

int runMockLanguageServer(const QString &name) {
#ifdef Q_OS_WIN
    _setmode(_fileno(stdin), _O_BINARY); _setmode(_fileno(stdout), _O_BINARY);
#endif
    const auto write = [](const QJsonObject &message) {
        const auto output = QJsonDocument(message).toJson(QJsonDocument::Compact);
        std::cout << "Content-Length: " << output.size() << "\r\n\r\n";
        std::cout.write(output.constData(), output.size()); std::cout.flush();
    };
    std::string line;
    while (std::getline(std::cin, line)) {
        if (line.size() && line.back() == '\r') line.pop_back();
        if (line.rfind("Content-Length:", 0) != 0) continue;
        int size = 0;
        try { size = std::stoi(line.substr(15)); } catch (...) { return 2; }
        if (size < 0 || size > 16 * 1024 * 1024) return 3;
        while (std::getline(std::cin, line) && line != "\r" && !line.empty()) {}
        std::string body(size, '\0'); std::cin.read(body.data(), size);
        const auto message = QJsonDocument::fromJson(QByteArray::fromStdString(body)).object();
        const auto id = message.value("id");
        const auto method = message.value("method").toString();
        if (method.isEmpty()) continue;
        if (id.isUndefined()) {
            if (method == "textDocument/didOpen" || method == "textDocument/didChange") {
                const auto doc = message.value("params").toObject().value("textDocument").toObject();
                const QJsonObject position{{"line", 0}, {"character", 0}};
                write({{"jsonrpc", "2.0"}, {"method", "textDocument/publishDiagnostics"}, {"params", QJsonObject{
                    {"uri", doc.value("uri")}, {"version", doc.value("version")},
                    {"diagnostics", QJsonArray{QJsonObject{{"message", name}, {"range", QJsonObject{{"start", position}, {"end", position}}}}}}}}});
            }
            continue;
        }
        if(method=="initialize" && name=="init-error") {
            write({{"jsonrpc","2.0"},{"id",id},{"error",QJsonObject{{"code",-32603},{"message","Could not find a valid TypeScript installation (mock)"}}}});
            continue;
        }
        if (method == "test/crash") return 9;
        if (method == "test/noReply") continue;
        QJsonValue result;
        if (method == "initialize") {
            QJsonObject caps{{"hoverProvider", true}, {"documentSymbolProvider", true}};
            if (name == "insight") for (const auto &cap : {"inlayHintProvider", "definitionProvider", "codeActionProvider", "callHierarchyProvider", "typeHierarchyProvider", "workspaceSymbolProvider", "documentFormattingProvider", "documentRangeFormattingProvider", "executeCommandProvider"}) caps.insert(cap, true);
            result = QJsonObject{{"capabilities", caps}};
        }
        else if (method == "textDocument/completion") result = QJsonArray{QJsonObject{{"label","healthValue"},{"kind",6}}};
        else if (method == "textDocument/hover") result = QJsonObject{{"contents", name}};
        else if (method == "textDocument/documentSymbol" || name == "insight") result = QJsonArray{};
        write({{"jsonrpc", "2.0"}, {"id", id}, {"result", result}});
        if (name == "insight" && method == "workspace/executeCommand") write({{"jsonrpc", "2.0"}, {"id", "mock-edit"}, {"method", "workspace/applyEdit"}, {"params", QJsonObject{{"edit", QJsonObject{{"changes", QJsonObject{}}}}}}});
    }
    return 0;
}
int verifyParallelLanguageServers(QApplication &app) {
    QTemporaryDir folder;
    if (!folder.isValid()) return 81;
    LanguageServers servers(&app);
    QString received, diagnostic;
    servers.diagnostics = [&](const QJsonArray &items) { diagnostic = items.isEmpty() ? QString() : items.first().toObject().value("message").toString(); };
    servers.hover = [&](quint64, const QJsonValue &value) { received = value.toString(); };
    const auto waitForHover = [&](const QString &expected, int timeoutMs = 4000) {
        QEventLoop loop;
        QTimer poll, deadline; poll.setInterval(20); deadline.setSingleShot(true);
        QObject::connect(&poll, &QTimer::timeout, &loop, [&] { servers.requestHover(0, 0, 1); if (received == expected) loop.quit(); });
        QObject::connect(&deadline, &QTimer::timeout, &loop, &QEventLoop::quit);
        poll.start(); deadline.start(timeoutMs); loop.exec(); return received == expected;
    };
    const auto executable = QCoreApplication::applicationFilePath();
    servers.select("html", folder.path()); servers.start(executable, {"--mock-lsp", "html"}, folder.path());
    servers.update(folder.filePath("a.html"), "html", "<html>");
    if (!waitForHover("html")) return 82;
    const auto htmlPid = servers.activeProcessId();
    servers.select("typescript", folder.path()); servers.start(executable, {"--mock-lsp", "javascript"}, folder.path());
    servers.update(folder.filePath("a.js"), "javascript", "let value = 1;");
    if (!waitForHover("javascript") || servers.runningCount() != 2) return 83;
    if (!servers.select("html", folder.path()) || servers.activeProcessId() != htmlPid) return 84;
    received.clear(); servers.update(folder.filePath("a.html"), "html", "<html>");
    servers.restoreDiagnostics();
    if (diagnostic != "html") return 95;
    if (!waitForHover("html") || servers.runningCount() != 2) return 85;
    servers.stopProfile("html"); if (servers.runningCount() != 1) return 86;
    if (!servers.select("typescript", folder.path())) return 96;
    servers.stop(); if (servers.runningCount()) return 97;
    servers.stopAll(); if (servers.runningCount()) return 87;
#ifdef Q_OS_WIN
    // Standard npm command wrappers must launch the Node script directly.
    if (!QStandardPaths::findExecutable("node", languageServerPaths()).isEmpty()) {
        QFile script(folder.filePath("mock.js"));
        if (!script.open(QIODevice::WriteOnly)) return 98;
        script.write(R"js(let buffer = Buffer.alloc(0);
process.stdin.on('data', chunk => {
 buffer = Buffer.concat([buffer, chunk]);
 for (;;) {
  const at = buffer.indexOf('\r\n\r\n'); if (at < 0) return;
  const match = /Content-Length:\s*(\d+)/i.exec(buffer.subarray(0, at).toString());
  if (!match) process.exit(2);
  const length = Number(match[1]); if (buffer.length < at + 4 + length) return;
  const input = JSON.parse(buffer.subarray(at + 4, at + 4 + length).toString());
  buffer = buffer.subarray(at + 4 + length);
  if (input.id === undefined) continue;
  const result = input.method === 'initialize' ? {capabilities: {hoverProvider: true}} :
    input.method === 'textDocument/hover' ? {contents: 'shim'} : [];
  const output = JSON.stringify({jsonrpc: '2.0', id: input.id, result});
  process.stdout.write('Content-Length: ' + Buffer.byteLength(output) + '\r\n\r\n' + output);
 }
});
)js"); script.close();
        QFile shim(folder.filePath("mock.cmd"));
        if (!shim.open(QIODevice::WriteOnly)) return 99;
        shim.write("@echo off\r\nnode \"%dp0%\\mock.js\" %*\r\n"); shim.close();
        received.clear(); servers.select("npm-shim", folder.path()); servers.start(shim.fileName(), {}, folder.path());
        servers.update(folder.filePath("a.js"), "javascript", "let a = 1;");
        if (!waitForHover("shim", 12000)) { std::fprintf(stderr, "Node shim startup failed: %s\n", servers.descriptions().join("; ").toUtf8().constData()); return 100; }
        servers.stopAll();
        if(!shim.open(QIODevice::WriteOnly|QIODevice::Truncate))return 101;
        shim.write("@echo off\r\nnode \"%~dp0\\mock.js\" %*\r\n");shim.close();
        received.clear();servers.select("npm-classic-shim",folder.path());servers.start(shim.fileName(),{},folder.path());
        servers.update(folder.filePath("b.ts"),"typescript","let b: number = 2;");
        if(!waitForHover("shim",12000))return 102;
        servers.stopAll();
    }
#endif
    return 0;
}
