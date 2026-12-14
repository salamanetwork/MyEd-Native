#include "window.hpp"
#include "stability.hpp"

#include <algorithm>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QPushButton>
#include <QStringConverter>
#include <QTextBlock>
#include <QVBoxLayout>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QSignalBlocker>
#include <functional>
#include <memory>
#include <QSettings>
#include <QTextCursor>
#include <QUrl>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QInputDialog>
#include <QJsonArray>
#include <QLineEdit>
#include <QMessageBox>
#include <QProcess>
#include <QStandardPaths>
#include <QStatusBar>

static QHash<QString, qint64> &serverLookupTimes() { static QHash<QString, qint64> times; return times; }

void Window::requestSignature(bool explicitRequest) {
        auto *doc = current();
        if (!doc) return;
        if (serverKey(doc).isEmpty() || doc->path.isEmpty()) return;
        if (!outline.running() || outlineKind != serverKey(doc)) startLanguageServer(false);
        const auto cursor = doc->source->textCursor();
        signatureEditor = doc->source;
        signaturePosition = cursor.position();
        if (outlineKind == serverKey(doc))
            outline.requestSignature(cursor.blockNumber(), cursor.positionInBlock(), ++signatureId);
        if (explicitRequest && !outline.running())
            statusBar()->showMessage(tr("Start the language server to see the function signature."), 5000);
    }

QString Window::languageId(const Document *doc) {
        if (doc->language == "C/C++")
            return QFileInfo(doc->path).suffix().toLower() == "c" ? "c" : "cpp";
        const auto extension = QFileInfo(doc->path).suffix().toLower();
        if (extension == "jsx") return "javascriptreact";
        if (extension == "tsx") return "typescriptreact";
        const auto plugin = syntaxDefinitions().constFind(doc->language);
        if (plugin != syntaxDefinitions().cend()) return plugin->id;
        return doc->language.toLower();
    }

QString Window::serverKey(const Document *doc) {
        const auto mapped = QSettings().value("lsp/extensions/" + QFileInfo(doc->path).suffix().toLower()).toString();
        if (!mapped.isEmpty()) return mapped;
        const auto languageProfile = QSettings().value("lsp/languages/" + doc->language).toString();
        if (!languageProfile.isEmpty()) return languageProfile;
        const auto plugin = syntaxDefinitions().constFind(doc->language);
        if (plugin != syntaxDefinitions().cend()) return "syntax-" + plugin->id;
        const auto preset = languageServerPresets().value(doc->language);
        return preset.key.isEmpty() ? "syntax-" + languageId(doc) : preset.key;
    }

void Window::scheduleLanguageServer() {
    if(Stability::safeMode())return;
    const QPointer<Document> doc = current();
    if (!doc || doc->path.isEmpty() || serverKey(doc.data()).isEmpty() ||
        !QSettings().value("lsp/autoStart", true).toBool()) return;
    QTimer::singleShot(150, this, [this, doc] {
        if (!doc || current() != doc || !QSettings().value("lsp/autoStart", true).toBool()) return;
        if (!outline.running() || outlineKind != serverKey(doc.data())) startLanguageServer(false);
    });
}

