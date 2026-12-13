#pragma once
#include "outline_client.hpp"
#include "completion_policy.hpp"
#include <QPointer>
#include <QMap>
#include <QCryptographicHash>

struct ServerPreset { QString key, command; };
inline const QMap<QString, ServerPreset> &languageServerPresets() {
    static const QMap<QString, ServerPreset> presets = {{"C/C++", {"clangd", "clangd --background-index"}},
        {"Python", {"pylsp", "pylsp"}}, {"PHP", {"intelephense", "intelephense --stdio"}},
        {"Perl", {"perlnavigator", "perlnavigator --stdio"}},
        {"HTML", {"html", "vscode-html-language-server --stdio"}},
        {"CSS", {"css", "vscode-css-language-server --stdio"}},
        {"SCSS", {"css", "vscode-css-language-server --stdio"}},
        {"Less", {"css", "vscode-css-language-server --stdio"}},
        {"JavaScript", {"typescript", "typescript-language-server --stdio"}},
        {"TypeScript", {"typescript", "typescript-language-server --stdio"}},
        {"JSON", {"json", "vscode-json-language-server --stdio"}},
        {"Rust", {"rust", "rust-analyzer"}}, {"Go", {"go", "gopls"}},
        {"Java", {"java", "jdtls"}}, {"Ruby", {"ruby", "ruby-lsp"}},
        {"Lua", {"lua", "lua-language-server"}}, {"Bash", {"bash", "bash-language-server start"}},
        {"YAML", {"yaml", "yaml-language-server --stdio"}}, {"XML", {"xml", ""}}};
    return presets;
}

