#include "window.hpp"

#include <QDockWidget>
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
        const auto plugin = syntaxDefinitions().constFind(doc->language);
        if (plugin != syntaxDefinitions().cend()) return plugin->id;
        return doc->language.toLower();
    }

QString Window::serverKey(const Document *doc) {
        const auto plugin = syntaxDefinitions().constFind(doc->language);
        if (plugin != syntaxDefinitions().cend()) return "syntax-" + plugin->id;
        const auto id = languageId(doc);
        return id == "c" || id == "cpp" ? QString("clangd") : id == "python" ? QString("pylsp")
             : id == "perl" ? QString("perlnavigator") : QString();
    }

void Window::startLanguageServer(bool interactive) {
        const auto *doc = current();
        if (!doc || doc->path.isEmpty() || serverKey(doc).isEmpty()) {
            if (interactive) statusBar()->showMessage(tr("Open or save a supported source file to start its language server."), 6000);
            return;
        }
        const auto key = serverKey(doc);
        const auto configured = QSettings().value("lsp/" + key).toString().trimmed();
        if (configured.isEmpty() && key.startsWith("syntax-")) {
            if (interactive) statusBar()->showMessage(tr("Configure a language server command for this syntax first."), 6000);
            return;
        }
        QStringList args = configured.isEmpty() ? QStringList{key} : QProcess::splitCommand(configured);
        if (key == "perlnavigator" && configured.isEmpty()) args.append("--stdio");
        if (args.isEmpty()) return;
        auto program = args.takeFirst();
        if (!QFileInfo(program).isAbsolute()) program = QStandardPaths::findExecutable(program, languageServerPaths());
        if (program.isEmpty() || !QFileInfo(program).isFile()) {
            if (!interactive) return;
            if (QMessageBox::question(this, tr("Find language server"),
                tr("MyEd could not locate %1. Browse to the installed executable?").arg(key)) != QMessageBox::Yes) return;
            program = QFileDialog::getOpenFileName(this, tr("Select %1 executable").arg(key));
            if (program.isEmpty()) return;
            QSettings().setValue("lsp/" + key, QStringLiteral("\"%1\"").arg(QDir::toNativeSeparators(program)));
        }
        QString root = QFileInfo(doc->path).absolutePath();
        if (!activeRoot.isEmpty()) {
            const auto relative = QDir(activeRoot).relativeFilePath(doc->path);
            if (!QDir::isAbsolutePath(relative) && relative != ".." && !relative.startsWith("../"))
                root = activeRoot;
        }
        if (key == "clangd" && QFileInfo(QDir(root).filePath("build/compile_commands.json")).isFile()
            && !QFileInfo(QDir(root).filePath("compile_commands.json")).isFile())
            args.append("--compile-commands-dir=" + QDir(root).filePath("build"));
        statusBar()->showMessage(tr("Starting %1").arg(QDir::toNativeSeparators(program)), 8000);
        if (key == "clangd" && !args.contains("--background-index") && !args.contains("--background-index=false"))
            args.append("--background-index");
        outlineKind = key;
        outline.start(program, args, root);
        refreshOutline();
    }

void Window::configureServer() {
        const auto *doc = current();
        if (!doc || serverKey(doc).isEmpty()) return;
        const auto key = serverKey(doc);
        QSettings settings;
        bool accepted;
        auto command = QInputDialog::getText(this, tr("Language server command"),
            tr("Executable and arguments for %1").arg(key), QLineEdit::Normal,
            settings.value("lsp/" + key, key.startsWith("syntax-") ? QString() :
                key == "perlnavigator" ? key + " --stdio" : key).toString(), &accepted);
        if (accepted) settings.setValue("lsp/" + key, command.trimmed());
    }

void Window::refreshOutline(bool clear) {
        if (clear) {
            symbols.clear();
            problems.clear();
        }
        const auto *doc = current();
        if (!doc || serverKey(doc) != outlineKind || !outline.running()) {
            outline.update({}, {}, {});
            return;
        }
        outline.update(doc->path, languageId(doc), doc->source->toPlainText());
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
            item->setIcon(0, codeIcon(&symbols, kind, false));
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
        for (const auto &entry : entries) {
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
        doc->source->setTextCursor(cursor);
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
