#pragma once

#include <QObject>
#include <QFile>
#include <QDateTime>
#include <QProcess>
#include <QTimer>
#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QSet>
#include <QRegularExpression>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonDocument>
#include <QUrl>
#include <QCoreApplication>
#include <QStandardPaths>
#include <functional>
#include <QProcessEnvironment>
#ifdef Q_OS_WIN
#include <windows.h>
#endif

inline QStringList languageServerPaths() {
    auto paths = qEnvironmentVariable("PATH").split(QDir::listSeparator(), Qt::SkipEmptyParts);
#ifdef Q_OS_WIN
    for (const auto &key : QStringList{
            R"(HKEY_LOCAL_MACHINE\SYSTEM\CurrentControlSet\Control\Session Manager\Environment)",
            R"(HKEY_CURRENT_USER\Environment)"}) {
        const auto value = QSettings(key, QSettings::NativeFormat).value("Path").toString();
        const auto original = value.toStdWString();
        const DWORD required = ExpandEnvironmentStringsW(original.c_str(), nullptr, 0);
        std::wstring expanded(required, L'\0');
        const DWORD length = required ? ExpandEnvironmentStringsW(original.c_str(), expanded.data(), required) : 0;
        if (length && length <= required)
            paths.append(QString::fromWCharArray(expanded.data(), length - 1).split(';', Qt::SkipEmptyParts));
    }
    for (const auto &variable : {"ProgramFiles", "ProgramW6432", "LOCALAPPDATA", "USERPROFILE", "SystemDrive"}) {
        const auto base = qEnvironmentVariable(variable);
        if (base.isEmpty()) continue;
        const QDir directory(base + (QString(variable) == "SystemDrive" ? "/" : ""));
        for (const auto &suffix : {"LLVM/bin", "Programs/LLVM/bin", "scoop/apps/llvm/current/bin",
                                   "msys64/ucrt64/bin", "msys64/mingw64/bin", "msys64/clang64/bin"})
            paths.append(directory.filePath(suffix));
    }
#endif
    for (const auto &suffix : {"/.local/bin", "/.cargo/bin", "/go/bin"}) paths.append(QDir::homePath() + suffix);
#ifdef Q_OS_WIN
    paths.append(qEnvironmentVariable("APPDATA") + "/npm");
#endif
    for (auto &path : paths) {
        path = path.trimmed();
        if (path.startsWith('"') && path.endsWith('"') && path.size() >= 2) path = path.mid(1, path.size() - 2);
    }
    paths.removeAll(QString());
    paths.removeDuplicates();
    return paths;
}

