#include "language_servers.hpp"
#include <QApplication>
#include <QTemporaryDir>
#include <QEventLoop>
#include <QElapsedTimer>
#include <iostream>
#ifdef Q_OS_WIN
#include <io.h>
#include <fcntl.h>
#endif

int runMockLanguageServer(const QString &name) {
#ifdef Q_OS_WIN
    _setmode(_fileno(stdin), _O_BINARY); _setmode(_fileno(stdout), _O_BINARY);
#endif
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
        if (id.isUndefined()) continue;
        const auto method = message.value("method").toString();
        QJsonValue result;
        if (method == "initialize") result = QJsonObject{{"capabilities", QJsonObject{{"hoverProvider", true}, {"documentSymbolProvider", true}}}};
        else if (method == "textDocument/hover") result = QJsonObject{{"contents", name}};
        else if (method == "textDocument/documentSymbol") result = QJsonArray{};
        const auto output = QJsonDocument(QJsonObject{{"jsonrpc", "2.0"}, {"id", id}, {"result", result}}).toJson(QJsonDocument::Compact);
        std::cout << "Content-Length: " << output.size() << "\r\n\r\n";
        std::cout.write(output.constData(), output.size()); std::cout.flush();
    }
    return 0;
}
int verifyParallelLanguageServers(QApplication &app) {
    QTemporaryDir folder;
    if (!folder.isValid()) return 81;
    LanguageServers servers(&app);
    QString received;
    servers.hover = [&](quint64, const QJsonValue &value) { received = value.toString(); };
    const auto waitForHover = [&](const QString &expected) {
        QEventLoop loop;
        QTimer poll, deadline; poll.setInterval(20); deadline.setSingleShot(true);
        QObject::connect(&poll, &QTimer::timeout, &loop, [&] { servers.requestHover(0, 0, 1); if (received == expected) loop.quit(); });
        QObject::connect(&deadline, &QTimer::timeout, &loop, &QEventLoop::quit);
        poll.start(); deadline.start(4000); loop.exec(); return received == expected;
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
    if (!waitForHover("html") || servers.runningCount() != 2) return 85;
    servers.stop(); if (servers.runningCount() != 1) return 86;
    servers.stopAll(); if (servers.runningCount()) return 87;
    return 0;
}
