#pragma once

#include "uri_mapping.hpp"
#include "typescript_runtime.hpp"
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QSet>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>
#include <functional>
#ifdef Q_OS_WIN
#include <windows.h>
#endif

inline QStringList languageServerPaths() {
    auto paths = qEnvironmentVariable("PATH").split(QDir::listSeparator(), Qt::SkipEmptyParts);
#ifdef Q_OS_WIN
    for (const auto &key :
         QStringList{R"(HKEY_LOCAL_MACHINE\SYSTEM\CurrentControlSet\Control\Session Manager\Environment)",
                     R"(HKEY_CURRENT_USER\Environment)"}) {
        const auto value = QSettings(key, QSettings::NativeFormat).value("Path").toString();
        const auto original = value.toStdWString();
        const DWORD required = ExpandEnvironmentStringsW(original.c_str(), nullptr, 0);
        std::wstring expanded(required, L'\0');
        const DWORD length =
            required ? ExpandEnvironmentStringsW(original.c_str(), expanded.data(), required) : 0;
        if (length && length <= required)
            paths.append(QString::fromWCharArray(expanded.data(), length - 1).split(';', Qt::SkipEmptyParts));
    }
    for (const auto &variable :
         {"ProgramFiles", "ProgramW6432", "LOCALAPPDATA", "USERPROFILE", "SystemDrive"}) {
        const auto base = qEnvironmentVariable(variable);
        if (base.isEmpty())
            continue;
        const QDir directory(base + (QString(variable) == "SystemDrive" ? "/" : ""));
        for (const auto &suffix : {"LLVM/bin", "Programs/LLVM/bin", "scoop/apps/llvm/current/bin",
                                   "msys64/ucrt64/bin", "msys64/mingw64/bin", "msys64/clang64/bin"})
            paths.append(directory.filePath(suffix));
    }
#endif
    for (const auto &suffix : {"/.local/bin", "/.cargo/bin", "/go/bin"})
        paths.append(QDir::homePath() + suffix);
#ifdef Q_OS_WIN
    paths.append(qEnvironmentVariable("APPDATA") + "/npm");
#endif
    for (auto &path : paths) {
        path = path.trimmed();
        if (path.startsWith('"') && path.endsWith('"') && path.size() >= 2)
            path = path.mid(1, path.size() - 2);
    }
    paths.removeAll(QString());
    paths.removeDuplicates();
    return paths;
}