void Window::startLanguageServer(bool interactive) {
        if(!interactive&&(Stability::safeMode()||(current()&&current()->source->property("largeFileMode").toBool()&&QSettings().value("files/largeFileSkipServices",true).toBool())))return;
        const auto *doc = current();
        if (!interactive && !QSettings().value("lsp/autoStart", true).toBool()) return;
        if (!doc || doc->path.isEmpty() || serverKey(doc).isEmpty()) {
            if (interactive) statusBar()->showMessage(tr("Open or save a supported source file to start its language server."), 6000);
            return;
        }
        const auto key = serverKey(doc);
        if (QSettings().value("lsp/blockedRoots/" + QString::fromUtf8(serverRoot(doc).toUtf8().toHex()) + "/" + key, false).toBool()) { if (interactive) statusBar()->showMessage(tr("This server is disabled for this project. Enable it in the Server Dashboard."), 6000); return; }
        if (outline.select(key, serverRoot(doc))) { outlineKind = key; refreshOutline(); return; }
        auto &lastLookup = serverLookupTimes();
        const auto lookupKey = key + '\n' + serverRoot(doc);
        const auto now = QDateTime::currentMSecsSinceEpoch();
        if (!interactive && now - lastLookup.value(lookupKey) < 10000) return;
        lastLookup.insert(lookupKey, now);
        const auto rootKey = QString::fromUtf8(serverRoot(doc).toUtf8().toHex());
        const auto configured = QSettings().value("lsp/projects/" + rootKey + "/" + key,
            QSettings().value("lsp/" + key)).toString().trimmed();
        if (configured.isEmpty() && key.startsWith("syntax-")) {
            if (interactive) statusBar()->showMessage(tr("Configure a language server command for this syntax first."), 6000);
            return;
        }
        QString defaultCommand;
        for (const auto &preset : languageServerPresets()) if (preset.key == key) defaultCommand = preset.command;
        QStringList args = QProcess::splitCommand(configured.isEmpty() ? defaultCommand : configured);
        if (args.isEmpty()) { if (interactive) problem(tr("Configure an executable and arguments for this language first.")); return; }
        auto program = args.takeFirst();
        const auto wsl=QSettings().value("wsl/"+rootKey).toMap();
#ifdef Q_OS_WIN
        const bool inWsl=wsl.value("enabled").toBool();
#else
        const bool inWsl=false;
#endif
        const auto linuxRoot=inWsl?wsl.value("linuxRoot").toString():QString();
        if(inWsl){QStringList prefix;const auto distro=wsl.value("distribution").toString();if(!distro.isEmpty())prefix<<"--distribution"<<distro;prefix<<"--cd"<<linuxRoot<<"--exec"<<program;args=prefix+args;program=QStandardPaths::findExecutable("wsl.exe");}
        else if (!QFileInfo(program).isAbsolute()) program = QStandardPaths::findExecutable(program, languageServerPaths());
#ifdef Q_OS_WIN
        if (program.isEmpty() && !inWsl) {
            const auto token = QProcess::splitCommand(configured.isEmpty() ? defaultCommand : configured).value(0);
            for (const auto &folder : languageServerPaths()) {
                for (const auto &extension : {"", ".exe", ".cmd", ".bat"}) {
                    const auto candidate = QDir(folder).filePath(token + extension);
                    if (QFileInfo(candidate).isFile()) { program = candidate; break; }
                }
                if (!program.isEmpty()) break;
            }
        }
#endif
        if (program.isEmpty() || !QFileInfo(program).isFile()) {
            if (!interactive) {
                OutlineClient::log("not found", tr("Could not locate %1").arg(key));
                statusBar()->showMessage(tr("Language server %1 was not found. Configure it from LSP Client.").arg(key), 6000);
                return;
            }
            if (QMessageBox::question(this, tr("Find language server"),
                tr("MyEd could not locate %1. Browse to the installed executable?").arg(key)) != QMessageBox::Yes) return;
            program = QFileDialog::getOpenFileName(this, tr("Select %1 executable").arg(key));
            if (program.isEmpty()) return;
            QSettings().setValue("lsp/" + key, QStringLiteral("\"%1\"").arg(QDir::toNativeSeparators(program)) + (args.isEmpty() ? QString() : " " + args.join(' ')));
        }
        const auto root = serverRoot(doc);
        if (key == "clangd" && QFileInfo(QDir(root).filePath("build/compile_commands.json")).isFile()
            && !QFileInfo(QDir(root).filePath("compile_commands.json")).isFile())
            args.append("--compile-commands-dir=" + (inWsl?linuxRoot+"/build":QDir(root).filePath("build")));
        statusBar()->showMessage(tr("Starting %1").arg(QDir::toNativeSeparators(program)), 8000);
        if (key == "clangd" && !args.contains("--background-index") && !args.contains("--background-index=false"))
            args.append("--background-index");
        outlineKind = key;
        outline.select(key, root);
        outline.start(program, args, root, linuxRoot);
        refreshOutline();
    }