// One independent LSP transport per server profile and project root. Switching
// the active document never terminates another transport or discards its cache.
class LanguageServers : public QObject {
public:
    explicit LanguageServers(QObject *parent) : QObject(parent) {}
    ~LanguageServers() override { stopAll(); }
    QString selectedKey, selectedRoot;
    bool select(const QString &key, const QString &root) {
        selectedKey = key; selectedRoot = root;
        active = sessions.value(key + '\n' + root);
        return active && active->running();
    }
    void start(const QString &program, const QStringList &args, const QString &root, const QString &remoteRoot = {}) {
        const auto identity = selectedKey + '\n' + root;
        auto *client = sessions.value(identity);
        if (!client) {
            client = new OutlineClient(this); client->profileKey = selectedKey; sessions.insert(identity, client);
            const auto live = [this, client] { return active == client; };
            client->symbols = [this, live](const QJsonArray &v) { if (live() && enabled("symbols")) symbols(v); };
            client->diagnostics = [this, client, live](const QJsonArray &v) {
                auto &cache = diagnosticCache[client];
                if (cache.size() >= 128 && !cache.contains(client->documentUri())) cache.erase(cache.begin());
                cache.insert(client->documentUri(), {QCryptographicHash::hash(client->documentSource().toUtf8(), QCryptographicHash::Sha256), v});
                if (live() && enabled("diagnostics")) diagnostics(v);
            };
            client->references = [this, live](const QJsonArray &v) { if (live()) references(v); };
            client->applyEdit = [this, live](const QJsonObject &edit, std::function<void(bool)> reply) { if (live() && enabled("actions") && applyEdit) applyEdit(edit, std::move(reply)); else reply(false); };
            client->rename = [this, live](const QJsonObject &v) { if (live()) rename(v); };
            client->definition = [this, live](const QJsonValue &v) { if (live()) definition(v); };
            client->hover = [this, live](quint64 id, const QJsonValue &v) { if (live()) hover(id, v); };
            client->completions = [this, live](quint64 id, const QJsonValue &v) { if (live()) completions(id, v); };
            client->signature = [this, live](quint64 id, const QJsonObject &v) { if (live()) signature(id, v); };
            client->status = [this, identity](const QString &v) { status(identity.section('\n', 0, 0) + ": " + v); };
        }
        active = client;
        const auto command = program + '\n' + args.join('\n') + '\n' + remoteRoot;
        if (!client->running() || commands.value(identity) != command) {
            diagnosticCache.remove(client);
            commands.insert(identity, command); client->resetRetryBudget(); client->setPathMapping(root,remoteRoot); client->start(program, args, root);
        }
    }
    void stop() { if (active) active->stop(); }
    void stopProfile(const QString &key) {
        for (auto i = sessions.cbegin(); i != sessions.cend(); ++i) if (i.key().section('\n', 0, 0) == key) i.value()->stop();
    }
    void restoreDiagnostics() {
        if (!active) { diagnostics({}); return; }
        const auto cache = diagnosticCache.value(active).value(active->documentUri());
        if (cache.fingerprint == QCryptographicHash::hash(active->documentSource().toUtf8(), QCryptographicHash::Sha256)) diagnostics(cache.entries);
        else diagnostics({});
    }
    void stopAll() { for (auto *client : sessions) client->stop(); }
    bool enabled(const QString &feature) const { return QSettings().value("lsp/features/" + selectedKey + "/" + feature, true).toBool(); }
    OutlineClient *activeClient() const { return active; }
    QMap<QString, OutlineClient *> clients() const { QMap<QString, OutlineClient *> result; for (auto i = sessions.cbegin(); i != sessions.cend(); ++i) result.insert(i.key(), i.value()); return result; }
    bool request(const QString &method, const QJsonObject &params, const QString &capability,
        std::function<void(const QJsonObject &)> callback, bool bound = true) {
        if (!active) { callback({{"error", QJsonObject{{"message", "Start the language server first."}}}}); return false; }
        return active->request(method, params, capability, std::move(callback), bound) != 0;
    }
    bool running() const { return active && active->running(); }
    qint64 activeProcessId() const { return active ? active->processId() : 0; }
    int runningCount() const { int n = 0; for (auto *client : sessions) n += client->running(); return n; }
    QStringList descriptions() const {
        QStringList result;
        for (auto i = sessions.cbegin(); i != sessions.cend(); ++i)
            result.append(i.key().section('\n', 0, 0) + " · " + (i.value()->running() ? "Running" : "Stopped") + " · " + i.key().section('\n', 1));
        result.sort(); return result;
    }
    void update(const QString &file, const QString &kind, const QString &text) { if (active) active->update(file, kind, text); }
    bool goToDefinition(int line, int column, bool declaration = false, bool fallback = false) { return enabled("navigation") && active && active->goToDefinition(line, column, declaration, fallback); }
    bool requestReferences(int line, int column) { return enabled("navigation") && active && active->requestReferences(line, column); }
    bool requestRename(int line, int column, const QString &name) { return enabled("actions") && active && active->requestRename(line, column, name); }
    bool requestHover(int line, int column, quint64 id) { return enabled("hover") && active && active->requestHover(line, column, id); }
    bool requestCompletions(int line, int column, quint64 id) { return enabled("completion") && active && active->requestCompletions(line, column, id); }
    bool requestSignature(int line, int column, quint64 id) { return enabled("signature") && active && active->requestSignature(line, column, id); }
    std::function<void(const QJsonArray &)> symbols = [](const QJsonArray &) {}, diagnostics = [](const QJsonArray &) {}, references = [](const QJsonArray &) {};
    std::function<void(const QJsonObject &, std::function<void(bool)>)> applyEdit;
    std::function<void(const QJsonObject &)> rename = [](const QJsonObject &) {};
    std::function<void(const QJsonValue &)> definition = [](const QJsonValue &) {};
    std::function<void(quint64, const QJsonValue &)> hover = [](quint64, const QJsonValue &) {}, completions = [](quint64, const QJsonValue &) {};
    std::function<void(quint64, const QJsonObject &)> signature = [](quint64, const QJsonObject &) {};
    std::function<void(const QString &)> status = [](const QString &) {};
private:
    struct CachedDiagnostics { QByteArray fingerprint; QJsonArray entries; };
    QHash<OutlineClient *, QHash<QString, CachedDiagnostics>> diagnosticCache;
    QHash<QString, OutlineClient *> sessions;
    QHash<QString, QString> commands;
    QPointer<OutlineClient> active;
};