class OutlineClient : public QObject {
  public:
    explicit OutlineClient(QObject *parent) : QObject(parent) {
        requestClock.start();
        connect(&process, &QProcess::readyReadStandardOutput, this, [this] {
            read();
        });
        connect(&process, &QProcess::readyReadStandardError, this, [this] {
            const auto bytes = process.readAllStandardError();
            log("stderr", QString::fromLocal8Bit(bytes));
            serverError = (serverError + bytes).right(2048);
        });
        connect(&process, &QProcess::started, this, [this] {
            initializeClock.start();
            initializeTimeout.start(
                qBound(1000, QSettings().value("lsp/initializeTimeoutMs", 15000).toInt(), 60000));
            const QJsonObject textCapabilities{
                {"documentSymbol", QJsonObject{{"hierarchicalDocumentSymbolSupport", true}}},
                {"codeAction",
                 QJsonObject{{"codeActionLiteralSupport",
                              QJsonObject{{"codeActionKind",
                                           QJsonObject{{"valueSet", QJsonArray{"quickfix", "refactor.extract",
                                                                               "source.organizeImports",
                                                                               "source.fixAll"}}}}}},
                             {"resolveSupport", QJsonObject{{"properties", QJsonArray{"edit", "command"}}}}}},
                {"inlayHint", QJsonObject{}}};
            send("initialize",
                 {{"processId", mappingRemote.isEmpty()
                                    ? QJsonValue(qint64(QCoreApplication::applicationPid()))
                                    : QJsonValue(QJsonValue::Null)},
                  {"rootUri", QUrl::fromLocalFile(root).toString()},
                  {"workspaceFolders", QJsonArray{QJsonObject{{"uri", QUrl::fromLocalFile(root).toString()},
                                                              {"name", QFileInfo(root).fileName()}}}},
                  {"initializationOptions", initializationOptions},
                  {"capabilities",
                   QJsonObject{
                       {"general", QJsonObject{{"positionEncodings", QJsonArray{"utf-16"}}}},
                       {"window", QJsonObject{{"workDoneProgress", true}}},
                       {"workspace", QJsonObject{{"workspaceEdit", QJsonObject{{"documentChanges", true}}}}},
                       {"textDocument", textCapabilities}}}},
                 1);
        });
        connect(&process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
            log(stopping ? "process stop" : "process error", process.errorString());
            if (!stopping && error == QProcess::FailedToStart) {
                lastState = process.errorString();
                status(lastState + "\n" + logPath());
                scheduleRecovery(false);
            }
        });
        connect(&process, &QProcess::finished, this, [this] {
            initializeTimeout.stop();
            cancelGeneric("Language server stopped.");
            ready = false;
            if (!stopping) {
                const auto detail = QString::fromLocal8Bit(serverError).trimmed().section('\n', -1);
                status(detail.isEmpty() ? tr("Language server stopped.")
                                        : tr("Language server stopped: %1").arg(detail));
                lastState = detail.isEmpty() ? "Stopped unexpectedly" : detail;
                scheduleRecovery(false);
            }
        });
        initializeTimeout.setSingleShot(true);
        connect(&initializeTimeout, &QTimer::timeout, this, [this] {
            lastState = "Initialization timed out";
            log("timeout", lastState);
            status(lastState);
            process.kill();
        });
        requestWatchdog.setInterval(1000);
        connect(&requestWatchdog, &QTimer::timeout, this, [this] {
            const auto now = requestClock.elapsed();
            const auto timeoutMs =
                qBound(1000, QSettings().value("lsp/requestTimeoutMs", 15000).toInt(), 60000);
            for (int id : generic.keys())
                if (generic.contains(id) && now - generic.value(id).started > timeoutMs) {
                    auto query = generic.take(id);
                    ++timeoutCount;
                    if (!query.documentBound || (query.uri == currentUri && query.revision == revision))
                        ++consecutiveTimeouts;
                    measured.remove(id);
                    send("$/cancelRequest", {{"id", id}});
                    query.callback(
                        {{"error", QJsonObject{{"message", "Language server request timed out."}}}});
                }
            for (int id : measured.keys())
                if (now - measured.value(id).started > timeoutMs && id != 1) {
                    const bool relevant =
                        (completionRevision.contains(id) && completionRevision.value(id).first == revision) ||
                        (hoverRevision.contains(id) && hoverRevision.value(id).first == revision) ||
                        (signatureRevision.contains(id) && signatureRevision.value(id).first == revision) ||
                        (requestRevision.contains(id) && requestRevision.value(id) == revision) ||
                        (definitionRevision.contains(id) && definitionRevision.value(id) == revision) ||
                        (referencesId == id && referencesRevision == revision) ||
                        (renameId == id && renameRevision == revision);
                    ++timeoutCount;
                    if (relevant)
                        ++consecutiveTimeouts;
                    measured.remove(id);
                    completionRevision.remove(id);
                    hoverRevision.remove(id);
                    signatureRevision.remove(id);
                    requestRevision.remove(id);
                    definitionRevision.remove(id);
                    if (referencesId == id)
                        referencesId = -1;
                    if (renameId == id)
                        renameId = -1;
                    send("$/cancelRequest", {{"id", id}});
                }
            const int threshold = qBound(0, QSettings().value("lsp/restartAfterTimeouts", 0).toInt(), 10);
            if (ready && threshold > 0 && consecutiveTimeouts >= threshold)
                scheduleRecovery(true);
        });
        requestWatchdog.start();
        debounce.setSingleShot(true);
        debounce.setInterval(280);
        connect(&debounce, &QTimer::timeout, this, [this] {
            synchronize();
        });
    }
    ~OutlineClient() override {
        generic.clear();
        stop();
    }
    void start(const QString &program, const QStringList &arguments, const QString &directory) {
        stop();
        lastProgram = program;
        lastArguments = arguments;
        lastState = "Starting";
        consecutiveTimeouts = 0;
        capabilities = {};
        root = directory;
        initializationOptions = {};
        if (profileKey == "typescript" && mappingRemote.isEmpty()) {
            const auto configured=QSettings().value("lsp/typescript/runtimePath").toString();
            const auto runtime=findTypeScriptRuntime(directory,program,languageServerPaths(),configured);
            if(!runtime.isEmpty()) {
                initializationOptions.insert("tsserver",QJsonObject{{configured.trimmed().isEmpty()?"fallbackPath":"path",runtime}});
                log("typescript runtime",runtime);
            } else log("typescript runtime", configured.isEmpty()
                ? "No local/global tsserver.js detected. Install TypeScript in the same Node environment or configure its path."
                : "Configured tsserver.js path is missing or unreadable: "+configured);
        }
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
                auto matches = QRegularExpression(R"npm("%(?:dp0%|~dp0)[\\/]([^"\r\n]+)")npm",
                                                  QRegularExpression::CaseInsensitiveOption)
                                   .globalMatch(content);
                while (matches.hasNext()) {
                    const auto script =
                        QDir(QFileInfo(program).absolutePath()).filePath(matches.next().captured(1));
                    if (!QFileInfo(script).isFile() || script.endsWith("node.exe", Qt::CaseInsensitive))
                        continue;
                    auto node = QFileInfo(program).dir().filePath("node.exe");
                    if (!QFileInfo(node).isFile())
                        node = QStandardPaths::findExecutable("node", languageServerPaths());
                    if (!node.isEmpty()) {
                        executable = node;
                        actualArguments.prepend(QDir::toNativeSeparators(script));
                        break;
                    }
                }
            }
        }