class OutlineClient : public QObject {
public:
    explicit OutlineClient(QObject *parent) : QObject(parent) {
        connect(&process, &QProcess::readyReadStandardOutput, this, [this] { read(); });
        connect(&process, &QProcess::readyReadStandardError, this, [this] {
            const auto bytes = process.readAllStandardError();
            log("stderr", QString::fromLocal8Bit(bytes));
            serverError = (serverError + bytes).right(2048);
        });
        connect(&process, &QProcess::started, this, [this] {
            send("initialize", {{"processId", qint64(QCoreApplication::applicationPid())},
                {"rootUri", QUrl::fromLocalFile(root).toString()},
                {"workspaceFolders", QJsonArray{QJsonObject{{"uri", QUrl::fromLocalFile(root).toString()},
                    {"name", QFileInfo(root).fileName()}}}},
                {"capabilities", QJsonObject{{"general", QJsonObject{{"positionEncodings", QJsonArray{"utf-16"}}}},
                    {"textDocument", QJsonObject{{"documentSymbol", QJsonObject{{"hierarchicalDocumentSymbolSupport", true}}}}}}}}, 1);
        });
        connect(&process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
            log("process error", process.errorString());
            if (!stopping && error == QProcess::FailedToStart) status(process.errorString() + "\n" + logPath());
        });
        connect(&process, &QProcess::finished, this, [this] {
            ready = false;
            if (!stopping) {
                const auto detail = QString::fromLocal8Bit(serverError).trimmed().section('\n', -1);
                status(detail.isEmpty() ? tr("Language server stopped.") : tr("Language server stopped: %1").arg(detail));
            }
        });
        debounce.setSingleShot(true);
        debounce.setInterval(280);
        connect(&debounce, &QTimer::timeout, this, [this] { synchronize(); });
    }
    ~OutlineClient() override { stop(); }
    void start(const QString &program, const QStringList &arguments, const QString &directory) {
        stop();
        root = directory;
        log("start", program + " " + arguments.join(' '));
        readBuffer.clear();
        serverError.clear();
        requestRevision.clear();
        definitionRevision.clear();
        hoverRevision.clear();
        fallbackDefinition = {};
        completionRevision.clear();
        signatureRevision.clear();
        wantedCompletion = {};
        wantedSignature = {};
        stopping = false;
        process.setWorkingDirectory(directory);
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert("PATH", languageServerPaths().join(QDir::listSeparator()));
        process.setProcessEnvironment(environment);
        QString executable = program;
        QStringList actualArguments = arguments;
#ifdef Q_OS_WIN
        if (program.endsWith(".cmd", Qt::CaseInsensitive) || program.endsWith(".bat", Qt::CaseInsensitive)) {
            QFile shim(program);
            if (shim.open(QIODevice::ReadOnly) && shim.size() < 65536) {
                const auto content = QString::fromLocal8Bit(shim.readAll());
                auto matches = QRegularExpression(R"npm("%dp0%[\\/]([^"\r\n]+)")npm", QRegularExpression::CaseInsensitiveOption).globalMatch(content);
                while (matches.hasNext()) {
                    const auto script = QDir(QFileInfo(program).absolutePath()).filePath(matches.next().captured(1));
                    if (!QFileInfo(script).isFile() || script.endsWith("node.exe", Qt::CaseInsensitive)) continue;
                    auto node = QFileInfo(program).dir().filePath("node.exe");
                    if (!QFileInfo(node).isFile()) node = QStandardPaths::findExecutable("node", languageServerPaths());
                    if (!node.isEmpty()) { executable = node; actualArguments.prepend(QDir::toNativeSeparators(script)); break; }
                }
            }
        }
#endif
        process.start(executable, actualArguments);
    }
    void stop() {
        stopping = true;
        debounce.stop();
        if (process.state() != QProcess::NotRunning) {
            if (ready) {
                send("shutdown", {}, 2);
                process.waitForBytesWritten(100);
                process.waitForFinished(120);
            }
            if (process.state() != QProcess::NotRunning) {
                process.kill();
                process.waitForFinished(500);
            }
        }
        ready = false;
        currentUri.clear();
        openUri.clear();
        symbolCache.clear();
        symbolSources.clear();
        openSources.clear();
        openVersions.clear();
    }
    const QString &documentUri() const { return currentUri; }
    const QString &documentSource() const { return source; }
    qint64 processId() const { return process.processId(); }
    bool running() const { return process.state() != QProcess::NotRunning; }
    void update(const QString &file, const QString &kind, const QString &text) {
        const auto uri = file.isEmpty() ? QString() : QUrl::fromLocalFile(file).toString(QUrl::FullyEncoded);
        if (uri == currentUri && kind == language && text == source) return;
        currentUri = uri;
        language = kind;
        source = text;
        ++revision;
        if (ready) debounce.start();
    }
    bool goToDefinition(int line, int column, bool declaration = false, bool fallback = false) {
        if (!ready || currentUri.isEmpty()) return false;
        if (debounce.isActive()) {
            debounce.stop();
            synchronize();
        }
        if (definitionRevision.size() >= 64) definitionRevision.clear();
        definitionRevision.insert(++requestId, revision);
        if (fallback && !declaration) fallbackDefinition = {requestId, line, column};
        send(declaration ? "textDocument/declaration" : "textDocument/definition", {{"textDocument", QJsonObject{{"uri", currentUri}}},
            {"position", QJsonObject{{"line", line}, {"character", column}}}}, requestId);
        return true;
    }
    bool requestReferences(int line, int column) {
        if (!ready || currentUri.isEmpty()) return false;
        if (debounce.isActive()) synchronize(false);
        referencesId = ++requestId;
        referencesRevision = revision;
        send("textDocument/references", {{"textDocument", QJsonObject{{"uri", currentUri}}},
            {"position", QJsonObject{{"line", line}, {"character", column}}},
            {"context", QJsonObject{{"includeDeclaration", true}}}}, referencesId);
        return true;
    }
    std::function<void(const QJsonArray &)> references = [](const QJsonArray &) {};
    bool requestRename(int line, int column, const QString &name) {
        if (!ready || currentUri.isEmpty()) return false;
        if (debounce.isActive()) synchronize(false);
        renameId = ++requestId;
        renameRevision = revision;
        send("textDocument/rename", {{"textDocument", QJsonObject{{"uri", currentUri}}},
            {"position", QJsonObject{{"line", line}, {"character", column}}}, {"newName", name}}, renameId);
        return true;
    }
    std::function<void(const QJsonObject &)> rename = [](const QJsonObject &) {};
    bool requestHover(int line, int column, quint64 sequence) {
        if (!ready || currentUri.isEmpty()) return false;
        if (debounce.isActive()) synchronize(false);
        if (hoverRevision.size() >= 32) hoverRevision.clear();
        hoverRevision.insert(++requestId, {revision, sequence});
        send("textDocument/hover", {{"textDocument", QJsonObject{{"uri", currentUri}}},
            {"position", QJsonObject{{"line", line}, {"character", column}}}}, requestId);
        return true;
    }
    std::function<void(quint64, const QJsonValue &)> hover = [](quint64, const QJsonValue &) {};
    bool requestCompletions(int line, int column, quint64 sequence) {
        if (!running() || currentUri.isEmpty()) return false;
        if (!ready) {
            wantedCompletion = {line, column, sequence};
            return true;
        }
        if (debounce.isActive()) synchronize(false);
        for (const auto obsolete : completionRevision.keys())
            send("$/cancelRequest", {{"id", obsolete}});
        completionRevision.clear();
        completionRevision.insert(++requestId, {revision, sequence});
        send("textDocument/completion", {{"textDocument", QJsonObject{{"uri", currentUri}}},
            {"position", QJsonObject{{"line", line}, {"character", column}}},
            {"context", QJsonObject{{"triggerKind", 1}}}}, requestId);
        return true;
    }
    bool requestSignature(int line, int column, quint64 sequence) {
        if (!running() || currentUri.isEmpty()) return false;
        if (!ready) { wantedSignature = {line, column, sequence}; return true; }
        if (debounce.isActive()) synchronize(false);
        if (signatureRevision.size() >= 32) signatureRevision.clear();
        signatureRevision.insert(++requestId, {revision, sequence});
        send("textDocument/signatureHelp", {{"textDocument", QJsonObject{{"uri", currentUri}}},
            {"position", QJsonObject{{"line", line}, {"character", column}}}}, requestId);
        return true;
    }
    std::function<void(quint64, const QJsonObject &)> signature = [](quint64, const QJsonObject &) {};
    std::function<void(quint64, const QJsonValue &)> completions = [](quint64, const QJsonValue &) {};
    std::function<void(const QJsonArray &)> diagnostics = [](const QJsonArray &) {};
    std::function<void(const QJsonValue &)> definition = [](const QJsonValue &) {};
    std::function<void(const QJsonArray &)> symbols = [](const QJsonArray &) {};
    std::function<void(const QString &)> status = [](const QString &) {};

    static QString logPath() {
        return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/logs/language-server.log";
    }
    static void log(const QString &event, const QString &detail) {
        const auto path = logPath();
        if (!QDir().mkpath(QFileInfo(path).absolutePath())) return;
        if (QFileInfo(path).size() > 2 * 1024 * 1024) {
            QFile::remove(path + ".previous");
            QFile::rename(path, path + ".previous");
        }
        QFile file(path);
        if (file.open(QIODevice::WriteOnly | QIODevice::Append))
            file.write((QDateTime::currentDateTimeUtc().toString(Qt::ISODate) + " [" + event + "] " +
                detail.left(32768) + "\n").toUtf8());
    }

private:
    QProcess process;
    QTimer debounce;
    QByteArray readBuffer, serverError;
    QString root, currentUri, openUri, language, source;
    bool ready = false, stopping = false;
    int referencesId = -1, referencesRevision = -1;
    int renameId = -1, renameRevision = -1;
    int version = 0, requestId = 10, revision = 0;
    struct Navigation { int id = 0, line = 0, column = 0; };
    Navigation fallbackDefinition;
    QHash<int, QPair<int, quint64>> hoverRevision;
    QHash<int, int> requestRevision, definitionRevision;
    QHash<int, QPair<int, quint64>> completionRevision;
    QHash<int, QPair<int, quint64>> signatureRevision;
    struct QueuedCompletion { int line = 0, column = 0; quint64 sequence = 0; };
    QueuedCompletion wantedCompletion, wantedSignature;

    void send(const QString &method, const QJsonObject &params, int id = 0) {
        QJsonObject message{{"jsonrpc", "2.0"}, {"method", method}};
        if (method != "shutdown" && method != "exit") message.insert("params", params);
        if (id) message.insert("id", id);
        write(message);
    }
    void write(const QJsonObject &message) {
        const auto packet = QJsonDocument(message).toJson(QJsonDocument::Compact);
        process.write("Content-Length: " + QByteArray::number(packet.size()) + "\r\n\r\n" + packet);
    }
    int syncedRevision = -1;
    QHash<QString, QString> openSources;
    QHash<QString, int> openVersions;
    QHash<QString, QJsonArray> symbolCache;
    QHash<QString, QString> symbolSources;
    void synchronize(bool withSymbols = true) {
        openUri = currentUri;
        if (!openUri.isEmpty()) {
            version = openVersions.value(openUri);
            if (!openSources.contains(openUri)) {
                send("textDocument/didOpen", {{"textDocument",
                    QJsonObject{{"uri", openUri}, {"languageId", language}, {"version", ++version}, {"text", source}}}});
            } else if (openSources.value(openUri) != source) {
                send("textDocument/didChange", {{"textDocument", QJsonObject{{"uri", openUri}, {"version", ++version}}},
                    {"contentChanges", QJsonArray{QJsonObject{{"text", source}}}}});
            }
            openSources.insert(openUri, source);
            openVersions.insert(openUri, version);
        }
        syncedRevision = revision;
        if (openUri.isEmpty() || !withSymbols) return;
        if (symbolCache.contains(openUri) && symbolSources.value(openUri) == source) {
            symbols(symbolCache.value(openUri));
            return;
        }
        for (const auto id : requestRevision.keys()) send("$/cancelRequest", {{"id", id}});
        requestRevision.clear();
        requestRevision.insert(++requestId, revision);
        send("textDocument/documentSymbol", {{"textDocument", QJsonObject{{"uri", openUri}}}}, requestId);
    }
    void read() {
        readBuffer += process.readAllStandardOutput();
        while (!readBuffer.isEmpty()) {
            const auto delimiter = readBuffer.indexOf("\r\n\r\n");
            if (delimiter < 0) {
                if (readBuffer.size() > 8192) { process.kill(); readBuffer.clear(); }
                return;
            }
            qsizetype size = -1;
            for (const auto &line : readBuffer.left(delimiter).split('\n')) {
                if (line.toLower().startsWith("content-length:")) {
                    bool valid;
                    size = line.mid(15).trimmed().toLongLong(&valid);
                    if (!valid) size = -1;
                }
            }
            if (size < 0 || size > 16 * 1024 * 1024) { process.kill(); readBuffer.clear(); return; }
            const auto start = delimiter + 4;
            if (readBuffer.size() - start < size) return;
            const auto result = QJsonDocument::fromJson(readBuffer.mid(start, size)).object();
            readBuffer.remove(0, start + size);
            receive(result);
        }
    }
    void receive(const QJsonObject &response) {
        const auto id = response.value("id");
        const auto method = response.value("method").toString();
        if (!method.isEmpty() && !id.isUndefined()) {
            QJsonObject reply{{"jsonrpc", "2.0"}, {"id", id}};
            if (method == "workspace/configuration") {
                QJsonArray config;
                const auto items = response.value("params").toObject().value("items").toArray();
                for (const auto &item : items) {
                    const auto section = item.toObject().value("section").toString();
                    const auto configured = QSettings().value("lsp/configuration/" + section);
                    const bool web = section.startsWith("html") || section.startsWith("css") || section.startsWith("javascript") || section.startsWith("typescript");
                    config.append(configured.isValid() ? QJsonValue::fromVariant(configured) : web ? QJsonValue(QJsonObject{}) : QJsonValue(QJsonValue::Null));
                }
                reply.insert("result", config);
            } else if (method == "workspace/workspaceFolders") {
                reply.insert("result", QJsonArray{QJsonObject{{"uri", QUrl::fromLocalFile(root).toString()},
                    {"name", QFileInfo(root).fileName()}}});
            } else reply.insert("error", QJsonObject{{"code", -32601}, {"message", "Unsupported client request"}});
            write(reply);
            return;
        }
        if (!method.isEmpty()) {
            if (method == "textDocument/publishDiagnostics") {
                const auto params = response.value("params").toObject();
                const auto reported = QUrl(params.value("uri").toString());
                const auto reportedVersion = params.value("version");
                if (reported.isLocalFile() && reported == QUrl(currentUri) && openUri == currentUri
                    && (!reportedVersion.isDouble() || reportedVersion.toInt() == version))
                    diagnostics(params.value("diagnostics").toArray());
            }
            return;
        }
        if (id.toInt() == 1) {
            if (response.contains("error")) { log("initialize error", QString::fromUtf8(QJsonDocument(response.value("error").toObject()).toJson())); status(tr("Language server initialization failed. Log: %1").arg(logPath())); return; }
            log("initialize", "Language server ready");
            ready = true;
            send("initialized", {});
            status(tr("Language server ready"));
            synchronize();
            const auto queued = wantedCompletion;
            wantedCompletion = {};
            if (queued.sequence) requestCompletions(queued.line, queued.column, queued.sequence);
            const auto call = wantedSignature;
            wantedSignature = {};
            if (call.sequence) requestSignature(call.line, call.column, call.sequence);
        } else if (id.isDouble() && id.toInt() == referencesId) {
            referencesId = -1;
            if (referencesRevision == revision) references(response.value("result").toArray());
        } else if (id.isDouble() && id.toInt() == renameId) {
            renameId = -1;
            if (renameRevision == revision) rename(response);
        } else if (hoverRevision.contains(id.toInt())) {
            const auto query = hoverRevision.take(id.toInt());
            if (query.first == revision) hover(query.second, response.value("result").toObject().value("contents"));
        } else if (signatureRevision.contains(id.toInt())) {
            const auto query = signatureRevision.take(id.toInt());
            if (query.first == revision) signature(query.second, response.value("result").toObject());
        } else if (completionRevision.contains(id.toInt())) {
            const auto query = completionRevision.take(id.toInt());
            if (query.first == revision && !response.contains("error")) completions(query.second, response.value("result"));
        } else if (id.toInt() == 2 && stopping) {
            send("exit", {});
        } else if (definitionRevision.contains(id.toInt())) {
            if (definitionRevision.take(id.toInt()) != revision) return;
            const auto result = response.value("result");
            if (fallbackDefinition.id == id.toInt() && (result.isNull() || result.isUndefined() ||
                (result.isArray() && result.toArray().isEmpty()))) {
                const auto target = fallbackDefinition;
                fallbackDefinition = {};
                goToDefinition(target.line, target.column, true);
            } else definition(result);
        } else if (requestRevision.contains(id.toInt()) && requestRevision.take(id.toInt()) == revision) {
            if (response.contains("error")) status(tr("The language server could not return document symbols."));
            else {
                const auto entries = response.value("result").toArray();
                symbolCache.insert(currentUri, entries);
                symbolSources.insert(currentUri, source);
                symbols(entries);
            }
        }
    }
};
