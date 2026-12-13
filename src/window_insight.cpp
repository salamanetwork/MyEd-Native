#include "search_utilities.hpp"
#include "window.hpp"
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QInputDialog>
#include <QJsonDocument>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QSaveFile>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStatusBar>
#include <QStringConverter>
#include <QTimer>
#include <QToolBar>
#include <QVBoxLayout>

static QJsonObject positionOf(Editor *editor) {
    const auto cursor = editor->textCursor();
    return {{"line", cursor.blockNumber()}, {"character", cursor.positionInBlock()}};
}
static QJsonObject textRange(Editor *editor, bool whole = false) {
    auto cursor = editor->textCursor();
    if (whole) {
        cursor.select(QTextCursor::Document);
    }
    auto start = cursor;
    start.setPosition(cursor.selectionStart());
    auto end = cursor;
    end.setPosition(cursor.selectionEnd());
    return {{"start", QJsonObject{{"line", start.blockNumber()}, {"character", start.positionInBlock()}}},
            {"end", QJsonObject{{"line", end.blockNumber()}, {"character", end.positionInBlock()}}}};
}
void Window::addInsightTools(QMenu *go, QMenu *view, QMenu *lsp, QMenu *tools) {
    breadcrumbBar = addToolBar(tr("Code Breadcrumbs"));
    breadcrumbBar->setObjectName("CodeBreadcrumbs");
    breadcrumbLabel = new QLabel;
    breadcrumbLabel->setTextFormat(Qt::PlainText);
    breadcrumbLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    breadcrumbBar->addWidget(breadcrumbLabel);
    breadcrumbBar->addAction(tr("Code Actions…"), this, [this] {
        showCodeActions();
    });
    breadcrumbBar->setVisible(QSettings().value("insight/breadcrumbs", true).toBool());
    auto *showBread = view->addAction(tr("Code Breadcrumbs"));
    showBread->setCheckable(true);
    showBread->setChecked(!breadcrumbBar->isHidden());
    connect(showBread, &QAction::toggled, this, [this](bool v) {
        breadcrumbBar->setVisible(v);
        QSettings().setValue("insight/breadcrumbs", v);
    });
    auto *insight = go->addMenu(tr("Code Insight"));
    const QList<QPair<QString, QString>> commands{{"Peek Definition", "peekDefinition"},
                                                  {"Peek References", "peekReferences"},
                                                  {"Incoming Calls", "incoming"},
                                                  {"Outgoing Calls", "outgoing"},
                                                  {"Type Hierarchy — Parents", "parents"},
                                                  {"Type Hierarchy — Children", "children"},
                                                  {"Go to Implementation", "implementation"},
                                                  {"Go to Declaration", "declaration"},
                                                  {"Code Actions", "actions"},
                                                  {"Extract Function", "extractFunction"},
                                                  {"Extract Variable / Constant", "extractVariable"},
                                                  {"Fix All Similar Problems", "fixAll"},
                                                  {"Organize Imports", "imports"},
                                                  {"Add Missing Import", "missingImport"}};
    for (const auto &item : commands)
        insight->addAction(item.first, this, [this, key = item.second] {
            languageTool(key);
        });
    insight->addAction(tr("Workspace Symbols…"), QKeySequence("Ctrl+Alt+T"), this, [this] {
        showWorkspaceSymbols();
    });
    insight->addAction(tr("Navigate Back"), QKeySequence("Ctrl+Alt+Left"), this, [this] {
        moveNavigation(-1);
    });
    insight->addAction(tr("Navigate Forward"), QKeySequence("Ctrl+Alt+Right"), this, [this] {
        moveNavigation(1);
    });
    insight->addAction(tr("Next Diagnostic"), QKeySequence("F8"), this, [this] {
        languageTool("nextDiagnostic");
    });
    insight->addAction(tr("Previous Diagnostic"), QKeySequence("Shift+F8"), this, [this] {
        languageTool("previousDiagnostic");
    });
    insight->addAction(tr("Matching Bracket"), QKeySequence("Ctrl+Alt+M"), this, [this] {
        if (current())
            current()->source->matchBracket(false);
    });
    insight->addAction(tr("Select Between Matching Brackets"), this, [this] {
        if (current())
            current()->source->matchBracket(true);
    });
    auto *fold = view->addMenu(tr("Code Folding"));
    fold->addAction(tr("Fold Current Block"), this, [this] {
        if (current())
            current()->source->fold(3);
    });
    fold->addAction(tr("Unfold All"), this, [this] {
        if (current())
            current()->source->unfoldAll();
    });
    fold->addAction(tr("Fold at Level…"), this, [this] {
        bool ok;
        const int level = QInputDialog::getInt(this, tr("Fold Level"), tr("Nesting level"), 1, 1, 32, 1, &ok);
        if (ok && current())
            current()->source->fold(0, level);
    });
    fold->addAction(tr("Fold Comments"), this, [this] {
        if (current())
            current()->source->fold(1);
    });
    fold->addAction(tr("Fold Other Blocks"), this, [this] {
        if (current())
            current()->source->fold(2);
    });
    const auto toggle = [this, view](const QString &title, const QString &key, bool initial) {
        auto *a = view->addAction(title);
        a->setCheckable(true);
        a->setChecked(QSettings().value(key, initial).toBool());
        connect(a, &QAction::toggled, this, [this, key](bool on) {
            QSettings().setValue(key, on);
            hintFingerprint.clear();
            updateInsight();
        });
    };
    toggle(tr("Highlight Current Scope"), "insight/highlightScope", false);
    toggle(tr("Sticky Scope Header"), "insight/stickyScope", false);
    toggle(tr("Remember Fold State"), "insight/rememberFolds", true);
    toggle(tr("Inlay Type / Value Hints"), "insight/typeHints", false);
    toggle(tr("Inlay Parameter Name Hints"), "insight/parameterHints", false);
    lsp->addAction(tr("Server Dashboard…"), this, [this] {
        showServerDashboard();
    });
    lsp->addAction(tr("Feature Controls…"), this, [this] {
        configureLanguageFeatures();
    });
    lsp->addAction(tr("Validate Current Server Configuration…"), this, [this] {
        languageTool("validate");
    });
    lsp->addAction(tr("Export Diagnostics Report…"), this, [this] {
        languageTool("report");
    });
    lsp->addAction(tr("Associate Extension with Server…"), this, [this] {
        languageTool("associate");
    });
    lsp->addAction(tr("Project Language Server Command…"), this, [this] {
        languageTool("projectServer");
    });
    auto *restart = lsp->addAction(tr("Automatically Restart Crashed Servers"));
    restart->setCheckable(true);
    restart->setChecked(QSettings().value("lsp/autoRestart", false).toBool());
    connect(restart, &QAction::toggled, this, [](bool on) {
        QSettings().setValue("lsp/autoRestart", on);
    });
    lsp->addAction(tr("Automatic Restart Limit…"), this, [this] {
        bool ok;
        const auto n = QInputDialog::getInt(this, tr("Restart Limit"), tr("Attempts per server session"),
                                            QSettings().value("lsp/restartLimit", 2).toInt(), 0, 5, 1, &ok);
        if (ok)
            QSettings().setValue("lsp/restartLimit", n);
    });
    auto *format = tools->addMenu(tr("Formatting"));
    format->addAction(tr("Preview Format Document"), this, [this] {
        formatCode(false);
    });
    format->addAction(tr("Preview Format Changed Region"), this, [this] {
        formatCode(true);
    });
    format->addAction(tr("Configure Formatter for This Project / Language…"), this, [this] {
        languageTool("formatter");
    });
    connect(&tabs, &QTabWidget::currentChanged, this, [this] {
        hintFingerprint.clear();
        updateInsight();
    });
    insightTimer.setInterval(1200);
    connect(&insightTimer, &QTimer::timeout, this, [this] {
        updateInsight();
    });
    insightTimer.start();
}
void Window::recordNavigation() {
    if (replayNavigation || !current())
        return;
    auto *doc = current();
    const int position = doc->source->textCursor().position();
    if (navigationIndex >= 0 && navigationIndex < navigation.size() &&
        navigation[navigationIndex].document == doc && navigation[navigationIndex].position == position)
        return;
    while (navigation.size() > navigationIndex + 1)
        navigation.removeLast();
    navigation.append({doc, doc->path, position});
    if (navigation.size() > 200)
        navigation.removeFirst();
    navigationIndex = navigation.size() - 1;
}
void Window::moveNavigation(int direction) {
    if (navigation.isEmpty())
        return;
    if (navigationIndex == navigation.size() - 1 && direction < 0)
        recordNavigation();
    const int next = navigationIndex + direction;
    if (next < 0 || next >= navigation.size())
        return;
    const auto target = navigation[next];
    replayNavigation = true;
    if (target.document && tabs.indexOf(target.document) >= 0)
        tabs.setCurrentWidget(target.document);
    else if (!target.path.isEmpty())
        openFile(target.path, false);
    if (current() && (current() == target.document || current()->path == target.path)) {
        auto cursor = current()->source->textCursor();
        cursor.setPosition(qBound(0, target.position, current()->source->document()->characterCount() - 1));
        current()->source->revealLine(cursor.blockNumber());
        current()->source->setTextCursor(cursor);
        current()->source->centerCursor();
        navigationIndex = next;
    }
    replayNavigation = false;
}
void Window::updateInsight() {
    if (!breadcrumbLabel)
        return;
    auto *doc = current();
    if (!doc) {
        breadcrumbLabel->clear();
        return;
    }
    auto *editor = doc->source;
    const bool previousHighlight = editor->scopeHighlight;
    editor->scopeHighlight = QSettings().value("insight/highlightScope", false).toBool();
    editor->stickyScope = QSettings().value("insight/stickyScope", false).toBool();
    if (previousHighlight != editor->scopeHighlight)
        editor->refreshInsightDecorations();
    const auto scopes = (breadcrumbBar->isVisible() || editor->stickyScope || editor->scopeHighlight)
                            ? editor->scopeNames()
                            : QStringList{};
    breadcrumbLabel->setText((doc->path.isEmpty() ? tr("Untitled") : QFileInfo(doc->path).fileName()) +
                             "  ›  " + scopes.join("  ›  ") + tr("  [depth %1]").arg(editor->bracketDepth()));
    breadcrumbLabel->setToolTip(doc->path);
    editor->viewport()->update();
    editor->actionsAvailable = outline.enabled("actions") && outline.activeClient() &&
                               outline.activeClient()->initialized() &&
                               outline.activeClient()->supports("codeActionProvider");
    editor->requestCodeActions = [this] {
        showCodeActions();
    };
    const bool type = QSettings().value("insight/typeHints", false).toBool(),
               parameter = QSettings().value("insight/parameterHints", false).toBool();
    if ((!type && !parameter) || !outline.enabled("hints")) {
        editor->setInlayLabels({});
        return;
    }
    if (!outline.activeClient() || !outline.activeClient()->initialized() ||
        !outline.activeClient()->supports("inlayHintProvider") || doc->path.isEmpty())
        return;
    const auto stamp = doc->path + ':' + QString::number(editor->document()->revision()) + ':' +
                       QString::number(type) + QString::number(parameter);
    if (stamp == hintFingerprint)
        return;
    hintFingerprint = stamp;
    const QPointer<Document> guard(doc);
    const int revision = editor->document()->revision();
    outline.request("textDocument/inlayHint",
                    {{"textDocument", QJsonObject{{"uri", QUrl::fromLocalFile(doc->path).toString()}}},
                     {"range", textRange(editor, true)}},
                    "inlayHintProvider",
                    [this, guard, revision, type, parameter](const QJsonObject &response) {
                        if (!guard || current() != guard || guard->source->document()->revision() != revision)
                            return;
                        QJsonArray hints;
                        for (const auto &v : response.value("result").toArray()) {
                            const int kind = v.toObject().value("kind").toInt();
                            if ((kind == 1 && type) || (kind == 2 && parameter) || (!kind && type)) {
                                hints.append(v);
                                if (hints.size() >= 400)
                                    break;
                            }
                        }
                        guard->source->setInlayLabels(hints);
                    });
}
void Window::showLocations(const QJsonValue &value, const QString &title, bool peek) {
    const auto entries = value.isArray() ? value.toArray() : QJsonArray{value};
    auto *panel = new QDialog(this);
    panel->setAttribute(Qt::WA_DeleteOnClose);
    panel->setWindowTitle(title);
    panel->resize(850, 500);
    auto *layout = new QVBoxLayout(panel);
    auto *rows = new QListWidget(panel);
    layout->addWidget(rows);
    auto *text = new QPlainTextEdit(panel);
    text->setReadOnly(true);
    text->setFont(codeFont());
    if (peek)
        layout->addWidget(text);
    else
        text->hide();
    for (const auto &v : entries) {
        auto location = v.toObject();
        if (location.contains("location"))
            location = location.value("location").toObject();
        const bool link = location.contains("targetUri");
        const auto uri = QUrl(location.value(link ? "targetUri" : "uri").toString());
        if (!uri.isLocalFile())
            continue;
        const auto range = location.value(link ? "targetSelectionRange" : "range").toObject();
        auto *item = new QListWidgetItem(QString("%1:%2  %3")
                                             .arg(uri.toLocalFile())
                                             .arg(range.value("start").toObject().value("line").toInt() + 1)
                                             .arg(v.toObject().value("name").toString()),
                                         rows);
        item->setData(Qt::UserRole, QJsonObject{{"uri", uri.toString()}, {"range", range}});
    }
    connect(rows, &QListWidget::currentItemChanged, panel, [this, text](QListWidgetItem *item) {
        if (!item)
            return;
        const auto location = item->data(Qt::UserRole).toJsonObject();
        const auto path = QUrl(location.value("uri").toString()).toLocalFile();
        QString source;
        for (int i = 0; i < tabs.count(); ++i) {
            auto *d = static_cast<Document *>(tabs.widget(i));
            if (d->path == QFileInfo(path).canonicalFilePath()) {
                source = d->source->toPlainText();
                break;
            }
        }
        if (source.isNull()) {
            QFile f(path);
            if (f.size() <= 2 * 1024 * 1024 && f.open(QIODevice::ReadOnly))
                source = QString::fromUtf8(f.readAll());
        }
        text->setPlainText(source);
        const int line = location.value("range").toObject().value("start").toObject().value("line").toInt();
        const auto block = text->document()->findBlockByNumber(line);
        if (block.isValid()) {
            text->setTextCursor(QTextCursor(block));
            text->centerCursor();
        }
    });
    connect(rows, &QListWidget::itemActivated, panel, [this](QListWidgetItem *item) {
        recordNavigation();
        displayDefinition(item->data(Qt::UserRole).toJsonObject());
    });
    if (rows->count())
        rows->setCurrentRow(0);
    else
        layout->addWidget(new QLabel(tr("No locations were returned."), panel));
    panel->show();
}
void Window::languageTool(const QString &tool) {
    auto *doc = current();
    if (tool == "associate") {
        bool ok;
        auto ext = QInputDialog::getText(this, tr("Extension Association"), tr("Extension without dot"),
                                         QLineEdit::Normal, {}, &ok)
                       .trimmed()
                       .toLower();
        if (!ok || !QRegularExpression("^[a-z0-9_-]{1,32}$").match(ext).hasMatch())
            return;
        QStringList profiles;
        for (const auto &p : languageServerPresets())
            profiles.append(p.key);
        profiles.removeDuplicates();
        auto key = QInputDialog::getItem(this, tr("Server Profile"),
                                         tr("Profile key; empty removes association"), profiles, 0, true, &ok)
                       .trimmed();
        if (ok) {
            if (key.isEmpty())
                QSettings().remove("lsp/extensions/" + ext);
            else
                QSettings().setValue("lsp/extensions/" + ext, key);
            outlineKind.clear();
            scheduleLanguageServer();
        }
        return;
    }
    if (!doc)
        return;
    if (tool == "nextDiagnostic" || tool == "previousDiagnostic") {
        QList<QPair<int, int>> positions;
        for (const auto &v : currentDiagnostics) {
            const auto p = v.toObject().value("range").toObject().value("start").toObject();
            positions.append({p.value("line").toInt(), p.value("character").toInt()});
        }
        std::sort(positions.begin(), positions.end());
        if (positions.isEmpty())
            return;
        const QPair<int, int> here{doc->source->textCursor().blockNumber(),
                                   doc->source->textCursor().positionInBlock()};
        auto target = tool == "nextDiagnostic" ? positions.first() : positions.last();
        if (tool == "nextDiagnostic") {
            for (const auto &p : positions)
                if (p > here) {
                    target = p;
                    break;
                }
        } else
            for (auto i = positions.crbegin(); i != positions.crend(); ++i)
                if (*i < here) {
                    target = *i;
                    break;
                }
        navigatePosition(target.first, target.second);
        return;
    }
    if (tool == "projectServer" || tool == "formatter") {
        const auto rootKey = QString::fromUtf8(serverRoot(doc).toUtf8().toHex());
        const auto key = tool == "projectServer" ? "lsp/projects/" + rootKey + "/" + serverKey(doc)
                                                 : "formatters/" + rootKey + "/" + doc->language;
        bool ok;
        const auto command = QInputDialog::getText(
            this, tr("Project Tool Command"),
            tool == "formatter" ? tr("Formatter executable and arguments. Reads stdin, writes formatted "
                                     "UTF-8 to stdout. Empty = LSP.")
                                : tr("Language server executable and arguments. Empty = global profile."),
            QLineEdit::Normal, QSettings().value(key).toString(), &ok);
        if (ok) {
            if (command.trimmed().isEmpty())
                QSettings().remove(key);
            else
                QSettings().setValue(key, command.trimmed());
            if (tool == "projectServer") {
                if (outline.activeClient())
                    outline.activeClient()->stop();
                startLanguageServer(false);
            }
        }
        return;
    }
    if (tool == "validate") {
        QString command = QSettings()
                              .value("lsp/projects/" + QString::fromUtf8(serverRoot(doc).toUtf8().toHex()) +
                                         "/" + serverKey(doc),
                                     QSettings().value("lsp/" + serverKey(doc)))
                              .toString();
        if (command.isEmpty())
            for (const auto &p : languageServerPresets())
                if (p.key == serverKey(doc))
                    command = p.command;
        const auto args = QProcess::splitCommand(command);
        const auto token = args.value(0);
        const auto program = QFileInfo(token).isAbsolute()
                                 ? token
                                 : QStandardPaths::findExecutable(token, languageServerPaths());
        QMessageBox::information(
            this, tr("Server Configuration Check"),
            tr("Profile: %1\nRoot: %2\nCommand: %3\nExecutable: %4\nExists: %5\nState: %6")
                .arg(serverKey(doc), serverRoot(doc), command, program,
                     QFileInfo(program).isFile() ? "Yes" : "No",
                     outline.activeClient() ? outline.activeClient()->lastState : "Not started"));
        return;
    }
    if (tool == "report") {
        QJsonArray clients;
        const auto snapshot = outline.clients();
        for (auto i = snapshot.cbegin(); i != snapshot.cend(); ++i)
            clients.append(QJsonObject{{"profileAndRoot", i.key()},
                                       {"state", i.value()->lastState},
                                       {"pid", double(i.value()->processId())},
                                       {"lastResponseMs", double(i.value()->lastLatency)},
                                       {"capabilities", i.value()->serverCapabilities()}});
        QDialog report(this);
        report.setWindowTitle(tr("Review LSP Diagnostic Report"));
        report.resize(800, 500);
        QVBoxLayout layout(&report);
        QPlainTextEdit text;
        text.setPlainText(QString::fromUtf8(QJsonDocument(QJsonObject{{"servers", clients}}).toJson()));
        layout.addWidget(&text);
        QDialogButtonBox buttons(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
        layout.addWidget(&buttons);
        connect(&buttons, &QDialogButtonBox::accepted, &report, &QDialog::accept);
        connect(&buttons, &QDialogButtonBox::rejected, &report, &QDialog::reject);
        if (report.exec() == QDialog::Accepted) {
            const auto path = QFileDialog::getSaveFileName(this, tr("Save Report"), "lsp-report.json");
            if (!path.isEmpty()) {
                QSaveFile f(path);
                const auto bytes = text.toPlainText().toUtf8();
                if (!f.open(QIODevice::WriteOnly) || f.write(bytes) != bytes.size() || !f.commit())
                    problem(f.errorString());
            }
        }
        return;
    }
    if (tool == "actions" || tool == "missingImport") {
        showCodeActions(tool == "missingImport" ? "quickfix" : QString());
        return;
    }
    if (tool == "extractFunction" || tool == "extractVariable") {
        showCodeActions("refactor.extract");
        return;
    }
    if (tool == "fixAll") {
        showCodeActions("source.fixAll");
        return;
    }
    if (tool == "imports") {
        showCodeActions("source.organizeImports");
        return;
    }
    if (!outline.enabled("navigation")) {
        problem(tr("Navigation is disabled for this server profile."));
        return;
    }
    refreshOutline(false);
    const auto base =
        QJsonObject{{"textDocument", QJsonObject{{"uri", QUrl::fromLocalFile(doc->path).toString()}}},
                    {"position", positionOf(doc->source)}};
    const QPointer<Document> guard(doc);
    const auto fail = [this](const QJsonObject &r) {
        if (!r.contains("error"))
            return false;
        problem(r.value("error").toObject().value("message").toString());
        return true;
    };
    if (QStringList{"incoming", "outgoing", "parents", "children"}.contains(tool)) {
        const bool calls = tool == "incoming" || tool == "outgoing";
        outline.request(
            calls ? "textDocument/prepareCallHierarchy" : "textDocument/prepareTypeHierarchy", base,
            calls ? "callHierarchyProvider" : "typeHierarchyProvider",
            [this, guard, calls, tool, fail](const QJsonObject &r) {
                if (!guard || current() != guard || fail(r))
                    return;
                const auto entries = r.value("result").toArray();
                if (entries.isEmpty()) {
                    problem(tr("No hierarchy item at the cursor."));
                    return;
                }
                const auto method =
                    calls
                        ? (tool == "incoming" ? "callHierarchy/incomingCalls" : "callHierarchy/outgoingCalls")
                        : (tool == "parents" ? "typeHierarchy/supertypes" : "typeHierarchy/subtypes");
                auto *panel = new QDialog(this);
                panel->setAttribute(Qt::WA_DeleteOnClose);
                panel->setWindowTitle(tool);
                panel->resize(800, 500);
                auto *layout = new QVBoxLayout(panel);
                auto *tree = new QTreeWidget(panel);
                tree->setHeaderLabels({tr("Symbol"), tr("File")});
                layout->addWidget(tree);
                const auto append = [tree](const QJsonObject &entry, QTreeWidgetItem *parent, int depth) {
                    auto *row = new QTreeWidgetItem(
                        {entry.value("name").toString(), QUrl(entry.value("uri").toString()).toLocalFile()});
                    row->setData(0, Qt::UserRole, entry);
                    row->setData(0, Qt::UserRole + 1, depth);
                    row->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
                    if (parent)
                        parent->addChild(row);
                    else
                        tree->addTopLevelItem(row);
                };
                for (const auto &entry : entries)
                    append(entry.toObject(), nullptr, 0);
                connect(tree, &QTreeWidget::itemExpanded, panel,
                        [this, tree, append, method, tool, guard](QTreeWidgetItem *row) {
                            if (!guard || current() != guard)
                                return;
                            const int depth = row->data(0, Qt::UserRole + 1).toInt();
                            if (depth >= 20 || row->data(0, Qt::UserRole + 2).toBool())
                                return;
                            row->setData(0, Qt::UserRole + 2, true);
                            const QPointer<QTreeWidget> safe(tree);
                            const auto item = row->data(0, Qt::UserRole).toJsonObject();
                            outline.request(
                                method, {{"item", item}}, {},
                                [this, safe, row, append, tool, guard, depth](const QJsonObject &answer) {
                                    if (!safe || !guard || current() != guard)
                                        return;
                                    if (answer.contains("error")) {
                                        row->setToolTip(
                                            0, answer.value("error").toObject().value("message").toString());
                                        return;
                                    }
                                    int n = 0;
                                    for (const auto &v : answer.value("result").toArray()) {
                                        if (++n > 300)
                                            break;
                                        auto child = v.toObject();
                                        if (tool == "incoming")
                                            child = child.value("from").toObject();
                                        if (tool == "outgoing")
                                            child = child.value("to").toObject();
                                        append(child, row, depth + 1);
                                    }
                                    row->setChildIndicatorPolicy(row->childCount()
                                                                     ? QTreeWidgetItem::ShowIndicator
                                                                     : QTreeWidgetItem::DontShowIndicator);
                                });
                        });
                connect(tree, &QTreeWidget::itemActivated, panel, [this](QTreeWidgetItem *row) {
                    auto item = row->data(0, Qt::UserRole).toJsonObject();
                    item.insert("range", item.value("selectionRange"));
                    recordNavigation();
                    displayDefinition(item);
                });
                panel->show();
                if (tree->topLevelItemCount())
                    tree->topLevelItem(0)->setExpanded(true);
            });
        return;
    }
    auto params = base;
    QString method, capability;
    if (tool == "peekReferences") {
        method = "textDocument/references";
        capability = "referencesProvider";
        params.insert("context", QJsonObject{{"includeDeclaration", true}});
    } else if (tool == "implementation") {
        method = "textDocument/implementation";
        capability = "implementationProvider";
    } else if (tool == "declaration") {
        method = "textDocument/declaration";
        capability = "declarationProvider";
    } else {
        method = "textDocument/definition";
        capability = "definitionProvider";
    }
    outline.request(method, params, capability, [this, guard, tool, fail](const QJsonObject &r) {
        if (!guard || current() != guard || fail(r))
            return;
        if (tool.startsWith("peek"))
            showLocations(r.value("result"), tool, true);
        else {
            recordNavigation();
            displayDefinition(r.value("result"));
        }
    });
}
void Window::showCodeActions(const QString &kind) {
    auto *doc = current();
    if (!doc || doc->path.isEmpty())
        return;
    if (!outline.enabled("actions")) {
        problem(tr("Code actions are disabled for this profile."));
        return;
    }
    refreshOutline(false);
    const auto range = textRange(doc->source);
    QJsonArray diagnostics;
    const int first = range.value("start").toObject().value("line").toInt(),
              last = range.value("end").toObject().value("line").toInt();
    for (const auto &v : currentDiagnostics) {
        const int line =
            v.toObject().value("range").toObject().value("start").toObject().value("line").toInt();
        if (first <= line && line <= last)
            diagnostics.append(v);
    }
    QJsonObject context{{"diagnostics", diagnostics}, {"triggerKind", 1}};
    if (!kind.isEmpty())
        context.insert("only", QJsonArray{kind});
    const QPointer<Document> guard(doc);
    const int revision = doc->source->document()->revision();
    outline.request("textDocument/codeAction",
                    {{"textDocument", QJsonObject{{"uri", QUrl::fromLocalFile(doc->path).toString()}}},
                     {"range", range},
                     {"context", context}},
                    "codeActionProvider", [this, guard, revision](const QJsonObject &r) {
                        if (!guard || current() != guard || guard->source->document()->revision() != revision)
                            return;
                        if (r.contains("error")) {
                            problem(r.value("error").toObject().value("message").toString());
                            return;
                        }
                        const auto actions = r.value("result").toArray();
                        if (actions.isEmpty()) {
                            problem(tr("No actions returned for this selection. Support depends on the "
                                       "server and selected code."));
                            return;
                        }
                        QDialog dialog(this);
                        dialog.setWindowTitle(tr("Available Code Actions"));
                        dialog.resize(650, 380);
                        QVBoxLayout layout(&dialog);
                        QListWidget list;
                        layout.addWidget(&list);
                        for (const auto &v : actions) {
                            const auto a = v.toObject();
                            auto *row = new QListWidgetItem(a.value("title").toString(), &list);
                            row->setData(Qt::UserRole, a);
                            if (a.contains("disabled")) {
                                row->setFlags(row->flags() & ~Qt::ItemIsEnabled);
                                row->setToolTip(a.value("disabled").toObject().value("reason").toString());
                            }
                        }
                        QDialogButtonBox buttons(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
                        layout.addWidget(&buttons);
                        connect(&buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
                        connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
                        connect(&list, &QListWidget::itemDoubleClicked, &dialog, [&dialog] {
                            dialog.accept();
                        });
                        list.setCurrentRow(0);
                        if (dialog.exec() == QDialog::Accepted && list.currentItem() &&
                            list.currentItem()->flags().testFlag(Qt::ItemIsEnabled) && guard &&
                            current() == guard && guard->source->document()->revision() == revision)
                            chooseCodeAction(list.currentItem()->data(Qt::UserRole).toJsonObject());
                    });
}
void Window::chooseCodeAction(const QJsonObject &action) {
    if (action.contains("disabled"))
        return;
    if (action.contains("edit")) {
        if (!previewRename({{"result", action.value("edit")}}) || !action.contains("command"))
            return;
    }
    if (action.contains("command")) {
        auto command = action.value("command").isString() ? action : action.value("command").toObject();
        if (QMessageBox::question(this, tr("Run Language Server Command"),
                                  tr("Run %1? This command is executed by the language server.")
                                      .arg(command.value("command").toString())) != QMessageBox::Yes)
            return;
        outline.request(
            "workspace/executeCommand",
            {{"command", command.value("command")}, {"arguments", command.value("arguments").toArray()}},
            "executeCommandProvider", [this](const QJsonObject &r) {
                if (r.contains("error"))
                    problem(r.value("error").toObject().value("message").toString());
                else
                    statusBar()->showMessage(tr("Server command completed."), 4000);
            });
        return;
    }
    if (action.contains("data") && !action.value("myedResolved").toBool()) {
        outline.request("codeAction/resolve", action, "codeActionProvider", [this](const QJsonObject &r) {
            if (r.contains("error")) {
                problem(r.value("error").toObject().value("message").toString());
                return;
            }
            auto resolved = r.value("result").toObject();
            resolved.insert("myedResolved", true);
            chooseCodeAction(resolved);
        });
        return;
    }
    problem(tr("This action did not provide an edit or executable command."));
}
void Window::previewText(Document *doc, const QString &before, const QString &after, const QString &title) {
    const QPointer<Document> guard(doc);
    if (before == after) {
        statusBar()->showMessage(tr("No changes."), 4000);
        return;
    }
    QDialog dialog(this);
    dialog.setWindowTitle(title);
    dialog.resize(1100, 600);
    QVBoxLayout layout(&dialog);
    auto *split = new QSplitter(&dialog);
    layout.addWidget(split);
    auto *left = new QPlainTextEdit(before, split);
    auto *right = new QPlainTextEdit(after, split);
    left->setReadOnly(true);
    right->setReadOnly(true);
    left->setFont(codeFont());
    right->setFont(codeFont());
    auto option = left->document()->defaultTextOption();
    option.setFlags(option.flags() | QTextOption::ShowTabsAndSpaces);
    left->document()->setDefaultTextOption(option);
    right->document()->setDefaultTextOption(option);
    const auto oldLines = before.split('\n'), newLines = after.split('\n');
    const auto colorLines = [](QPlainTextEdit *edit, const QStringList &own, const QStringList &peer,
                               QColor color) {
        QList<QTextEdit::ExtraSelection> rows;
        for (int i = 0; i < own.size() && i < 15000; ++i)
            if (own.value(i) != peer.value(i)) {
                QTextEdit::ExtraSelection s;
                s.cursor = QTextCursor(edit->document()->findBlockByNumber(i));
                s.format.setProperty(QTextFormat::FullWidthSelection, true);
                s.format.setBackground(color);
                rows.append(s);
            }
        edit->setExtraSelections(rows);
    };
    colorLines(left, oldLines, newLines, QColor(150, 40, 40, 70));
    colorLines(right, newLines, oldLines, QColor(40, 150, 70, 70));
    QDialogButtonBox buttons(QDialogButtonBox::Apply | QDialogButtonBox::Cancel);
    layout.addWidget(&buttons);
    connect(buttons.button(QDialogButtonBox::Apply), &QPushButton::clicked, &dialog, &QDialog::accept);
    connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() == QDialog::Accepted) {
        if (!guard || guard->source->isReadOnly() || guard->source->toPlainText() != before) {
            problem(tr("The source changed while previewing. Run the command again."));
            return;
        }
        auto cursor = guard->source->textCursor();
        cursor.beginEditBlock();
        cursor.select(QTextCursor::Document);
        cursor.insertText(after);
        cursor.endEditBlock();
    }
}
void Window::formatCode(bool changedOnly) {
    auto *doc = current();
    if (!doc || doc->source->isReadOnly())
        return;
    if (!outline.enabled("formatting")) {
        problem(tr("Formatting is disabled for this profile."));
        return;
    }
    const auto before = doc->source->toPlainText();
    if (before.size() > 2 * 1024 * 1024) {
        problem(tr("Formatting preview is limited to 2 MiB of text."));
        return;
    }
    const QPointer<Document> guard(doc);
    auto range = textRange(doc->source, true);
    if (changedOnly) {
        const auto saved = doc->savedContent().split('\n'), lines = before.split('\n');
        int first = 0, last = lines.size() - 1, oldLast = saved.size() - 1;
        while (first <= last && first <= oldLast && lines[first] == saved[first])
            ++first;
        while (last >= first && oldLast >= first && lines[last] == saved[oldLast]) {
            --last;
            --oldLast;
        }
        if (first > last) {
            statusBar()->showMessage(tr("No changed lines to format."), 4000);
            return;
        }
        range = {{"start", QJsonObject{{"line", first}, {"character", 0}}},
                 {"end", QJsonObject{{"line", last}, {"character", lines[last].size()}}}};
    }
    const auto command =
        QSettings()
            .value("formatters/" + QString::fromUtf8(serverRoot(doc).toUtf8().toHex()) + "/" + doc->language)
            .toString();
    if (!command.isEmpty()) {
        if (changedOnly) {
            problem(tr("Changed-region formatting requires an LSP range formatter. The configured stdin "
                       "formatter handles whole documents."));
            return;
        }
        auto args = QProcess::splitCommand(command);
        if (args.isEmpty())
            return;
        auto program = args.takeFirst();
        auto *process = new QProcess(this);
        process->setWorkingDirectory(serverRoot(doc));
        auto output = std::make_shared<QByteArray>(), errors = std::make_shared<QByteArray>();
        auto settled = std::make_shared<bool>(false);
        connect(process, &QProcess::started, process, [process, before] {
            process->write(before.toUtf8());
            process->closeWriteChannel();
        });
        connect(process, &QProcess::readyReadStandardOutput, process, [process, output] {
            output->append(process->readAllStandardOutput());
            if (output->size() > 4 * 1024 * 1024)
                process->kill();
        });
        connect(process, &QProcess::readyReadStandardError, process, [process, errors] {
            *errors = (*errors + process->readAllStandardError()).right(8192);
        });
        connect(process, &QProcess::errorOccurred, this, [this, process, settled](QProcess::ProcessError e) {
            if (e == QProcess::FailedToStart && !*settled) {
                *settled = true;
                problem(process->errorString());
                process->deleteLater();
            }
        });
        connect(
            process, &QProcess::finished, this,
            [this, process, output, errors, guard, before, settled](int code, QProcess::ExitStatus state) {
                if (*settled)
                    return;
                *settled = true;
                output->append(process->readAllStandardOutput());
                process->deleteLater();
                if (!guard)
                    return;
                if (code || state != QProcess::NormalExit || output->size() > 4 * 1024 * 1024) {
                    problem(tr("Formatter failed or exceeded its output/time limit.\n") +
                            QString::fromUtf8(*errors));
                    return;
                }
                QStringDecoder decode(QStringDecoder::Utf8);
                const auto after = QString(decode(*output));
                if (decode.hasError() || after.contains(QChar::Null)) {
                    problem(tr("Formatter returned invalid UTF-8."));
                    return;
                }
                if (guard->source->toPlainText() != before) {
                    problem(tr("Source changed while formatting."));
                    return;
                }
                previewText(guard, before, after, tr("Preview Formatting"));
            });
        QTimer::singleShot(15000, process, [process] {
            if (process->state() != QProcess::NotRunning)
                process->kill();
        });
        process->start(program, args);
        return;
    }
    if (doc->path.isEmpty()) {
        problem(tr("Save the file before requesting LSP formatting."));
        return;
    }
    refreshOutline(false);
    QJsonObject params{
        {"textDocument", QJsonObject{{"uri", QUrl::fromLocalFile(doc->path).toString()}}},
        {"options", QJsonObject{{"tabSize", QSettings().value("editor/indentWidth", 4).toInt()},
                                {"insertSpaces", QSettings().value("editor/indentSpaces", true).toBool()}}}};
    if (changedOnly)
        params.insert("range", range);
    outline.request(changedOnly ? "textDocument/rangeFormatting" : "textDocument/formatting", params,
                    changedOnly ? "documentRangeFormattingProvider" : "documentFormattingProvider",
                    [this, guard, before](const QJsonObject &r) {
                        if (!guard || guard->source->toPlainText() != before)
                            return;
                        if (r.contains("error")) {
                            problem(r.value("error").toObject().value("message").toString());
                            return;
                        }
                        const auto changes = QJsonObject{
                            {QUrl::fromLocalFile(guard->path).toString(), r.value("result").toArray()}};
                        previewRename({{"result", QJsonObject{{"changes", changes}}}});
                    });
}
void Window::showWorkspaceSymbols() {
    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("Symbols Across Running Projects"));
    dialog->resize(900, 500);
    auto *layout = new QVBoxLayout(dialog);
    auto *query = new QLineEdit(dialog);
    query->setPlaceholderText(tr("Symbol query — Enter to search every running server"));
    layout->addWidget(query);
    auto *rows = new QListWidget(dialog);
    layout->addWidget(rows);
    auto *feedback = new QLabel(dialog);
    layout->addWidget(feedback);
    auto generation = std::make_shared<int>(0);
    connect(query, &QLineEdit::returnPressed, dialog, [this, rows, query, dialog, feedback, generation] {
        rows->clear();
        const int token = ++*generation;
        const auto term = query->text().trimmed();
        if (term.size() < 2) {
            feedback->setText(tr("Enter at least two characters."));
            return;
        }
        const QPointer<QDialog> safe(dialog);
        const auto clients = outline.clients();
        auto pending = std::make_shared<int>(0);
        for (auto *client : clients)
            if (client->initialized() && client->supports("workspaceSymbolProvider")) {
                ++*pending;
                client->request(
                    "workspace/symbol", {{"query", term}}, "workspaceSymbolProvider",
                    [this, safe, rows, feedback, generation, token, pending, term](const QJsonObject &r) {
                        if (!safe || token != *generation)
                            return;
                        --*pending;
                        for (const auto &v : r.value("result").toArray()) {
                            if (rows->count() >= 3000)
                                break;
                            const auto entry = v.toObject(), location = entry.value("location").toObject();
                            if (!location.contains("range"))
                                continue;
                            auto *row =
                                new QListWidgetItem(entry.value("name").toString() + "  ·  " +
                                                        QUrl(location.value("uri").toString()).toLocalFile(),
                                                    rows);
                            row->setData(Qt::UserRole, location);
                            row->setData(Qt::UserRole + 1,
                                         SearchUtilities::fuzzyScore(entry.value("name").toString(), term));
                        }
                        QList<QListWidgetItem *> sorted;
                        while (rows->count())
                            sorted.append(rows->takeItem(0));
                        std::stable_sort(sorted.begin(), sorted.end(), [](auto *a, auto *b) {
                            return a->data(Qt::UserRole + 1).toInt() > b->data(Qt::UserRole + 1).toInt();
                        });
                        for (auto *row : sorted)
                            rows->addItem(row);
                        feedback->setText(
                            tr("%1 results · %2 requests pending").arg(rows->count()).arg(*pending));
                    },
                    false);
            }
        if (!*pending)
            feedback->setText(tr("No running server supports workspace symbol search. Start the relevant "
                                 "projects' servers first."));
    });
    connect(rows, &QListWidget::itemActivated, dialog, [this](QListWidgetItem *row) {
        recordNavigation();
        displayDefinition(row->data(Qt::UserRole).toJsonObject());
    });
    dialog->show();
    query->setFocus();
}
void Window::configureLanguageFeatures() {
    QString key = outline.selectedKey;
    if (key.isEmpty() && current())
        key = serverKey(current());
    if (key.isEmpty())
        return;
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Features — %1").arg(key));
    QVBoxLayout layout(&dialog);
    QMap<QString, QCheckBox *> options;
    for (const auto &feature : {"completion", "diagnostics", "hover", "signature", "symbols", "navigation",
                                "actions", "formatting", "hints"}) {
        auto *check = new QCheckBox(feature, &dialog);
        check->setChecked(QSettings().value("lsp/features/" + key + "/" + feature, true).toBool());
        layout.addWidget(check);
        options.insert(feature, check);
    }
    QDialogButtonBox buttons(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    layout.addWidget(&buttons);
    connect(&buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() == QDialog::Accepted) {
        for (auto i = options.cbegin(); i != options.cend(); ++i)
            QSettings().setValue("lsp/features/" + key + "/" + i.key(), i.value()->isChecked());
        if (!outline.enabled("diagnostics")) {
            problems.clear();
            currentDiagnostics = {};
        }
        if (!outline.enabled("symbols"))
            renderSymbols({});
        hintFingerprint.clear();
        updateInsight();
    }
}
void Window::showServerDashboard() {
    if (auto *existing = findChild<QDialog *>("ServerDashboard")) {
        existing->show();
        existing->raise();
        existing->activateWindow();
        return;
    }
    auto *dialog = new QDialog(this);
    dialog->setObjectName("ServerDashboard");
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("Language Server Dashboard"));
    dialog->resize(1180, 650);
    auto *layout = new QVBoxLayout(dialog);
    auto *filter = new QLineEdit(dialog);
    filter->setPlaceholderText(tr("Filter servers or project roots…"));
    layout->addWidget(filter);
    auto *rows = new QTreeWidget(dialog);
    rows->setHeaderLabels({tr("Profile"), tr("Project Root"), tr("State"), tr("PID"), tr("Response ms"),
                           tr("Pending"), tr("Timeouts"), tr("Retries")});
    layout->addWidget(rows);
    auto *details = new QPlainTextEdit(dialog);
    details->setReadOnly(true);
    details->setMaximumHeight(210);
    layout->addWidget(details);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    auto *restart = buttons->addButton(tr("Restart"), QDialogButtonBox::ActionRole);
    auto *stop = buttons->addButton(tr("Stop"), QDialogButtonBox::ActionRole);
    auto *cancel = buttons->addButton(tr("Cancel Completion"), QDialogButtonBox::ActionRole);
    auto *progress = buttons->addButton(tr("Cancel Progress"), QDialogButtonBox::ActionRole);
    auto *block = buttons->addButton(tr("Disable for Project"), QDialogButtonBox::ActionRole);
    auto *exportHealth = buttons->addButton(tr("Export Health…"), QDialogButtonBox::ActionRole);
    layout->addWidget(buttons);
    const auto selected = [this, rows]() -> OutlineClient * {
        return rows->currentItem()
                   ? outline.clients().value(rows->currentItem()->data(0, Qt::UserRole).toString())
                   : nullptr;
    };
    const auto blockKey = [rows] {
        const auto identity =
            rows->currentItem() ? rows->currentItem()->data(0, Qt::UserRole).toString() : QString();
        return "lsp/blockedRoots/" + QString::fromUtf8(identity.section('\n', 1).toUtf8().toHex()) + "/" +
               identity.section('\n', 0, 0);
    };
    const auto detail = [selected, details, block, blockKey] {
        if (auto *client = selected()) {
            details->setPlainText(QString::fromUtf8(QJsonDocument(client->health()).toJson()));
            block->setText(QSettings().value(blockKey(), false).toBool()
                               ? QObject::tr("Enable for Project")
                               : QObject::tr("Disable for Project"));
        } else
            details->clear();
    };
    const auto update = [this, rows, filter, detail] {
        const auto selection =
            rows->currentItem() ? rows->currentItem()->data(0, Qt::UserRole).toString() : QString();
        const QSignalBlocker blocker(rows);
        rows->clear();
        const auto clients = outline.clients();
        for (auto i = clients.cbegin(); i != clients.cend(); ++i) {
            if (!i.key().contains(filter->text(), Qt::CaseInsensitive))
                continue;
            auto *c = i.value();
            const auto health = c->health();
            const auto key = "lsp/blockedRoots/" +
                             QString::fromUtf8(i.key().section('\n', 1).toUtf8().toHex()) + "/" +
                             i.key().section('\n', 0, 0);
            auto *row = new QTreeWidgetItem(
                rows,
                {i.key().section('\n', 0, 0), i.key().section('\n', 1),
                 QSettings().value(key, false).toBool() ? QObject::tr("Disabled for project") : c->lastState,
                 QString::number(c->processId()), QString::number(c->lastLatency),
                 QString::number(health.value("pending").toInt()),
                 QString::number(health.value("timeouts").toInt()),
                 QString::number(health.value("retries").toInt())});
            row->setData(0, Qt::UserRole, i.key());
            if (i.key() == selection)
                rows->setCurrentItem(row);
        }
        if (!rows->currentItem() && rows->topLevelItemCount())
            rows->setCurrentItem(rows->topLevelItem(0));
        detail();
    };
    connect(rows, &QTreeWidget::currentItemChanged, dialog, detail);
    connect(filter, &QLineEdit::textChanged, dialog, update);
    connect(restart, &QPushButton::clicked, dialog, [selected, blockKey, update] {
        if (auto *c = selected()) {
            if (QSettings().value(blockKey(), false).toBool())
                return;
            c->resetRetryBudget();
            c->restart();
            update();
        }
    });
    connect(stop, &QPushButton::clicked, dialog, [selected, update] {
        if (auto *c = selected())
            c->stop();
        update();
    });
    connect(cancel, &QPushButton::clicked, dialog, [selected, update] {
        if (auto *c = selected())
            c->cancelInteractiveRequests();
        update();
    });
    connect(progress, &QPushButton::clicked, dialog, [selected] {
        if (auto *c = selected())
            c->cancelProgress();
    });
    connect(block, &QPushButton::clicked, dialog, [selected, blockKey, update] {
        if (auto *c = selected()) {
            const bool disabled = !QSettings().value(blockKey(), false).toBool();
            QSettings().setValue(blockKey(), disabled);
            if (disabled)
                c->stop();
            update();
        }
    });
    connect(exportHealth, &QPushButton::clicked, dialog, [this, dialog] {
        const auto path =
            QFileDialog::getSaveFileName(dialog, tr("Export Server Health (contains project paths)"),
                                         "language-server-health.json", tr("JSON (*.json)"));
        if (path.isEmpty())
            return;
        QJsonArray values;
        const auto clients = outline.clients();
        for (auto i = clients.cbegin(); i != clients.cend(); ++i) {
            auto value = i.value()->health();
            value.insert("projectRoot", i.key().section('\n', 1));
            values.append(value);
        }
        QSaveFile file(path);
        const auto bytes = QJsonDocument(values).toJson();
        if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit())
            problem(tr("Could not save server health report."));
    });
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::close);
    auto *timer = new QTimer(dialog);
    timer->setInterval(1000);
    connect(timer, &QTimer::timeout, dialog, [dialog, update] {
        if (dialog->isVisible())
            update();
    });
    timer->start();
    update();
    dialog->show();
}