QString Window::serverRoot(const Document *doc) const { return doc ? rootForFile(doc->path) : QString(); }

void Window::configureServer() {
    const auto presets = languageServerPresets();
    QStringList languages = presets.keys();
    for (const auto &syntax : additionalBuiltInSyntax()) if (!languages.contains(syntax.name)) languages.append(syntax.name);
    for (const auto &syntax : syntaxDefinitions()) if (!languages.contains(syntax.name)) languages.append(syntax.name);
    languages.sort();
    bool accepted = false;
    const auto language = QInputDialog::getItem(this, tr("Configure Language Server"), tr("Language — independent of the active file"),
        languages, qMax(0, languages.indexOf(current() ? current()->language : QString())), true, &accepted).trimmed();
    if (!accepted || language.isEmpty()) return;
    const auto preset = presets.value(language);
    const auto custom = syntaxDefinitions().value(language);
    const auto key = !custom.id.isEmpty() ? "syntax-" + custom.id : !preset.key.isEmpty() ? preset.key : "syntax-" + language.toLower();
    QSettings settings;
    const auto command = QInputDialog::getText(this, tr("Language Server Command"),
        tr("Executable and arguments for %1. Quote paths containing spaces.\nAn empty value uses the preset, when available.").arg(language),
        QLineEdit::Normal, settings.value("lsp/" + key, preset.command).toString(), &accepted);
    if (accepted) {
        if(key=="typescript") {
            const auto runtime=QInputDialog::getText(this,tr("TypeScript Runtime"),tr("Optional path to typescript/lib/tsserver.js or its lib folder.\nLeave empty to discover the project/global TypeScript installation automatically."),QLineEdit::Normal,settings.value("lsp/typescript/runtimePath").toString(),&accepted).trimmed();
            if(!accepted)return;
            if(!runtime.isEmpty() && findTypeScriptRuntime({}, {}, {},runtime).isEmpty()) {problem(tr("Choose a readable tsserver.js file or its lib folder."));return;}
            settings.setValue("lsp/typescript/runtimePath",runtime);
        }
        settings.setValue("lsp/" + key, command.trimmed());
        outline.stopProfile(key);
        auto &times = serverLookupTimes();
        for (auto i = times.begin(); i != times.end();) { if (i.key().startsWith(key + '\n')) i = times.erase(i); else ++i; }
        if (current() && serverKey(current()) == key) startLanguageServer(false);
    }
}

void Window::refreshOutline(bool clear) {
        if (clear) {
            renderSymbols(current() && current()->symbolRevision == current()->source->document()->revision()
                ? current()->cachedSymbols : QJsonArray());
            problems.clear();
        }
        const auto *doc = current();
        if (doc && outline.select(serverKey(doc), serverRoot(doc))) outlineKind = serverKey(doc);
        if (!doc || serverKey(doc) != outlineKind || !outline.running()) {
            outline.update({}, {}, {});
            return;
        }
        outline.update(doc->path, languageId(doc), doc->source->toPlainText());
        if (clear) outline.restoreDiagnostics();
    }

