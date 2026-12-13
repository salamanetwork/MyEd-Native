#include "dap_client.hpp"
#include "project_preferences.hpp"
#include "recovery_store.hpp"
#include "window.hpp"
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStatusBar>
#include <QVBoxLayout>

static QJsonValue expandDebugValue(const QJsonValue &value, const QString &root, const QString &file) {
    if (value.isString()) {
        auto text = value.toString();
        return text.replace("${workspaceFolder}", root).replace("${file}", file);
    }
    if (value.isArray()) {
        QJsonArray array;
        for (const auto &v : value.toArray())
            array.append(expandDebugValue(v, root, file));
        return array;
    }
    if (value.isObject()) {
        auto object = value.toObject();
        for (auto i = object.begin(); i != object.end(); ++i)
            i.value() = expandDebugValue(i.value(), root, file);
        return object;
    }
    return value;
}
void Window::addDebugTools(QMenu *tools) {
    auto *menu = tools->addMenu(tr("Debugger (DAP)"));
    menu->addAction(tr("Configure Project Debug Adapter…"), this, [this] {
        configureDebug();
    });
    menu->addAction(tr("Launch Debug Session"), QKeySequence("Ctrl+Alt+F5"), this, [this] {
        startDebug(false);
    });
    menu->addAction(tr("Attach to Process…"), this, [this] {
        startDebug(true);
    });
    menu->addAction(tr("Debug Panel"), this, [this] {
        const bool wasVisible=debugDock&&debugDock->isVisible();
        showDebugPanel();
        debugDock->setVisible(!wasVisible);
        if(!wasVisible)debugDock->raise();
    });
    for (const auto &item : QList<QPair<QString, QString>>{{"Continue", "continue"},
                                                           {"Step Over", "next"},
                                                           {"Step Into", "stepIn"},
                                                           {"Step Out", "stepOut"},
                                                           {"Pause", "pause"},
                                                           {"Disconnect / Stop", "disconnect"}})
        menu->addAction(item.first, this, [this, cmd = item.second] {
            debugCommand(cmd);
        });
    menu->addAction(tr("Toggle Breakpoint"), QKeySequence("Ctrl+Alt+F9"), this, [this] {
        if (current()) {
            registerDebugDocument(current());
            if (current()->source->breakpointActivated)
                current()->source->breakpointActivated(current()->source->textCursor().blockNumber());
        }
    });
    menu->addAction(tr("Edit Breakpoint / Logpoint…"), this, [this] {
        auto *doc = current();
        if (!doc || doc->path.isEmpty())
            return;
        const int line = doc->source->textCursor().blockNumber() + 1;
        auto map = QSettings().value("debug/breakpoints").toMap();
        auto list = map.value(doc->path).toList();
        int index = -1;
        QVariantMap value{{"line", line}, {"enabled", true}};
        for (int i = 0; i < list.size(); ++i)
            if (list[i].toMap().value("line").toInt() == line) {
                index = i;
                value = list[i].toMap();
                break;
            }
        QDialog dialog(this);
        dialog.setWindowTitle(tr("Breakpoint — line %1").arg(line));
        QFormLayout layout(&dialog);
        QCheckBox enabled(tr("Enabled"));
        enabled.setChecked(value.value("enabled", true).toBool());
        QLineEdit condition(value.value("condition").toString()),
            hits(value.value("hitCondition").toString()), log(value.value("logMessage").toString());
        layout.addRow(&enabled);
        layout.addRow(tr("Condition"), &condition);
        layout.addRow(tr("Hit condition"), &hits);
        layout.addRow(tr("Log message — adapter syntax"), &log);
        QDialogButtonBox buttons(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        layout.addRow(&buttons);
        connect(&buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        if (dialog.exec() != QDialog::Accepted)
            return;
        value.insert("enabled", enabled.isChecked());
        value.insert("condition", condition.text());
        value.insert("hitCondition", hits.text());
        value.insert("logMessage", log.text());
        if (index >= 0)
            list[index] = value;
        else
            list.append(value);
        map.insert(doc->path, list);
        QSettings().setValue("debug/breakpoints", map);
        registerDebugDocument(doc);
        syncBreakpoints();
    });
    menu->addAction(tr("Add Watch Expression…"), this, [this] {
        bool ok;
        const auto expression =
            QInputDialog::getText(this, tr("Watch"), tr("Expression"), QLineEdit::Normal, {}, &ok);
        if (!ok || expression.isEmpty())
            return;
        const auto key = "debug/watches/" + QString::fromUtf8(activeRoot.toUtf8().toHex());
        auto watches = QSettings().value(key).toStringList();
        if (watches.size() >= 100)
            return;
        watches.append(expression.left(4096));
        QSettings().setValue(key, watches);
        refreshDebugWatches();
    });
    menu->addAction(tr("Remove Selected Watch"), this, [this] {
        if (!debugWatches || !debugWatches->currentItem())
            return;
        const auto key = "debug/watches/" + QString::fromUtf8(debugRoot.toUtf8().toHex());
        auto watches = QSettings().value(key).toStringList();
        watches.removeAll(debugWatches->currentItem()->text(0));
        QSettings().setValue(key, watches);
        refreshDebugWatches();
    });
    menu->addAction(tr("Evaluate Expression…"), this, [this] {
        if (!debugger || !debugStopped)
            return;
        bool ok;
        const auto expression = QInputDialog::getText(this, tr("Evaluate Expression"),
                                                      tr("Expression — may execute code in the debuggee"),
                                                      QLineEdit::Normal, {}, &ok);
        if (ok && !expression.isEmpty())
            debugger->request(
                "evaluate", {{"expression", expression}, {"frameId", debugFrame}, {"context", "repl"}},
                [this](const QJsonObject &r) {
                    debugOutput->appendPlainText(r.value("success").toBool()
                                                     ? r.value("body").toObject().value("result").toString()
                                                     : r.value("message").toString());
                });
    });
    menu->addAction(tr("Set Selected Variable Value…"), this, [this] {
        if (!debugger || !debugStopped || !debugger->supports("supportsSetVariable")) {
            problem(tr("The adapter does not support setting variables, or execution is not stopped."));
            return;
        }
        auto *row = debugVariables ? debugVariables->currentItem() : nullptr;
        if (!row || row->data(0, Qt::UserRole + 1).toInt() <= 0)
            return;
        bool ok;
        const auto value = QInputDialog::getText(this, tr("Set Variable"), row->text(0), QLineEdit::Normal,
                                                 row->text(1), &ok);
        if (ok)
            debugger->request("setVariable",
                              {{"variablesReference", row->data(0, Qt::UserRole + 1).toInt()},
                               {"name", row->text(0)},
                               {"value", value}},
                              [this](const QJsonObject &r) {
                                  if (!r.value("success").toBool())
                                      problem(r.value("message").toString());
                                  else
                                      refreshDebugVariables(debugFrame);
                              });
    });
}
void Window::showDebugPanel() {
    if (debugDock)
        return;
    auto *container = new QWidget;
    auto *layout = new QVBoxLayout(container);
    debugThreads = new QComboBox(container);
    layout->addWidget(debugThreads);
    auto *split = new QSplitter(container);
    debugStack = new QTreeWidget(split);
    debugStack->setHeaderLabels({tr("Call Stack"), tr("Source")});
    debugVariables = new QTreeWidget(split);
    debugVariables->setHeaderLabels({tr("Variable"), tr("Value"), tr("Type")});
    debugWatches = new QTreeWidget(split);
    debugWatches->setHeaderLabels({tr("Watch"), tr("Value")});
    layout->addWidget(split);
    debugOutput = new QPlainTextEdit(container);
    debugOutput->setReadOnly(true);
    debugOutput->document()->setMaximumBlockCount(5000);
    layout->addWidget(debugOutput);
    auto *input = new QLineEdit(container);
    input->setPlaceholderText(tr("Debuggee stdin — Enter to send"));
    layout->addWidget(input);
    connect(input, &QLineEdit::returnPressed, this, [this, input] {
        if (debugger)
            debugger->sendInput(input->text().toUtf8() + '\n');
        input->clear();
    });
    debugDock = dock(tr("Debugger"), container, Qt::BottomDockWidgetArea);
    debugDock->setObjectName("Debugger");
    connect(debugThreads, &QComboBox::currentIndexChanged, this, [this](int i) {
        if (i >= 0 && debugStopped)
            refreshDebugStack(debugThreads->itemData(i).toInt());
    });
    connect(debugStack, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *row) {
        const auto frame = row->data(0, Qt::UserRole).toJsonObject();
        debugFrame = frame.value("id").toInt();
        const auto source = frame.value("source").toObject();
        const auto path = source.value("path").toString();
        if (!path.isEmpty()) {
            openFile(path);
            if (current() && current()->path == QFileInfo(path).canonicalFilePath()) {
                navigatePosition(frame.value("line").toInt() - 1, qMax(0, frame.value("column").toInt() - 1));
                current()->source->executionLine = frame.value("line").toInt() - 1;
                current()->source->refreshInsightDecorations();
            }
        }
        refreshDebugVariables(debugFrame);
    });
    const auto expand = [this](QTreeWidgetItem *row) {
        if (!debugger || !debugStopped || row->data(0, Qt::UserRole + 2).toBool())
            return;
        const int ref = row->data(0, Qt::UserRole).toInt();
        if (ref <= 0)
            return;
        row->setData(0, Qt::UserRole + 2, true);
        const int generation = debugGeneration, watchGeneration = debugWatchGeneration;
        QPointer<QTreeWidget> tree = row->treeWidget();
        debugger->request(
            "variables", {{"variablesReference", ref}, {"start", 0}, {"count", 500}},
            [this, row, tree, generation, watchGeneration, ref](const QJsonObject &r) {
                if (!tree || generation != debugGeneration ||
                    (tree == debugWatches && watchGeneration != debugWatchGeneration) || !debugStopped)
                    return;
                addDebugVariables(row, r.value("body").toObject().value("variables").toArray(), ref);
            });
    };
    connect(debugVariables, &QTreeWidget::itemExpanded, this, expand);
    connect(debugWatches, &QTreeWidget::itemExpanded, this, expand);
}
void Window::configureDebug() {
    const auto root =
        activeRoot.isEmpty() && current() ? QFileInfo(current()->path).absolutePath() : activeRoot;
    if (root.isEmpty()) {
        problem(tr("Open a project or saved source file first."));
        return;
    }
    const auto key = "debug/config/" + QString::fromUtf8(root.toUtf8().toHex());
    const QJsonObject example{{"adapterProgram", "python"},
                              {"adapterArguments", QJsonArray{"-m", "debugpy.adapter"}},
                              {"launch", QJsonObject{{"request", "launch"},
                                                     {"type", "python"},
                                                     {"program", "${file}"},
                                                     {"cwd", "${workspaceFolder}"},
                                                     {"console", "integratedTerminal"},
                                                     {"args", QJsonArray{}}}}};
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Project Debug Adapter Configuration"));
    dialog.resize(850, 600);
    QVBoxLayout layout(&dialog);
    QPlainTextEdit text;
    text.setPlainText(QSettings().value(key, QString::fromUtf8(QJsonDocument(example).toJson())).toString());
    layout.addWidget(&text);
    QDialogButtonBox b(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    auto *input = b.addButton(tr("Choose stdin File…"), QDialogButtonBox::ActionRole);
    auto *exportConfig = b.addButton(tr("Export launch.json…"), QDialogButtonBox::ActionRole);
    auto *importConfig = b.addButton(tr("Import launch.json…"), QDialogButtonBox::ActionRole);
    layout.addWidget(&b);
    connect(&b, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(&b, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(input, &QPushButton::clicked, &dialog, [&] {
        const auto path = QFileDialog::getOpenFileName(&dialog, tr("Debuggee stdin File"));
        if (path.isEmpty())
            return;
        auto o = QJsonDocument::fromJson(text.toPlainText().toUtf8()).object();
        o.insert("inputFile", path);
        text.setPlainText(QString::fromUtf8(QJsonDocument(o).toJson()));
    });
    connect(exportConfig, &QPushButton::clicked, &dialog, [&] {
        const auto path = QFileDialog::getSaveFileName(&dialog, tr("Export Debug Configuration"),
                                                       QDir(root).filePath(".myed/launch.json"));
        if (!path.isEmpty()) {
            QString error;
            RecoveryStore::write(path, text.toPlainText().toUtf8(), error);
            if (!error.isEmpty())
                problem(error);
        }
    });
    connect(importConfig, &QPushButton::clicked, &dialog, [&] {
        QFile file(QFileDialog::getOpenFileName(&dialog, tr("Import Debug Configuration")));
        if (file.size() <= 1024 * 1024 && file.open(QIODevice::ReadOnly))
            text.setPlainText(QString::fromUtf8(file.readAll()));
    });
    if (dialog.exec() != QDialog::Accepted)
        return;
    QJsonParseError error;
    const auto doc = QJsonDocument::fromJson(text.toPlainText().toUtf8(), &error);
    if (error.error != QJsonParseError::NoError || !doc.isObject() ||
        doc.object().value("adapterProgram").toString().isEmpty() ||
        !doc.object().value("adapterArguments").isArray() || !doc.object().value("launch").isObject()) {
        problem(tr("Invalid debug configuration."));
        return;
    }
    QSettings().setValue(key, text.toPlainText());
}
void Window::startDebug(bool attach) {
    showDebugPanel();
    if (debugger && debugger->running()) {
        problem(tr("Disconnect the active debug session first."));
        return;
    }
    debugRoot = activeRoot.isEmpty() && current() ? QFileInfo(current()->path).absolutePath() : activeRoot;
    const auto raw =
        QSettings().value("debug/config/" + QString::fromUtf8(debugRoot.toUtf8().toHex())).toString();
    if (raw.isEmpty()) {
        configureDebug();
        return;
    }
    auto config = expandDebugValue(QJsonDocument::fromJson(raw.toUtf8()).object(), debugRoot,
                                   current() ? current()->path : QString())
                      .toObject();
    auto launch = config.value("launch").toObject();
    QStringList arguments;
    for (const auto &v : config.value("adapterArguments").toArray())
        arguments.append(v.toString());
    if (attach) {
        bool ok;
        const int pid =
            QInputDialog::getInt(this, tr("Attach to Process"), tr("Process ID"), 1, 1, 2147483647, 1, &ok);
        if (!ok)
            return;
        launch.insert("request", "attach");
        launch.insert(config.value("attachPidField").toString("processId"), pid);
    }
    if (current() && current()->isDirty() &&
        QMessageBox::question(this, tr("Debug Unsaved File"),
                              tr("Save the current source before debugging?")) == QMessageBox::Yes &&
        !save(current()))
        return;
    if (QMessageBox::question(this, tr("Start Debug Adapter"),
                              tr("Start %1 in %2 with this configuration?\n%3")
                                  .arg(config.value("adapterProgram").toString(), debugRoot,
                                       QString::fromUtf8(QJsonDocument(launch).toJson()).left(6000))) !=
        QMessageBox::Yes)
        return;
    if (debugger) {
        debugger->event = [](const QString &, const QJsonObject &) {};
        debugger->output = [](const QString &) {};
        debugger->status = [](const QString &) {};
        debugger->initialized = [] {};
        debugger->deleteLater();
    }
    debugger = new DapClient(this);
    debugAttached = attach || launch.value("request").toString() == "attach";
    debugConfigured = false;
    debugStopped = false;
    ++debugGeneration;
    debugOutput->clear();
    debugStack->clear();
    debugVariables->clear();
    debugger->inputPath = config.value("inputFile").toString();
    debugger->output = [this](const QString &text) {
        auto cursor = debugOutput->textCursor();
        cursor.movePosition(QTextCursor::End);
        cursor.insertText(text.left(65536));
        if (debugOutput->document()->characterCount() > 2 * 1024 * 1024) {
            QTextCursor trim(debugOutput->document());
            trim.setPosition(0);
            trim.setPosition(1024 * 1024, QTextCursor::KeepAnchor);
            trim.removeSelectedText();
        }
        debugOutput->setTextCursor(cursor);
    };
    debugger->status = [this](const QString &text) {
        debugOutput->appendPlainText(text);
        statusBar()->showMessage(text, 6000);
    };
    debugger->initialized = [this, launch] {
        debugger->request(debugAttached ? "attach" : "launch", launch, [this](const QJsonObject &r) {
            if (!r.value("success").toBool())
                debugOutput->appendPlainText("Launch / attach failed: " + r.value("message").toString());
        });
    };
    debugger->event = [this](const QString &name, const QJsonObject &body) {
        if (name == "initialized" && !debugConfigured) {
            debugConfigured = true;
            syncBreakpoints([this] {
                if (debugger->supports("supportsConfigurationDoneRequest"))
                    debugger->request("configurationDone", {});
            });
        }
        if (name == "stopped") {
            debugStopped = true;
            ++debugGeneration;
            debugThread = body.value("threadId").toInt();
            const int generation = debugGeneration;
            debugger->request("threads", {}, [this, generation](const QJsonObject &r) {
                if (generation != debugGeneration || !debugStopped)
                    return;
                const QSignalBlocker block(debugThreads);
                debugThreads->clear();
                for (const auto &v : r.value("body").toObject().value("threads").toArray()) {
                    const auto t = v.toObject();
                    debugThreads->addItem(t.value("name").toString(), t.value("id").toInt());
                }
                int selected = debugThreads->findData(debugThread);
                if (selected < 0)
                    selected = 0;
                debugThreads->setCurrentIndex(selected);
                if (selected >= 0 && debugThreads->count())
                    refreshDebugStack(debugThreads->currentData().toInt());
            });
        }
        if (name == "continued" || name == "terminated" || name == "exited") {
            debugStopped = false;
            ++debugGeneration;
            for (int i = 0; i < tabs.count(); ++i) {
                auto *e = static_cast<Document *>(tabs.widget(i))->source;
                e->executionLine = -1;
                e->refreshInsightDecorations();
            }
            if (name == "terminated")
                debugger->disconnectSession(false);
        }
        if (name == "thread" && body.value("reason").toString() == "started" && !debugThread)
            debugThread = body.value("threadId").toInt();
        if (name == "breakpoint")
            debugOutput->appendPlainText(
                QString::fromUtf8(QJsonDocument(body).toJson(QJsonDocument::Compact)));
    };
    debugger->start(config.value("adapterProgram").toString(), arguments, debugRoot,
                    ProjectPreferences::environment(debugRoot));
    debugDock->show();
    debugDock->raise();
}
void Window::debugCommand(const QString &command) {
    if (!debugger || !debugger->running())
        return;
    if (command == "disconnect") {
        debugger->disconnectSession(!debugAttached);
        return;
    }
    if (!debugStopped && command != "pause")
        return;
    if (command == "pause" && debugThread <= 0) {
        debugger->request("threads", {}, [this](const QJsonObject &r) {
            const auto threads = r.value("body").toObject().value("threads").toArray();
            if (!threads.isEmpty()) {
                debugThread = threads.first().toObject().value("id").toInt();
                debugger->request("pause", {{"threadId", debugThread}});
            }
        });
        return;
    }
    const int generation = ++debugGeneration;
    if (command != "pause")
        debugStopped = false;
    debugger->request(command, {{"threadId", debugThread}}, [this, generation](const QJsonObject &r) {
        if (!r.value("success").toBool()) {
            if (generation == debugGeneration)
                debugStopped = true;
            debugOutput->appendPlainText(r.value("message").toString());
        }
    });
}
void Window::registerDebugDocument(Document *doc) {
    if (!doc)
        return;
    doc->source->breakpoints.clear();
    if (doc->path.isEmpty())
        return;
    const auto map = QSettings().value("debug/breakpoints").toMap();
    for (const auto &v : map.value(doc->path).toList()) {
        const auto b = v.toMap();
        doc->source->breakpoints.insert(
            b.value("line").toInt() - 1,
            b.value("enabled", true).toBool()
                ? (b.value("logMessage").toString().isEmpty() ? QColor("#f85149") : QColor("#58a6ff"))
                : QColor("#808080"));
    }
    const QPointer<Document> guard(doc);
    doc->source->breakpointActivated = [this, guard](int line) {
        if (!guard || guard->path.isEmpty())
            return;
        auto map = QSettings().value("debug/breakpoints").toMap();
        auto points = map.value(guard->path).toList();
        bool removed = false;
        for (int i = 0; i < points.size(); ++i)
            if (points[i].toMap().value("line").toInt() == line + 1) {
                points.removeAt(i);
                removed = true;
                break;
            }
        if (!removed)
            points.append(QVariantMap{{"line", line + 1}, {"enabled", true}});
        map.insert(guard->path, points);
        QSettings().setValue("debug/breakpoints", map);
        registerDebugDocument(guard);
        syncBreakpoints();
    };
    doc->source->refreshInsightDecorations();
}
void Window::syncBreakpoints(const std::function<void()> &done) {
    if (!debugger || !debugger->ready) {
        if (done)
            done();
        return;
    }
    const auto all = QSettings().value("debug/breakpoints").toMap();
    auto pending = std::make_shared<int>(0);
    for (auto i = all.cbegin(); i != all.cend(); ++i) {
        if (!debugRoot.isEmpty() && !i.key().startsWith(debugRoot + '/'))
            continue;
        QJsonArray points;
        for (const auto &v : i.value().toList()) {
            const auto b = v.toMap();
            if (!b.value("enabled", true).toBool())
                continue;
            if ((!b.value("condition").toString().isEmpty() &&
                 !debugger->supports("supportsConditionalBreakpoints")) ||
                (!b.value("hitCondition").toString().isEmpty() &&
                 !debugger->supports("supportsHitConditionalBreakpoints")) ||
                (!b.value("logMessage").toString().isEmpty() && !debugger->supports("supportsLogPoints"))) {
                debugOutput->appendPlainText(tr("Skipped unsupported conditional / log breakpoint: %1:%2")
                                                 .arg(i.key())
                                                 .arg(b.value("line").toInt()));
                continue;
            }
            QJsonObject point{{"line", b.value("line").toInt()}};
            for (const auto &key : {"condition", "hitCondition", "logMessage"})
                if (!b.value(key).toString().isEmpty())
                    point.insert(key, b.value(key).toString());
            points.append(point);
            if (points.size() >= 1000)
                break;
        }
        ++*pending;
        const auto path = i.key();
        debugger->request(
            "setBreakpoints",
            {{"source", QJsonObject{{"path", path}}}, {"breakpoints", points}, {"sourceModified", false}},
            [this, path, pending, done](const QJsonObject &r) {
                if (!r.value("success").toBool())
                    debugOutput->appendPlainText(r.value("message").toString());
                else
                    for (const auto &v : r.value("body").toObject().value("breakpoints").toArray()) {
                        const auto p = v.toObject();
                        if (!p.value("verified").toBool())
                            debugOutput->appendPlainText(tr("Unverified breakpoint: %1 — %2")
                                                             .arg(path, p.value("message").toString()));
                    }
                if (--*pending == 0 && done)
                    done();
            });
    }
    if (!*pending && done)
        done();
}
void Window::refreshDebugStack(int thread) {
    if (!debugger || !debugStopped)
        return;
    debugThread = thread;
    const int generation = ++debugGeneration;
    debugger->request("stackTrace", {{"threadId", thread}, {"startFrame", 0}, {"levels", 100}},
                      [this, generation](const QJsonObject &r) {
                          if (generation != debugGeneration || !debugStopped)
                              return;
                          debugStack->clear();
                          for (const auto &v : r.value("body").toObject().value("stackFrames").toArray()) {
                              const auto f = v.toObject();
                              auto *row = new QTreeWidgetItem(
                                  debugStack, {f.value("name").toString(),
                                               f.value("source").toObject().value("path").toString() + ':' +
                                                   QString::number(f.value("line").toInt())});
                              row->setData(0, Qt::UserRole, f);
                          }
                          if (debugStack->topLevelItemCount()) {
                              auto *row = debugStack->topLevelItem(0);
                              debugStack->setCurrentItem(row);
                              emit debugStack->itemActivated(row, 0);
                          }
                      });
}
void Window::refreshDebugVariables(int frame) {
    if (!debugger || !debugStopped)
        return;
    debugFrame = frame;
    const int generation = ++debugGeneration;
    debugVariables->clear();
    debugger->request("scopes", {{"frameId", frame}}, [this, generation](const QJsonObject &r) {
        if (generation != debugGeneration || !debugStopped)
            return;
        for (const auto &v : r.value("body").toObject().value("scopes").toArray()) {
            const auto s = v.toObject();
            auto *row = new QTreeWidgetItem(debugVariables, {s.value("name").toString()});
            row->setData(0, Qt::UserRole, s.value("variablesReference").toInt());
            row->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
            if (!s.value("expensive").toBool())
                row->setExpanded(true);
        }
    });
    refreshDebugWatches();
}
void Window::addDebugVariables(QTreeWidgetItem *parent, const QJsonArray &values, int parentReference) {
    int count = 0;
    for (const auto &v : values) {
        if (++count > 500)
            break;
        const auto variable = v.toObject();
        auto *row = new QTreeWidgetItem(parent, {variable.value("name").toString(),
                                                 variable.value("value").toString().left(8192),
                                                 variable.value("type").toString()});
        row->setData(0, Qt::UserRole, variable.value("variablesReference").toInt());
        row->setData(0, Qt::UserRole + 1, parentReference);
        if (variable.value("variablesReference").toInt() > 0)
            row->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
    }
}
void Window::refreshDebugWatches() {
    if (!debugWatches)
        return;
    const int watchGeneration = ++debugWatchGeneration;
    debugWatches->clear();
    const auto watches =
        QSettings()
            .value("debug/watches/" +
                   QString::fromUtf8((debugRoot.isEmpty() ? activeRoot : debugRoot).toUtf8().toHex()))
            .toStringList();
    for (const auto &expression : watches) {
        auto *row = new QTreeWidgetItem(debugWatches, {expression});
        if (!debugger || !debugStopped)
            continue;
        const int generation = debugGeneration;
        debugger->request(
            "evaluate", {{"expression", expression}, {"frameId", debugFrame}, {"context", "watch"}},
            [this, row, generation, watchGeneration](const QJsonObject &r) {
                if (generation != debugGeneration || watchGeneration != debugWatchGeneration || !debugStopped)
                    return;
                const auto b = r.value("body").toObject();
                row->setText(1, r.value("success").toBool() ? b.value("result").toString()
                                                            : r.value("message").toString());
                row->setData(0, Qt::UserRole, b.value("variablesReference").toInt());
                if (b.value("variablesReference").toInt() > 0)
                    row->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
            });
    }
}
