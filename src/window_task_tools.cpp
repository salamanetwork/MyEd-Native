#include "window.hpp"
#include "project_preferences.hpp"
#include <QMenu>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QVBoxLayout>
#include <QLineEdit>
#include <QPushButton>
#include <QFileDialog>
#include <QInputDialog>
#include <QMessageBox>
#include <QSaveFile>
#include <QStatusBar>
#include <QCryptographicHash>

void Window::configureProjectRuntime() {
    if (activeRoot.isEmpty()) { problem(tr("Open a project or folder first.")); return; }
    const auto root = activeRoot; QString error;
    const auto effective = ProjectPreferences::effective(root, error); if (!error.isEmpty()) { problem(error); return; }
    QSettings settings; auto local = settings.value(ProjectPreferences::key(root)).toMap();
    const auto toolchain = effective.value("toolchain").toObject();
    QDialog dialog(this); dialog.setWindowTitle(tr("Project Runtime / Compiler and Environment")); dialog.resize(700, 500); QFormLayout form(&dialog);
    QLineEdit program(toolchain.value("program").toString()); program.setPlaceholderText(tr("python, node, gcc, or an absolute executable path"));
    QStringList args; for (const auto &argument : toolchain.value("arguments").toArray()) args.append(argument.toString());
    QStringList quoted; for (const auto &argument : args) quoted.append('"' + argument + '"');
    const auto originalArguments = quoted.join(' ');
    QLineEdit arguments(originalArguments);
    QPlainTextEdit environment; environment.setPlaceholderText(tr("NAME=value, one per line. Stored locally; excluded from shared export."));
    QStringList values; const auto entries = local.value("environment").toMap();
    for (auto i = entries.cbegin(); i != entries.cend(); ++i) values.append(i.key() + '=' + i.value().toString());
    environment.setPlainText(values.join('\n'));
    form.addRow(tr("Runtime / compiler"), &program); form.addRow(tr("Arguments before current filename"), &arguments); form.addRow(tr("Local environment"), &environment);
    QDialogButtonBox buttons(QDialogButtonBox::Ok | QDialogButtonBox::Cancel); form.addRow(&buttons);
    connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(&buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        QVariantMap parsed; QString failure;
        if (!ProjectPreferences::parseEnvironment(environment.toPlainText(), parsed, failure)) { problem(failure); return; }
        const auto argumentsList = arguments.text() == originalArguments ? args : QProcess::splitCommand(arguments.text());
        if (program.text().size() > 4096 || argumentsList.size() > 128) { problem(tr("Runtime settings exceed limits.")); return; }
        local.insert("program", program.text().trimmed()); local.insert("arguments", argumentsList); local.insert("environment", parsed);
        settings.setValue(ProjectPreferences::key(root), local); dialog.accept();
    });
    dialog.exec();
}
void Window::runCurrentWithRuntime(const QByteArray &input) {
    if (!current() || current()->path.isEmpty() || activeRoot.isEmpty()) { problem(tr("Save a project file first.")); return; }
    if (current()->isDirty() && !save(current())) return;
    QString error; const auto settings = ProjectPreferences::effective(activeRoot, error); if (!error.isEmpty()) { problem(error); return; }
    const auto config = settings.value("toolchain").toObject(); auto program = config.value("program").toString();
    const auto venv = ProjectPreferences::virtualEnvironment(activeRoot);
    if (!venv.isEmpty() && (program.isEmpty() || program == "python" || program == "python3")) {
#ifdef Q_OS_WIN
        program = QDir(venv).filePath("Scripts/python.exe");
#else
        program = QDir(venv).filePath("bin/python");
#endif
    }
    if (program.isEmpty()) { configureProjectRuntime(); return; }
    QStringList arguments; for (const auto &argument : config.value("arguments").toArray()) arguments.append(argument.toString());
    auto sourcePath=current()->path;
    if(QFileInfo(program).fileName().compare("wsl.exe",Qt::CaseInsensitive)==0){const auto selected=QSettings().value("wsl/"+QString::fromUtf8(activeRoot.toUtf8().toHex())).toMap();const auto linuxRoot=selected.value("linuxRoot").toString();if(!linuxRoot.isEmpty())sourcePath=linuxRoot+'/'+QDir(activeRoot).relativeFilePath(sourcePath);}
    arguments.append(sourcePath);
    console.directory = activeRoot; console.environment = ProjectPreferences::environment(activeRoot); configureTaskLogDirectory();
    if (!QFileInfo(program).isAbsolute()) program = QStandardPaths::findExecutable(program, console.environment.value("PATH").split(QDir::listSeparator()));
    if (program.isEmpty()) { problem(tr("The configured runtime could not be found.")); return; }
    if (!console.setInput(input) || !console.runProgram(program, arguments)) { problem(tr("A task is already running.")); return; }
    if (auto *dock = findChild<QDockWidget *>("TaskConsole")) { dock->show(); dock->raise(); }
}
void Window::configureTaskLogDirectory() {
    const auto digest = QCryptographicHash::hash(activeRoot.toUtf8(), QCryptographicHash::Sha256).toHex();
    console.logDirectory = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/task-logs/" + digest;
}
void Window::addTaskTools(QMenu *tools) {
    console.completed = [this](const QJsonObject &record) {
        QSettings settings; auto history = settings.value("tasks/history").toList(); history.prepend(record.toVariantMap());
        while (history.size() > 100) history.removeLast(); settings.setValue("tasks/history", history);
        const auto elapsed = record.value("durationMs").toDouble();
        if (settings.value("tasks/notify", true).toBool() && elapsed >= settings.value("tasks/notifyAfter", 10).toInt() * 1000) {
            QApplication::alert(this, 5000);
            statusBar()->showMessage(tr("Task %1 · exit %2 · %3 seconds").arg(record.value("state").toString()).arg(record.value("exitCode").toInt()).arg(elapsed / 1000, 0, 'f', 1), 15000);
        }
    };
    auto *menu = tools->addMenu(tr("Project Runtime and Tasks"));
    menu->addAction(tr("Configure Runtime / Compiler and Environment…"), this, [this] { configureProjectRuntime(); });
    menu->addAction(tr("Select Virtual Environment…"), this, [this] {
        if (activeRoot.isEmpty()) { problem(tr("Open a project first.")); return; }
        const auto path = QFileDialog::getExistingDirectory(this, tr("Virtual Environment Root"), activeRoot); if (path.isEmpty()) return;
#ifdef Q_OS_WIN
        const auto python = QDir(path).filePath("Scripts/python.exe");
#else
        const auto python = QDir(path).filePath("bin/python");
#endif
        if (!QFileInfo(python).isFile()) { problem(tr("This folder does not contain a Python virtual environment executable.")); return; }
        QSettings().setValue(ProjectPreferences::key(activeRoot) + "/venv", path);
    });
    menu->addAction(tr("Clear Virtual Environment Override"), this, [this] { if (!activeRoot.isEmpty()) QSettings().remove(ProjectPreferences::key(activeRoot) + "/venv"); });
    menu->addAction(tr("Run Current File with Project Runtime"), this, [this] { runCurrentWithRuntime({}); });
    menu->addAction(tr("Run Current File with Input File…"), this, [this] {
        const auto path = QFileDialog::getOpenFileName(this, tr("Input File"), activeRoot); if (path.isEmpty()) return;
        QFile file(path); if (!file.open(QIODevice::ReadOnly) || file.size() > 8 * 1024 * 1024) { problem(tr("Input file is unreadable or exceeds 8 MiB.")); return; }
        runCurrentWithRuntime(file.readAll());
    });
    menu->addAction(tr("Run Shell Task with Input File…"), this, [this] {
        if (activeRoot.isEmpty()) return;
        const auto path = QFileDialog::getOpenFileName(this, tr("Input File"), activeRoot); if (path.isEmpty()) return;
        QFile file(path); if (!file.open(QIODevice::ReadOnly) || file.size() > 8 * 1024 * 1024) { problem(tr("Input file is unreadable or exceeds 8 MiB.")); return; }
        bool ok = false; const auto command = QInputDialog::getText(this, tr("Task Command"), tr("Command receiving the file through standard input"), QLineEdit::Normal, {}, &ok);
        if (ok) runTaskCommand(command, file.readAll());
    });
    auto *logs = menu->addAction(tr("Save Timestamped Task Logs")); logs->setCheckable(true); logs->setChecked(QSettings().value("tasks/saveLogs", false).toBool());
    connect(logs, &QAction::toggled, this, [](bool enabled) { QSettings().setValue("tasks/saveLogs", enabled); });
    auto *notify = menu->addAction(tr("Notify When Long Tasks Finish")); notify->setCheckable(true); notify->setChecked(QSettings().value("tasks/notify", true).toBool());
    connect(notify, &QAction::toggled, this, [](bool enabled) { QSettings().setValue("tasks/notify", enabled); });
    menu->addAction(tr("Configure Long Task Threshold…"), this, [this] {
        bool ok = false; const int seconds = QInputDialog::getInt(this, tr("Long Task Threshold"), tr("Seconds"), QSettings().value("tasks/notifyAfter", 10).toInt(), 1, 3600, 1, &ok);
        if (ok) QSettings().setValue("tasks/notifyAfter", seconds);
    });
    menu->addAction(tr("Task History…"), this, [this] {
        QDialog dialog(this); dialog.setWindowTitle(tr("Recent Tasks")); dialog.resize(950, 500); QVBoxLayout layout(&dialog);
        QTreeWidget tree; tree.setHeaderLabels({tr("Started (UTC)"), tr("Project / Directory"), tr("Command"), tr("Seconds"), tr("Exit / State")}); layout.addWidget(&tree);
        for (const auto &value : QSettings().value("tasks/history").toList()) {
            const auto item = value.toMap(); auto *row = new QTreeWidgetItem(&tree, {item.value("started").toString(), item.value("directory").toString(), item.value("command").toString(),
                QString::number(item.value("durationMs").toDouble() / 1000, 'f', 2), item.value("exitCode").toString() + " / " + item.value("state").toString()});
            row->setData(0, Qt::UserRole, item.value("log")); row->setToolTip(0, tr("Activate to open a saved log, if logging was enabled."));
        }
        connect(&tree, &QTreeWidget::itemActivated, &dialog, [&](QTreeWidgetItem *item) { const auto path = item->data(0, Qt::UserRole).toString(); if (QFileInfo(path).isFile()) { openFile(path); dialog.accept(); } });
        dialog.exec();
    });
    menu->addAction(tr("Find in Task Output…"), this, [this] {
        bool ok = false; const auto text = QInputDialog::getText(this, tr("Find in Task Output"), tr("Text"), QLineEdit::Normal, {}, &ok); if (!ok || text.isEmpty()) return;
        if (!console.output.find(text)) { console.output.moveCursor(QTextCursor::Start); console.output.find(text); }
        if (auto *dock = findChild<QDockWidget *>("TaskConsole")) { dock->show(); dock->raise(); }
    });
    menu->addAction(tr("Find in Terminal Output…"), this, [this] {
        bool ok = false; const auto text = QInputDialog::getText(this, tr("Find in Terminal Output"), tr("Text in the active terminal tab"), QLineEdit::Normal, {}, &ok);
        if (ok && !text.isEmpty() && !terminal.findOutput(text)) statusBar()->showMessage(tr("No match in the current terminal output."), 4000);
    });
    menu->addAction(tr("Reload Shared Project Settings"), this, [this] {
        if (activeRoot.isEmpty()) return;
        QString error; ProjectPreferences::load(activeRoot, error);
        if (!error.isEmpty()) { problem(error); return; }
        refreshTaskExplorer(); statusBar()->showMessage(tr("Shared settings reloaded; local overrides take precedence."), 5000);
    });
    menu->addAction(tr("Use Shared Runtime Settings"), this, [this] {
        if (activeRoot.isEmpty()) return;
        QSettings settings; auto values = settings.value(ProjectPreferences::key(activeRoot)).toMap(); values.remove("program"); values.remove("arguments");
        settings.setValue(ProjectPreferences::key(activeRoot), values);
    });
    menu->addAction(tr("Use Shared Task Definitions"), this, [this] {
        if (activeRoot.isEmpty()) return;
        const auto prefix = "projectTasks/" + QString::fromLatin1(activeRoot.toUtf8().toHex()) + '/';
        for (const auto &name : {"run", "build", "named"}) QSettings().remove(prefix + name);
        refreshTaskExplorer();
    });
    menu->addAction(tr("Save Shared Project Settings…"), this, [this] {
        if (activeRoot.isEmpty()) { problem(tr("Open a project first.")); return; }
        QString error; auto config = ProjectPreferences::effective(activeRoot, error); if (!error.isEmpty()) { problem(error); return; }
        const auto path = ProjectPreferences::path(activeRoot);
        if (QMessageBox::question(this, tr("Save Shared Project Settings"), tr("Write %1? Runtime and task commands are included. Local environment values and virtual-environment paths are excluded.").arg(path)) != QMessageBox::Yes) return;
        if (!QDir().mkpath(QFileInfo(path).absolutePath())) { problem(tr("Could not create settings folder.")); return; }
        QSaveFile output(path); const auto bytes = QJsonDocument(config).toJson();
        if (bytes.size() > 1024 * 1024) { problem(tr("Shared settings exceed 1 MiB.")); return; }
        if (!output.open(QIODevice::WriteOnly) || output.write(bytes) != bytes.size() || !output.commit()) { problem(output.errorString()); return; }
        statusBar()->showMessage(tr("Project settings saved. Tasks run only when invoked."), 5000);
    });
    menu->addAction(tr("Compare Project Settings…"), this, [this] {
        const auto first = QFileDialog::getExistingDirectory(this, tr("First Project Root"), activeRoot); if (first.isEmpty()) return;
        const auto second = QFileDialog::getExistingDirectory(this, tr("Second Project Root"), first); if (second.isEmpty()) return;
        QString error; const auto a = ProjectPreferences::load(first, error); if (!error.isEmpty()) { problem(error); return; }
        const auto b = ProjectPreferences::load(second, error); if (!error.isEmpty()) { problem(error); return; }
        QDialog dialog(this); dialog.setWindowTitle(tr("Compare Shared Project Settings")); dialog.resize(950, 650); QVBoxLayout layout(&dialog);
        QTreeWidget differences; differences.setHeaderLabels({tr("JSON path"), tr("First project"), tr("Second project")}); layout.addWidget(&differences);
        const auto flatA = ProjectPreferences::flattened(a), flatB = ProjectPreferences::flattened(b);
        auto keys = flatA.keys(); for (const auto &key : flatB.keys()) if (!keys.contains(key)) keys.append(key); keys.sort();
        for (const auto &key : keys) if (flatA.value(key) != flatB.value(key) || flatA.contains(key) != flatB.contains(key))
            new QTreeWidgetItem(&differences, {key, flatA.value(key, tr("(missing)")), flatB.value(key, tr("(missing)"))});
        if (!differences.topLevelItemCount()) new QTreeWidgetItem(&differences, {tr("No shared settings differences")});
        QSplitter split(Qt::Horizontal); layout.addWidget(&split);
        QPlainTextEdit left, right; left.setReadOnly(true); right.setReadOnly(true); left.setPlainText(QString::fromUtf8(QJsonDocument(a).toJson())); right.setPlainText(QString::fromUtf8(QJsonDocument(b).toJson()));
        left.setFont(codeFont()); right.setFont(codeFont()); split.addWidget(&left); split.addWidget(&right); dialog.exec();
    });
}