void Window::renderSymbols(const QJsonArray &values) {
    const quint64 generation = ++symbolRenderGeneration;
    symbols.clear();
    struct PendingSymbol { QJsonObject definition; QTreeWidgetItem *parent; int depth; };
    auto queue = std::make_shared<QList<PendingSymbol>>();
    for (const auto &value : values) queue->append(PendingSymbol{value.toObject(), nullptr, 0});
    auto offset = std::make_shared<qsizetype>(0);
    auto *timer = new QTimer(this);
    timer->setInterval(0);
    connect(timer, &QTimer::timeout, this, [this, timer, queue, offset, generation] {
        if (generation != symbolRenderGeneration) { timer->stop(); timer->deleteLater(); return; }
        QElapsedTimer budget;
        budget.start();
        symbols.setUpdatesEnabled(false);
        const QSignalBlocker blocker(symbols);
        int count = 0;
        while (*offset < queue->size() && count++ < 100 && budget.elapsed() < 6) {
            auto pending = queue->at((*offset)++);
            if (pending.depth > 48 || pending.definition.value("name").toString().isEmpty()) continue;
            const auto children = pending.definition.take("children").toArray();
            const int oldCount = pending.parent ? pending.parent->childCount() : symbols.topLevelItemCount();
            addSymbols(QJsonArray{pending.definition}, pending.parent, pending.depth);
            auto *item = pending.parent ? pending.parent->child(oldCount) : symbols.topLevelItem(oldCount);
            for (const auto &child : children)
                queue->append(PendingSymbol{child.toObject(), item, pending.depth + 1});
        }
        symbols.setUpdatesEnabled(true);
        if (*offset == queue->size()) {
            filterSymbols();
            timer->stop();
            timer->deleteLater();
        }
    });
    timer->start();
}

void Window::filterSymbols() {
        const auto filter = symbolFilter.text().trimmed();
        const auto visit = [&](auto &&self, QTreeWidgetItem *item) -> bool {
            bool childMatches = false;
            for (int i = 0; i < item->childCount(); ++i) childMatches |= self(self, item->child(i));
            const bool visible = childMatches || item->text(0).contains(filter, Qt::CaseInsensitive) ||
                item->text(1).contains(filter, Qt::CaseInsensitive);
            item->setHidden(!visible);
            if (!filter.isEmpty() && childMatches) item->setExpanded(true);
            return visible;
        };
        for (int i = 0; i < symbols.topLevelItemCount(); ++i) visit(visit, symbols.topLevelItem(i));
    }

void Window::addSymbols(const QJsonArray &values, QTreeWidgetItem *parent, int depth) {
        if (depth > 48) return;
        static QHash<int, QIcon> icons;
        for (const auto &value : values) {
            const auto definition = value.toObject();
            const auto name = definition.value("name").toString();
            if (name.isEmpty()) continue;
            const auto kind = definition.value("kind").toInt();
            QString label;
            switch (kind) {
            case 5: label = tr("Class"); break;
            case 6: label = tr("Method"); break;
            case 7: label = tr("Property"); break;
            case 8: label = tr("Field"); break;
            case 9: label = tr("Constructor"); break;
            case 10: label = tr("Enum"); break;
            case 11: label = tr("Interface"); break;
            case 12: label = tr("Function"); break;
            case 13: label = tr("Variable"); break;
            case 14: label = tr("Constant"); break;
            case 23: label = tr("Struct"); break;
            default: label = tr("Symbol"); break;
            }
            const auto location = definition.value("location").toObject();
            auto range = definition.value("selectionRange").toObject();
            if (range.isEmpty()) range = location.value("range").toObject();
            const auto position = range.value("start").toObject();
            auto *item = new QTreeWidgetItem(QStringList{name, label});
            if (!icons.contains(kind)) icons.insert(kind, codeIcon(&symbols, kind, false));
            item->setIcon(0, icons.value(kind));
            item->setToolTip(0, definition.value("detail").toString());
            if (parent) parent->addChild(item); else symbols.addTopLevelItem(item);
            item->setData(0, Qt::UserRole, position.value("line").toInt(-1));
            item->setData(0, Qt::UserRole + 1, position.value("character").toInt());
            item->setData(0, Qt::UserRole + 2, location.value("uri").toString());
            addSymbols(definition.value("children").toArray(), item, depth + 1);
            if (depth == 0) item->setExpanded(true);
        }
    }

