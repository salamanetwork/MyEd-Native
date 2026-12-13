#include "window.hpp"
#include "stability.hpp"
#include "extension_host.hpp"
#include <QMenu>
#include <QCheckBox>
#include <QLabel>
#include <QFileDialog>
#include <QMessageBox>
#include <QDialogButtonBox>
#include <QVBoxLayout>
#include <QPushButton>
#include <QStatusBar>
#include <QSaveFile>

void Window::addExtensionTools(QMenu *tools) {
    extensionsMenu = tools->addMenu(tr("Extensions"));
    extensionsMenu->addAction(tr("Load Extension Manifest…"), this, [this] { loadExtension(); });
    extensionsMenu->addAction(tr("API Reference…"), this, [this] {
        const auto path = QDir(QCoreApplication::applicationDirPath()).filePath("../share/MyEd/docs/EXTENSIONS.md");
        QFile input(path); if (!input.open(QIODevice::ReadOnly)) { problem(tr("The API guide is installed with the application under share/MyEd/docs.")); return; }
        auto *dialog = new QDialog(this); dialog->setAttribute(Qt::WA_DeleteOnClose); dialog->setWindowTitle(tr("Extension API v1")); dialog->resize(850, 650);
        auto *layout = new QVBoxLayout(dialog); auto *view = new QTextBrowser(dialog); view->setMarkdown(QString::fromUtf8(input.readAll())); layout->addWidget(view); dialog->show();
    });
    extensionsMenu->addAction(tr("Stop All Extensions"), this, [this] { for (auto host : extensions) if (host) host->stop(); });
    extensionsMenu->addAction(tr("Create Example Extension…"), this, [this] {
        const auto root = QFileDialog::getExistingDirectory(this, tr("Example Extension Folder")); if (root.isEmpty()) return;
        const auto manifest = QDir(root).filePath("myed-example.json"), script = QDir(root).filePath("myed_example.py");
        if (QFileInfo::exists(manifest) || QFileInfo::exists(script)) { problem(tr("The example files already exist. Choose an empty folder.")); return; }
        const QJsonObject object{{"apiVersion", 1}, {"id", "example"}, {"name", "MyEd Example"}, {"program", "python"},
            {"arguments", QJsonArray{"myed_example.py"}}, {"commands", QJsonArray{QJsonObject{{"id", "uppercase"}, {"title", "Uppercase Selection"}}}},
            {"panels", QJsonArray{QJsonObject{{"id", "info"}, {"title", "Example Extension"}}}}};
        const QByteArray code = R"py(import json, sys

def send(message):
    print(json.dumps(message, ensure_ascii=False), flush=True)

for line in sys.stdin:
    message = json.loads(line)
    if message.get('type') == 'initialize':
        send({'type': 'ready', 'apiVersion': 1})
    elif message.get('type') == 'command':
        request = message['requestId']
        selected = message.get('context', {}).get('selection', '')
        send({'type': 'panel', 'id': 'info', 'format': 'markdown', 'text': '# Example\nCommand received.'})
        if selected:
            send({'type': 'edit', 'requestId': request, 'text': selected.upper()})
        else:
            send({'type': 'result', 'requestId': request, 'value': 'Select text first.'})
)py";
        QSaveFile output(script); if (!output.open(QIODevice::WriteOnly) || output.write(code) != code.size() || !output.commit()) { problem(output.errorString()); return; }
        QSaveFile config(manifest); const auto bytes = QJsonDocument(object).toJson();
        if (!config.open(QIODevice::WriteOnly) || config.write(bytes) != bytes.size() || !config.commit()) { QFile::remove(script); problem(config.errorString()); return; }
        QMessageBox::information(this, tr("Example Extension"), tr("Example created. Set program in the manifest to your Python executable, then load the manifest explicitly."));
    });
}
void Window::loadExtension() {
    if(Stability::safeMode()){problem(tr("Extensions are disabled in diagnostic mode. Restart normally to load one."));return;}
    const auto path = QFileDialog::getOpenFileName(this, tr("Load Extension Manifest"), {}, tr("JSON (*.json)")); if (path.isEmpty()) return;
    QFile file(path); if (!file.open(QIODevice::ReadOnly) || file.size() > 262144) { problem(tr("Manifest is unreadable or exceeds 256 KiB.")); return; }
    QJsonParseError parse; const auto object = QJsonDocument::fromJson(file.readAll(), &parse);
    ExtensionManifest manifest; QString error;
    if (parse.error != QJsonParseError::NoError || !object.isObject() || !parseExtensionManifest(object.object(), QFileInfo(path).absolutePath(), manifest, error)) { problem(error.isEmpty() ? parse.errorString() : error); return; }
    if (extensions.contains(manifest.id) && extensions.value(manifest.id)) { problem(tr("This extension is already loaded.")); return; }
    QDialog consent(this);consent.setWindowTitle(tr("Run Local Extension"));QVBoxLayout consentLayout(&consent);
    QLabel description(tr("Run %1?\nProgram: %2\nArguments: %3\nThe extension runs as your OS account, without an operating-system sandbox. The controls below restrict only the MyEd protocol.").arg(manifest.name,manifest.program,manifest.arguments.join(' ')));description.setWordWrap(true);consentLayout.addWidget(&description);
    const auto saved=QSettings().value("extensions/permissions/"+manifest.id,QStringList{"context","selection-edit","panels"}).toStringList();
    QCheckBox context(tr("Send filename and selection context")),editPermission(tr("Accept selection edits")),panelPermission(tr("Accept panel updates"));context.setChecked(saved.contains("context"));editPermission.setChecked(saved.contains("selection-edit"));panelPermission.setChecked(saved.contains("panels"));consentLayout.addWidget(&context);consentLayout.addWidget(&editPermission);consentLayout.addWidget(&panelPermission);
    QDialogButtonBox consentButtons(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);consentLayout.addWidget(&consentButtons);connect(&consentButtons,&QDialogButtonBox::accepted,&consent,&QDialog::accept);connect(&consentButtons,&QDialogButtonBox::rejected,&consent,&QDialog::reject);if(consent.exec()!=QDialog::Accepted)return;
    QSet<QString> allowed;if(context.isChecked())allowed.insert("context");if(editPermission.isChecked())allowed.insert("selection-edit");if(panelPermission.isChecked())allowed.insert("panels");QSettings().setValue("extensions/permissions/"+manifest.id,QStringList(allowed.values()));
    auto *host = new ExtensionHost(manifest, this); extensions.insert(manifest.id, host);host->setAllowed(allowed);
    auto *menu = extensionsMenu->addMenu(manifest.name); QList<QAction *> actions;
    struct Context { QPointer<Document> doc; int revision, anchor, position; };
    auto contexts = std::make_shared<QHash<qint64, Context>>();
    auto panels = std::make_shared<QMap<QString, QPointer<QDockWidget>>>();
    for (auto i = manifest.commands.cbegin(); i != manifest.commands.cend(); ++i) {
        const auto command = i.key(); auto *action = menu->addAction(i.value()); action->setEnabled(false); actions.append(action);
        if(catalogReady)registerCommand(action,"Tools / Extensions / "+manifest.id+" / "+i.value(),"Tools");
        connect(action, &QAction::triggered, this, [this, host, command, contexts] {
            auto *doc = current(); if (!doc) return;
            auto *editor = doc->focusedEditor(); auto cursor = editor->textCursor(); auto selected = cursor.selectedText(); selected.replace(QChar::ParagraphSeparator, '\n');
            if (selected.size() > 65536 || editor != doc->source) { problem(tr("Use the primary editor and a selection of at most 64 KiB for extension commands.")); return; }
            const auto id = host->invoke(command, {{"file", doc->path}, {"language", doc->language}, {"line", cursor.blockNumber()}, {"column", cursor.positionInBlock()}, {"selection", selected}});
            if (!id) { problem(tr("Extension is stopped, initializing, or has too many pending requests.")); return; }
            contexts->insert(id, {doc, editor->document()->revision(), cursor.anchor(), cursor.position()});
        });
    }
    host->availability = [actions](bool enabled) { for (auto *action : actions) action->setEnabled(enabled); };
    host->status = [this, manifest](const QString &message) { statusBar()->showMessage(manifest.name + ": " + message.left(1000), 10000); };
    host->finished = [contexts](qint64 id) { contexts->remove(id); };
    host->result = [this, manifest](qint64, const QJsonValue &result) { statusBar()->showMessage(manifest.name + ": " + (result.isString() ? result.toString() : QString::fromUtf8(QJsonDocument(QJsonArray{result}).toJson(QJsonDocument::Compact))).left(1000), 10000); };
    host->edit = [this, contexts, manifest](qint64 id, const QString &text) {
        const auto context = contexts->take(id); const auto doc = context.doc;
        if (!doc || doc->source->isReadOnly() || doc->source->document()->revision() != context.revision) { problem(tr("The document changed or closed. Extension edit was not applied.")); return; }
        auto cursor = doc->source->textCursor();
        if (cursor.anchor() != context.anchor || cursor.position() != context.position) { problem(tr("The selection changed. Invoke the extension command again.")); return; }
        QDialog dialog(this); dialog.setWindowTitle(tr("Review Extension Edit — %1 — %2").arg(manifest.name, doc->path.isEmpty() ? tr("Untitled") : doc->path)); dialog.resize(850, 500); QVBoxLayout layout(&dialog);
        QPlainTextEdit before, after; before.setReadOnly(true); after.setReadOnly(true); before.setPlainText(cursor.selectedText()); after.setPlainText(text);
        layout.addWidget(&before); layout.addWidget(&after); QDialogButtonBox buttons(QDialogButtonBox::Apply | QDialogButtonBox::Cancel); layout.addWidget(&buttons);
        connect(buttons.button(QDialogButtonBox::Apply), &QPushButton::clicked, &dialog, &QDialog::accept); connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        if (dialog.exec() != QDialog::Accepted || !doc || doc->source->isReadOnly() || doc->source->document()->revision() != context.revision) return;
        cursor = doc->source->textCursor(); if (cursor.anchor() != context.anchor || cursor.position() != context.position) return;
        cursor.insertText(text); doc->source->setTextCursor(cursor); tabs.setCurrentWidget(doc);
    };
    host->panel = [this, manifest, panels](const QString &id, const QString &text, bool markdown) {
        auto panel = panels->value(id);
        QTextBrowser *view = nullptr;
        if (!panel) {
            const auto name = "Extension_" + manifest.id + '_' + id;
            panel = findChild<QDockWidget *>(name);
            if (panel) view = qobject_cast<QTextBrowser *>(panel->widget());
            if (!view) {
                view = new QTextBrowser(this); view->setOpenLinks(false);
                connect(view, &QTextBrowser::anchorClicked, view, [](const QUrl &url) { if (url.scheme() == "https" || url.scheme() == "http") QDesktopServices::openUrl(url); });
                panel = dock(manifest.panels.value(id), view, Qt::RightDockWidgetArea); panel->setObjectName(name);
            }
            panels->insert(id, panel);
        } else view = qobject_cast<QTextBrowser *>(panel->widget());
        if (!view) return;
        if (markdown) view->setMarkdown(text); else view->setPlainText(text);
        panel->show(); panel->raise();
    };
    menu->addSeparator(); menu->addAction(tr("Start / Restart"), this, [host] { if (!host->isReady()) host->start(); else { host->stop(); QTimer::singleShot(200, host, [host] { host->start(); }); } });
    menu->addAction(tr("Stop"), this, [host, panels] { host->stop(); for (auto panel : *panels) if (panel) panel->hide(); });
    menu->addAction(tr("Open Log"), this, [this, host] { if (QFileInfo(host->logPath()).isFile()) openFile(host->logPath()); });
    menu->addAction(tr("Unload"), this, [this, host, manifest, menu, panels] {
        host->availability = {}; host->status = {}; host->finished = {}; host->edit = {}; host->panel = {}; host->result = {}; host->stop();
        for (auto panel : *panels) if (panel) panel->hide();
        extensions.remove(manifest.id); menu->deleteLater(); host->deleteLater();
    });
    if (catalogReady) for (auto *action : menu->actions())
        registerCommand(action, "Tools / Extensions / " + manifest.id + " / " + action->text(), "Tools",
                        manifest.name + " — " + action->text());
    host->start();
    configureShortcuts(false);
}
void Window::stopExtensions() {
    for (auto host : extensions) if (host) { host->availability = {}; host->status = {}; host->finished = {}; host->edit = {}; host->panel = {}; host->result = {}; host->stop(); }
}