#endif
        log("launch", executable + " " + actualArguments.join(' '));
        process.start(executable, actualArguments);
    }
    void stop() {
        stopping = true;
        ++restartGeneration;
        retryScheduled = false;
        retryReason.clear();
        initializeTimeout.stop();
        generic.clear();
        measured.clear();
        lastState = "Stopped";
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
        measured.clear();
        ready = false;
        currentUri.clear();
        openUri.clear();
        symbolCache.clear();
        symbolSources.clear();
        openSources.clear();
        openVersions.clear();
    }
    bool initialized() const {
        return ready;
    }
    bool matchesVersion(const QString &uri, int version) const {
        return openVersions.contains(uri) && openVersions.value(uri) == version;
    }
    bool supports(const QString &capability) const {
        const auto v = capabilities.value(capability);
        return v.isObject() || v.toBool();
    }
    const QJsonObject &serverCapabilities() const {
        return capabilities;
    }
    void setPathMapping(const QString &local, const QString &remote) {
        mappingLocal = local;
        mappingRemote = remote;
    }
    void resetRetryBudget() {
        restartAttempts = 0;
    }
    void cancelInteractiveRequests() {
        for (const auto id : completionRevision.keys()) {
            send("$/cancelRequest", {{"id", id}});
            measured.remove(id);
            ++canceledCompletions;
        }
        completionRevision.clear();
        wantedCompletion = {};
    }
    QJsonObject health() const {
        return {{"profile", profileKey},
                {"state", lastState},
                {"pid", double(processId())},
                {"ready", ready},
                {"pending", measured.size()},
                {"retries", restartAttempts},
                {"timeouts", timeoutCount},
                {"canceledCompletions", canceledCompletions},
                {"samples", responseSamples},
                {"capabilities", capabilities},
                {"restartPending", retryScheduled},
                {"recoveryReason", retryReason},
                {"consecutiveTimeouts", consecutiveTimeouts}};
    }
    QJsonObject initializationOptions;
    QString profileKey;
    QString lastState = "Not started";
    QString progressText;
    QHash<QString, QJsonValue> progressTokens;
    qint64 lastLatency = -1, initializationMs = -1;
    void cancelProgress() {
        for (const auto &token : progressTokens)
            send("window/workDoneProgress/cancel", {{"token", token}});
    }
    void restart() {
        const auto file = QUrl(currentUri).toLocalFile(), kind = language, text = source;
        const auto program = lastProgram, directory = root;
        const auto args = lastArguments;
        cancelGeneric("Language server is restarting.");
        start(program, args, directory);
        update(file, kind, text);
    }
    int request(const QString &method, const QJsonObject &params, const QString &capability,
                std::function<void(const QJsonObject &)> callback, bool documentBound = true) {
        if (!ready || (!capability.isEmpty() && !supports(capability))) {
            callback({{"error",
                       QJsonObject{{"message", ready ? "The language server does not support this operation."
                                                     : "Language server is not ready."}}}});
            return 0;
        }
        if (generic.size() >= 32) {
            callback({{"error", QJsonObject{{"message", "Too many pending language requests."}}}});
            return 0;
        }
        if (debounce.isActive()) {
            debounce.stop();
            synchronize(false);
        }
        const int id = ++requestId;
        generic.insert(id,
                       {currentUri, revision, requestClock.elapsed(), documentBound, std::move(callback)});
        send(method, params, id);
        return id;
    }
    void cancelRequest(int id) {
        if (generic.contains(id)) {
            auto q = generic.take(id);
            measured.remove(id);
            send("$/cancelRequest", {{"id", id}});
            q.callback({{"error", QJsonObject{{"message", "Request canceled."}}}});
        }
    }
    const QString &documentUri() const {
        return currentUri;
    }
    const QString &documentSource() const {
        return source;
    }
    qint64 processId() const {
        return process.processId();
    }
    bool running() const {
        return process.state() != QProcess::NotRunning;
    }
    void update(const QString &file, const QString &kind, const QString &text) {
        const auto uri = file.isEmpty() ? QString() : QUrl::fromLocalFile(file).toString(QUrl::FullyEncoded);
        if (uri == currentUri && kind == language && text == source)
            return;
        currentUri = uri;
        language = kind;
        source = text;
        ++revision;
        if (ready)
            debounce.start();
    }
    bool goToDefinition(int line, int column, bool declaration = false, bool fallback = false) {
        if (!ready || currentUri.isEmpty())
            return false;
        if (debounce.isActive()) {
            debounce.stop();
            synchronize();
        }
        if (!supports(declaration ? "declarationProvider" : "definitionProvider")) return false;
        if (definitionRevision.size() >= 64)
            cancelTracked(definitionRevision);
        definitionRevision.insert(++requestId, revision);
        if (fallback && !declaration)
            fallbackDefinition = {requestId, line, column};
        send(declaration ? "textDocument/declaration" : "textDocument/definition",
             {{"textDocument", QJsonObject{{"uri", currentUri}}},
              {"position", QJsonObject{{"line", line}, {"character", column}}}},
             requestId);
        return true;
    }
    bool requestReferences(int line, int column) {
        if (!ready || currentUri.isEmpty())
            return false;
        if (debounce.isActive())
            synchronize(false);
        referencesId = ++requestId;
        referencesRevision = revision;
        send("textDocument/references",
             {{"textDocument", QJsonObject{{"uri", currentUri}}},
              {"position", QJsonObject{{"line", line}, {"character", column}}},
              {"context", QJsonObject{{"includeDeclaration", true}}}},
             referencesId);
        return true;
    }
    std::function<void(const QJsonObject &, std::function<void(bool)>)> applyEdit;
    std::function<void(const QJsonArray &)> references = [](const QJsonArray &) {};
    bool requestRename(int line, int column, const QString &name) {
        if (!ready || currentUri.isEmpty())
            return false;
        if (debounce.isActive())
            synchronize(false);
        renameId = ++requestId;
        renameRevision = revision;
        send("textDocument/rename",
             {{"textDocument", QJsonObject{{"uri", currentUri}}},
              {"position", QJsonObject{{"line", line}, {"character", column}}},
              {"newName", name}},
             renameId);
        return true;
    }
    std::function<void(const QJsonObject &)> rename = [](const QJsonObject &) {};
    bool requestHover(int line, int column, quint64 sequence) {
        if (!ready || currentUri.isEmpty())
            return false;
        if (debounce.isActive())
            synchronize(false);
        if (hoverRevision.size() >= 32)
            cancelTracked(hoverRevision);
        hoverRevision.insert(++requestId, {revision, sequence});
        send("textDocument/hover",
             {{"textDocument", QJsonObject{{"uri", currentUri}}},
              {"position", QJsonObject{{"line", line}, {"character", column}}}},
             requestId);
        return true;
    }
    std::function<void(quint64, const QJsonValue &)> hover = [](quint64, const QJsonValue &) {};
    bool requestCompletions(int line, int column, quint64 sequence) {
        if (!running() || currentUri.isEmpty())
            return false;
        if (!ready) {
            wantedCompletion = {line, column, sequence};
            return true;
        }
        if (debounce.isActive())
            synchronize(false);
        for (const auto obsolete : completionRevision.keys()) {
            ++canceledCompletions;
            measured.remove(obsolete);
            send("$/cancelRequest", {{"id", obsolete}});
        }
        completionRevision.clear();
        completionRevision.insert(++requestId, {revision, sequence});
        send("textDocument/completion",
             {{"textDocument", QJsonObject{{"uri", currentUri}}},
              {"position", QJsonObject{{"line", line}, {"character", column}}},
              {"context", QJsonObject{{"triggerKind", 1}}}},
             requestId);
        return true;
    }
    bool requestSignature(int line, int column, quint64 sequence) {
        if (!running() || currentUri.isEmpty())
            return false;
        if (!ready) {
            wantedSignature = {line, column, sequence};
            return true;
        }
        if (debounce.isActive())
            synchronize(false);
        if (signatureRevision.size() >= 32)
            cancelTracked(signatureRevision);
        signatureRevision.insert(++requestId, {revision, sequence});
        send("textDocument/signatureHelp",
             {{"textDocument", QJsonObject{{"uri", currentUri}}},
              {"position", QJsonObject{{"line", line}, {"character", column}}}},
             requestId);
        return true;
    }
    std::function<void(quint64, const QJsonObject &)> signature = [](quint64, const QJsonObject &) {};
    std::function<void(quint64, const QJsonValue &)> completions = [](quint64, const QJsonValue &) {};
    std::function<void(const QJsonArray &)> diagnostics = [](const QJsonArray &) {};
    std::function<void(const QJsonValue &)> definition = [](const QJsonValue &) {};
    std::function<void(const QJsonArray &)> symbols = [](const QJsonArray &) {};
    std::function<void(const QString &)> status = [](const QString &) {};

    static QString logPath() {
        return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) +
               "/logs/language-server.log";
    }
    static void log(const QString &event, const QString &detail) {
        const auto path = logPath();
        if (!QDir().mkpath(QFileInfo(path).absolutePath()))
            return;
        if (QFileInfo(path).size() > 2 * 1024 * 1024) {
            QFile::remove(path + ".previous");
            QFile::rename(path, path + ".previous");
        }
        QFile file(path);
        if (file.open(QIODevice::WriteOnly | QIODevice::Append))
            file.write((QDateTime::currentDateTimeUtc().toString(Qt::ISODate) + " [" + event + "] " +
                        detail.left(32768) + "\n")
                           .toUtf8());
    }

  private:
    QProcess process;
    QTimer debounce, initializeTimeout, requestWatchdog;
    QElapsedTimer initializeClock;
    QString mappingLocal, mappingRemote;
    QString lastProgram;
    QStringList lastArguments;
    int restartAttempts = 0, restartGeneration = 0;
    QJsonObject capabilities;
    struct Query {
        QString uri;
        int revision;
        qint64 started;
        bool documentBound;
        std::function<void(const QJsonObject &)> callback;
    };
    QHash<int, Query> generic;
    QElapsedTimer requestClock;
    bool retryScheduled = false;
    QString retryReason;
    int consecutiveTimeouts = 0;
    void scheduleRecovery(bool stalled) {
        QSettings settings;
        if (stopping || retryScheduled || !settings.value("lsp/autoRestart", false).toBool() ||
            restartAttempts >= qBound(0, settings.value("lsp/restartLimit", 2).toInt(), 5))
            return;
        ++restartAttempts;
        retryScheduled = true;
        retryReason = stalled ? "Repeated request timeouts" : "Server stopped or failed to start";
        const auto token = ++restartGeneration;
        QTimer::singleShot(1000 * restartAttempts, this, [this, token, stalled] {
            if (token != restartGeneration || stopping)
                return;
            retryScheduled = false;
            retryReason.clear();
            const int threshold = qBound(0, QSettings().value("lsp/restartAfterTimeouts", 0).toInt(), 10);
            if (!QSettings().value("lsp/autoRestart", false).toBool() ||
                restartAttempts > qBound(0, QSettings().value("lsp/restartLimit", 2).toInt(), 5) ||
                (stalled && running() && (threshold == 0 || consecutiveTimeouts < threshold)))
                return;
            restart();
        });
    }
    template <typename Map> void cancelTracked(Map &queries) {
        for (const auto id : queries.keys()) {
            measured.remove(id);
            send("$/cancelRequest", {{"id", id}});
        }
        queries.clear();
    }
    struct Measurement {
        QString method;
        qint64 started;
    };
    QHash<int, Measurement> measured;
    QJsonArray responseSamples;
    int timeoutCount = 0, canceledCompletions = 0;
    void cancelGeneric(const QString &message) {
        const auto queries = generic;
        generic.clear();
        measured.clear();
        for (const auto &q : queries)
            q.callback({{"error", QJsonObject{{"message", message}}}});
    }
    QByteArray readBuffer, serverError;
    QString root, currentUri, openUri, language, source;
    bool ready = false, stopping = false;
    int referencesId = -1, referencesRevision = -1;
    int renameId = -1, renameRevision = -1;
    int version = 0, requestId = 10, revision = 0;
    struct Navigation {
        int id = 0, line = 0, column = 0;
    };
    Navigation fallbackDefinition;
    QHash<int, QPair<int, quint64>> hoverRevision;
    QHash<int, int> requestRevision, definitionRevision;
    QHash<int, QPair<int, quint64>> completionRevision;
    QHash<int, QPair<int, quint64>> signatureRevision;
    struct QueuedCompletion {
        int line = 0, column = 0;
        quint64 sequence = 0;
    };
    QueuedCompletion wantedCompletion, wantedSignature;

    void send(const QString &method, const QJsonObject &params, int id = 0) {
        QJsonObject message{{"jsonrpc", "2.0"}, {"method", method}};
        if (method != "shutdown" && method != "exit")
            message.insert("params", params);
        if (id) {
            message.insert("id", id);
            measured.insert(id, {method, requestClock.elapsed()});
            if (measured.size() > 256)
                measured.erase(measured.begin());
        }
        write(message);
    }
    void write(const QJsonObject &message) {
        const auto packet =
            QJsonDocument(UriMapping::translate(message, mappingLocal, mappingRemote).toObject())
                .toJson(QJsonDocument::Compact);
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
                send("textDocument/didOpen", {{"textDocument", QJsonObject{{"uri", openUri},
                                                                           {"languageId", language},
                                                                           {"version", ++version},
                                                                           {"text", source}}}});
            } else if (openSources.value(openUri) != source) {
                send("textDocument/didChange",
                     {{"textDocument", QJsonObject{{"uri", openUri}, {"version", ++version}}},
                      {"contentChanges", QJsonArray{QJsonObject{{"text", source}}}}});
            }
            openSources.insert(openUri, source);
            openVersions.insert(openUri, version);
        }
        syncedRevision = revision;
        if (openUri.isEmpty() || !withSymbols ||
            !QSettings().value("lsp/features/" + profileKey + "/symbols", true).toBool())
            return;
        if (symbolCache.contains(openUri) && symbolSources.value(openUri) == source) {
            symbols(symbolCache.value(openUri));
            return;
        }
        cancelTracked(requestRevision);
        requestRevision.insert(++requestId, revision);
        send("textDocument/documentSymbol", {{"textDocument", QJsonObject{{"uri", openUri}}}}, requestId);
    }
    void read() {
        readBuffer += process.readAllStandardOutput();
        while (!readBuffer.isEmpty()) {
            const auto delimiter = readBuffer.indexOf("\r\n\r\n");
            if (delimiter < 0) {
                if (readBuffer.size() > 8192) {
                    process.kill();
                    readBuffer.clear();
                }
                return;
            }
            qsizetype size = -1;
            for (const auto &line : readBuffer.left(delimiter).split('\n')) {
                if (line.toLower().startsWith("content-length:")) {
                    bool valid;
                    size = line.mid(15).trimmed().toLongLong(&valid);
                    if (!valid)
                        size = -1;
                }
            }
            if (size < 0 || size > 16 * 1024 * 1024) {
                process.kill();
                readBuffer.clear();
                return;
            }
            const auto start = delimiter + 4;
            if (readBuffer.size() - start < size)
                return;
            const auto result =
                UriMapping::translate(QJsonDocument::fromJson(readBuffer.mid(start, size)).object(),
                                      mappingRemote, mappingLocal)
                    .toObject();
            readBuffer.remove(0, start + size);
            receive(result);
        }
    }
    void receive(const QJsonObject &response) {
        const auto id = response.value("id");
        const auto method = response.value("method").toString();
        if (method.isEmpty() && id.isDouble() && measured.contains(id.toInt())) {
            const auto m = measured.take(id.toInt());
            lastLatency = requestClock.elapsed() - m.started;
            consecutiveTimeouts = 0;
            if (QSettings().value("lsp/metrics", true).toBool()) {
                responseSamples.append(QJsonObject{{"method", m.method},
                                                   {"ms", double(lastLatency)},
                                                   {"error", response.contains("error")}});
                while (responseSamples.size() > 200)
                    responseSamples.removeAt(0);
            }
        }
        if (method.isEmpty() && id.isDouble() && generic.contains(id.toInt())) {
            auto query = generic.take(id.toInt());
            if (!query.documentBound || (query.uri == currentUri && query.revision == revision))
                query.callback(response);
            else
                query.callback(
                    {{"error", QJsonObject{{"message", "Document changed while the request was running."}}}});
            return;
        }
        if (!method.isEmpty() && !id.isUndefined()) {
            QJsonObject reply{{"jsonrpc", "2.0"}, {"id", id}};
            if (method == "workspace/applyEdit" && applyEdit) {
                const QPointer<OutlineClient> guard(this);
                applyEdit(
                    response.value("params").toObject().value("edit").toObject(), [guard, id](bool accepted) {
                        if (guard && guard->running())
                            guard->write(
                                {{"jsonrpc", "2.0"},
                                 {"id", id},
                                 {"result",
                                  QJsonObject{
                                      {"applied", accepted},
                                      {"failureReason",
                                       accepted ? "" : "User canceled or edits could not be validated."}}}});
                    });
                return;
            }
            if (method == "workspace/configuration") {
                QJsonArray config;
                const auto items = response.value("params").toObject().value("items").toArray();
                for (const auto &item : items) {
                    const auto section = item.toObject().value("section").toString();
                    const auto configured = QSettings().value("lsp/configuration/" + section);
                    const bool web = section.startsWith("html") || section.startsWith("css") ||
                                     section.startsWith("javascript") || section.startsWith("typescript");
                    config.append(configured.isValid() ? QJsonValue::fromVariant(configured)
                                  : web                ? QJsonValue(QJsonObject{})
                                                       : QJsonValue(QJsonValue::Null));
                }
                reply.insert("result", config);
            } else if (method == "window/workDoneProgress/create") {
                reply.insert("result", QJsonValue(QJsonValue::Null));
            } else if (method == "workspace/workspaceFolders") {
                reply.insert("result", QJsonArray{QJsonObject{{"uri", QUrl::fromLocalFile(root).toString()},
                                                              {"name", QFileInfo(root).fileName()}}});
            } else
                reply.insert("error",
                             QJsonObject{{"code", -32601}, {"message", "Unsupported client request"}});
            write(reply);
            return;
        }
        if (!method.isEmpty()) {
            if (method == "$/progress") {
                const auto params = response.value("params").toObject(),
                           value = params.value("value").toObject();
                const auto token = params.value("token");
                const auto key =
                    QString::fromUtf8(QJsonDocument(QJsonArray{token}).toJson(QJsonDocument::Compact));
                if (value.value("kind").toString() == "end")
                    progressTokens.remove(key);
                else if (value.value("cancellable").toBool())
                    progressTokens.insert(key, token);
                progressText =
                    (value.value("title").toString() + " " + value.value("message").toString() +
                     (value.contains("percentage") ? QString(" %1%").arg(value.value("percentage").toInt())
                                                   : QString()))
                        .trimmed();
                if (value.value("kind").toString() == "end")
                    progressText = "Finished";
            }
            if (method == "textDocument/publishDiagnostics") {
                const auto params = response.value("params").toObject();
                const auto reported = QUrl(params.value("uri").toString());
                const auto reportedVersion = params.value("version");
                if (reported.isLocalFile() && reported == QUrl(currentUri) && openUri == currentUri &&
                    (!reportedVersion.isDouble() || reportedVersion.toInt() == version))
                    diagnostics(params.value("diagnostics").toArray());
            }
            return;
        }
        if (id.toInt() == 1) {
            if (response.contains("error")) {
                log("initialize error",
                    QString::fromUtf8(QJsonDocument(response.value("error").toObject()).toJson()));
                initializeTimeout.stop();
                ready=false;
                lastState=response.value("error").toObject().value("message").toString(tr("Language server initialization failed."));
                status(lastState + "\n" + logPath());
                // A rejected initialize is terminal; don't misreport a second timeout or retry a missing dependency.
                stopping=true;
                process.kill();
                return;
            }
            initializeTimeout.stop();
            initializationMs = initializeClock.elapsed();
            capabilities = response.value("result").toObject().value("capabilities").toObject();
            const auto encoding = capabilities.value("positionEncoding").toString("utf-16");
            if (encoding != "utf-16") {
                status("Unsupported server position encoding: " + encoding);
                process.kill();
                return;
            }
            log("initialize", "Language server ready");
            lastState = "Ready";
            ready = true;
            send("initialized", {});
            status(tr("Language server ready"));
            synchronize();
            const auto queued = wantedCompletion;
            wantedCompletion = {};
            if (queued.sequence)
                requestCompletions(queued.line, queued.column, queued.sequence);
            const auto call = wantedSignature;
            wantedSignature = {};
            if (call.sequence)
                requestSignature(call.line, call.column, call.sequence);
        } else if (id.isDouble() && id.toInt() == referencesId) {
            referencesId = -1;
            if (referencesRevision == revision)
                references(response.value("result").toArray());
        } else if (id.isDouble() && id.toInt() == renameId) {
            renameId = -1;
            if (renameRevision == revision)
                rename(response);
        } else if (hoverRevision.contains(id.toInt())) {
            const auto query = hoverRevision.take(id.toInt());
            if (query.first == revision)
                hover(query.second, response.value("result").toObject().value("contents"));
        } else if (signatureRevision.contains(id.toInt())) {
            const auto query = signatureRevision.take(id.toInt());
            if (query.first == revision)
                signature(query.second, response.value("result").toObject());
        } else if (completionRevision.contains(id.toInt())) {
            const auto query = completionRevision.take(id.toInt());
            if (query.first == revision && !response.contains("error"))
                completions(query.second, response.value("result"));
        } else if (id.toInt() == 2 && stopping) {
            send("exit", {});
        } else if (definitionRevision.contains(id.toInt())) {
            if (definitionRevision.take(id.toInt()) != revision)
                return;
            const auto result = response.value("result");
            if (fallbackDefinition.id == id.toInt() && (result.isNull() || result.isUndefined() ||
                                                        (result.isArray() && result.toArray().isEmpty()))) {
                const auto target = fallbackDefinition;
                fallbackDefinition = {};
                goToDefinition(target.line, target.column, true);
            } else
                definition(result);
        } else if (requestRevision.contains(id.toInt()) && requestRevision.take(id.toInt()) == revision) {
            if (response.contains("error"))
                status(tr("The language server could not return document symbols."));
            else {
                const auto entries = response.value("result").toArray();
                symbolCache.insert(currentUri, entries);
                symbolSources.insert(currentUri, source);
                symbols(entries);
            }
        }
    }
};