void Window::showDiagnostics(const QJsonArray &entries) {
        problems.clear();
        auto combined = entries; for (const auto &entry : taskDiagnostics) combined.append(entry);
        for (const auto &entry : combined) {
            const auto issue = entry.toObject();
            const auto start = issue.value("range").toObject().value("start").toObject();
            const int line = start.value("line").toInt(-1);
            if (line < 0) continue;
            const int severity = issue.value("severity").toInt();
            const auto kind = severity == 1 ? tr("Error") : severity == 2 ? tr("Warning")
                            : severity == 3 ? tr("Information") : severity == 4 ? tr("Hint") : tr("Diagnostic");
            const auto message = issue.value("message").toString();
            auto *item = new QTreeWidgetItem(&problems, QStringList{kind, QString::number(line + 1), message});
            item->setData(0, Qt::UserRole, line);
            item->setData(0, Qt::UserRole + 1, start.value("character").toInt());
            item->setData(0, Qt::UserRole + 2, issue.value("uri").toString());
            item->setToolTip(2, message);
        }
    }

void Window::requestDefinition(bool declaration) {
        const auto *doc = current();
        if (!doc || serverKey(doc).isEmpty()) {
            statusBar()->showMessage(tr("F12 works in saved C, C++, Python and Perl source files."), 8000);
            return;
        }
        if (doc->path.isEmpty()) {
            statusBar()->showMessage(tr("Save this source file before using Go to Definition."), 8000);
            return;
        }
        if (!outline.running() || serverKey(doc) != outlineKind) {
            startLanguageServer();
            if (outline.running()) statusBar()->showMessage(
                tr("Starting the language server. Press F12 when it is ready."), 8000);
            return;
        }
        const auto cursor = doc->source->textCursor();
        if (!outline.goToDefinition(cursor.blockNumber(), cursor.positionInBlock(), declaration, true))
            statusBar()->showMessage(tr("Start the language server before going to a definition."), 5000);
    }

void Window::displayDefinition(const QJsonValue &result) {
        const auto list = result.isArray() ? result.toArray() : QJsonArray{result};
        for (const auto &value : list) {
            const auto target = value.toObject();
            const bool link = target.contains("targetUri");
            const auto uri = QUrl(target.value(link ? "targetUri" : "uri").toString());
            if (!uri.isLocalFile() || !QFileInfo(uri.toLocalFile()).isFile()) continue;
            const auto start = target.value(link ? "targetSelectionRange" : "range").toObject().value("start").toObject();
            const bool cppHeader = current() && current()->language == "C/C++" &&
                QFileInfo(uri.toLocalFile()).suffix().isEmpty();
            recordNavigation();
            openFile(uri.toLocalFile());
            if (cppHeader && current() && current()->path == QFileInfo(uri.toLocalFile()).canonicalFilePath())
                selectSyntax("C/C++");
            if (current() && current()->path == QFileInfo(uri.toLocalFile()).canonicalFilePath())
                navigatePosition(start.value("line").toInt(-1), start.value("character").toInt());
            return;
        }
        statusBar()->showMessage(tr("No local source definition found."), 5000);
    }

void Window::navigateSymbol(QTreeWidgetItem *item) {
        const int line = item->data(0, Qt::UserRole).toInt();
        const int column = item->data(0, Qt::UserRole + 1).toInt();
        const auto uri = QUrl(item->data(0, Qt::UserRole + 2).toString());
        if (uri.isLocalFile()) {
            const auto path = QFileInfo(uri.toLocalFile()).canonicalFilePath();
            if (path.isEmpty()) return;
            recordNavigation();
            openFile(path);
            if (!current() || current()->path != path) return;
        }
        navigatePosition(line, column);
    }

void Window::navigatePosition(int line, int column) {
        auto *doc = current();
        if (!doc || line < 0) return;
        const auto block = doc->source->document()->findBlockByNumber(line);
        if (!block.isValid()) return;
        QTextCursor cursor(block);
        const auto offset = qBound(0, column, block.length() - 1);
        cursor.setPosition(block.position() + offset);
        if (doc->source->isHidden()) setMode(true, false);
        recordNavigation();
        doc->source->revealLine(line);
        doc->source->setTextCursor(cursor);
        recordNavigation();
        doc->source->centerCursor();
        doc->source->setFocus();
    }

void Window::findReferences() {
    const auto *doc = current();
    if (!doc || doc->path.isEmpty() || serverKey(doc).isEmpty()) return;
    if (!outline.running() || outlineKind != serverKey(doc)) startLanguageServer();
    const auto cursor = doc->source->textCursor();
    if (!outline.requestReferences(cursor.blockNumber(), cursor.positionInBlock()))
        statusBar()->showMessage(tr("Wait for the language server, then try again."), 4000);
}

void Window::showReferences(const QJsonArray &locations) {
    auto *view = new QListWidget;
    auto *panel = dock(tr("References"), view, Qt::BottomDockWidgetArea);
    panel->setAttribute(Qt::WA_DeleteOnClose);
    for (const auto &entry : locations) {
        const auto location = entry.toObject();
        const auto uri = QUrl(location.value("uri").toString());
        if (!uri.isLocalFile()) continue;
        const auto start = location.value("range").toObject().value("start").toObject();
        const int line = start.value("line").toInt();
        const int column = start.value("character").toInt();
        auto *row = new QListWidgetItem(QStringLiteral("%1:%2:%3").arg(uri.toLocalFile()).arg(line + 1).arg(column + 1), view);
        row->setData(Qt::UserRole, uri.toLocalFile());
        row->setData(Qt::UserRole + 1, line);
        row->setData(Qt::UserRole + 2, column);
    }
    if (!view->count()) view->addItem(tr("No references returned by the language server."));
    connect(view, &QListWidget::itemActivated, this, [this](QListWidgetItem *row) {
        const auto path = row->data(Qt::UserRole).toString();
        if (path.isEmpty()) return;
        openFile(path);
        if (current() && current()->path == QFileInfo(path).canonicalFilePath())
            navigatePosition(row->data(Qt::UserRole + 1).toInt(), row->data(Qt::UserRole + 2).toInt());
    });
    panel->show();
    panel->raise();
}

void Window::requestRename() {
    auto *doc = current();
    if (!doc || doc->path.isEmpty() || serverKey(doc).isEmpty()) return;
    if (!outline.running() || outlineKind != serverKey(doc)) startLanguageServer(false);
    auto cursor = doc->source->textCursor();
    bool accepted = false;
    const auto name = QInputDialog::getText(this, tr("Rename Symbol"), tr("New identifier"),
        QLineEdit::Normal, {}, &accepted).trimmed();
    if (!accepted || name.isEmpty()) return;
    if (!outline.requestRename(cursor.blockNumber(), cursor.positionInBlock(), name))
        statusBar()->showMessage(tr("The language server is still starting."), 5000);
}

bool Window::previewRename(const QJsonObject &response) {
    const auto error = response.value("error").toObject().value("message").toString();
    if (!error.isEmpty()) { problem(error); return false; }
    const auto result = response.value("result").toObject();
    auto changes = result.value("changes").toObject();
    for (const auto &entry : result.value("documentChanges").toArray()) {
        const auto change = entry.toObject();
        const auto descriptor = change.value("textDocument").toObject();
        const auto uri = descriptor.value("uri").toString();
        if (descriptor.contains("version") && !descriptor.value("version").isNull()) {
            if (!outline.activeClient() || !outline.activeClient()->matchesVersion(uri, descriptor.value("version").toInt(-1))) {
                problem(tr("The server edit refers to a stale or unknown document version.")); return false;
            }
        }
        if (uri.isEmpty() || changes.contains(uri)) {
            problem(tr("This rename includes unsupported file operations."));
            return false;
        }
        changes.insert(uri, change.value("edits"));
    }
    if (changes.isEmpty()) {
        statusBar()->showMessage(tr("The language server returned no rename edits."), 5000);
        return false;
    }

    struct Edit { int start, end; QString replacement; };
    struct PlannedFile { QString path, original; QList<Edit> edits; };
    QList<PlannedFile> plan;
    QStringList preview;
    const auto findOpen = [this](const QString &path) -> Document * {
        for (int i = 0; i < tabs.count(); ++i) {
            auto *doc = static_cast<Document *>(tabs.widget(i));
            if (doc->path == path) return doc;
        }
        return nullptr;
    };
    for (auto file = changes.constBegin(); file != changes.constEnd(); ++file) {
        const auto url = QUrl(file.key());
        const auto path = QFileInfo(url.toLocalFile()).canonicalFilePath();
        if (!url.isLocalFile() || path.isEmpty() || !file.value().isArray()) {
            problem(tr("Rename targets an unavailable file."));
            return false;
        }
        const auto *open = findOpen(path);
        QString text;
        if (open) {
            text = open->source->toPlainText();
        } else {
            QFile input(path);
            if (!input.open(QIODevice::ReadOnly) || input.size() > 4 * 1024 * 1024) {
                problem(tr("Could not read rename target %1.").arg(path));
                return false;
            }
            QStringDecoder decoder(QStringDecoder::Utf8, QStringConverter::Flag::Stateless);
            text = decoder(input.readAll());
            if (decoder.hasError() || text.contains(QChar::Null)) {
                problem(tr("Rename requires UTF-8 text files."));
                return false;
            }
            text.replace("\r\n", "\n");
        }
        QTextDocument positions;
        positions.setPlainText(text);
        const auto offset = [&](const QJsonObject &position) {
            const auto block = positions.findBlockByNumber(position.value("line").toInt(-1));
            const auto column = position.value("character").toInt(-1);
            return block.isValid() && column >= 0 && column < block.length() ? block.position() + column : -1;
        };
        PlannedFile target{path, text, {}};
        for (const auto &value : file.value().toArray()) {
            const auto edit = value.toObject();
            const auto range = edit.value("range").toObject();
            const int start = offset(range.value("start").toObject());
            const int end = offset(range.value("end").toObject());
            if (start < 0 || end < start || !edit.value("newText").isString()) {
                problem(tr("The language server supplied an invalid rename range."));
                return false;
            }
            const auto replacement = edit.value("newText").toString();
            target.edits.append(Edit{start, end, replacement});
            const auto line = positions.findBlock(start).blockNumber() + 1;
            preview.append(tr("%1 · line %2\n  %3 → %4")
                .arg(path).arg(line).arg(text.mid(start, end - start), replacement));
        }
        std::sort(target.edits.begin(), target.edits.end(), [](const Edit &a, const Edit &b) {
            return a.start > b.start;
        });
        for (qsizetype i = 1; i < target.edits.size(); ++i) {
            if (target.edits.at(i).end > target.edits.at(i - 1).start) {
                problem(tr("The language server supplied overlapping rename ranges."));
                return false;
            }
        }
        plan.append(std::move(target));
    }

    QDialog dialog(this);
    dialog.setWindowTitle(tr("Preview Workspace Edits"));
    dialog.resize(800, 480);
    auto *layout = new QVBoxLayout(&dialog);
    auto *summary = new QPlainTextEdit(preview.join("\n\n"), &dialog);
    summary->setReadOnly(true);
    layout->addWidget(summary);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, &dialog);
    auto *apply = buttons->addButton(tr("Apply in Editors"), QDialogButtonBox::AcceptRole);
    apply->setEnabled(!preview.isEmpty());
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted) return false;

    for (const auto &target : plan) {
        if (!findOpen(target.path)) openFile(target.path, false);
        const auto *doc = findOpen(target.path);
        if (!doc || doc->source->isReadOnly() || doc->source->toPlainText() != target.original) {
            problem(tr("Rename canceled because a target changed or is read-only."));
            return false;
        }
    }
    for (const auto &target : plan) {
        auto cursor = findOpen(target.path)->source->textCursor();
        cursor.beginEditBlock();
        for (const auto &edit : target.edits) {
            cursor.setPosition(edit.start);
            cursor.setPosition(edit.end, QTextCursor::KeepAnchor);
            cursor.insertText(edit.replacement);
        }
        cursor.endEditBlock();
    }
    statusBar()->showMessage(tr("Rename applied in open editors. Save the files to write the changes."), 7000);
    return true;
}
