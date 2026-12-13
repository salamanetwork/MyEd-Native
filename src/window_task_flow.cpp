#include "project_preferences.hpp"
#include "task_graph.hpp"
#include "window.hpp"
#include <QComboBox>
#include <QDialogButtonBox>
#include <QInputDialog>
#include <QJsonDocument>
#include <QMenu>
#include <QPushButton>
#include <QStatusBar>
#include <QVBoxLayout>
void Window::addTaskFlowTools(QMenu *tools) {
    auto *menu = tools->addMenu(tr("Terminal and Task Flows"));
    menu->addAction(tr("Shell Profiles and Scrollback…"), this, [this] {
        terminal.configure();
    });
    menu->addAction(tr("Save Terminal Layout"), this, [this] {
        terminal.saveSessions();
    });
    menu->addAction(tr("Restore Saved Terminal Layout — No Auto Run"), this, [this] {
        terminal.restoreSessions();
    });
    menu->addAction(tr("New Terminal at Current File"), this, [this] {
        if (!current() || current()->path.isEmpty())
            return;
        terminal.openAt(QFileInfo(current()->path).absolutePath());
        terminalDock->show();
        terminalDock->raise();
    });
    menu->addAction(tr("New Terminal at Explorer Selection"), this, [this] {
        const auto path = model.filePath(tree.currentIndex());
        if (path.isEmpty())
            return;
        terminal.openAt(QFileInfo(path).isDir() ? path : QFileInfo(path).absolutePath());
        terminalDock->show();
        terminalDock->raise();
    });
    auto *children = menu->addAction(tr("Stop Descendant Processes with Tasks"));
    children->setCheckable(true);
    children->setChecked(QSettings().value("tasks/killDescendantsOnStop", true).toBool());
    connect(children, &QAction::toggled, this, [](bool on) {
        QSettings().setValue("tasks/killDescendantsOnStop", on);
    });
    menu->addAction(tr("Task Dependency Graph…"), this, [this] {
        taskFlowDialog();
    });
    menu->addAction(tr("Stop Task Graph"), this, [this] {
        if (taskGraph)
            taskGraph->stop();
    });
    terminal.openLocation = [this](const QString &path, int line, int column) {
        openFile(path);
        if (current() && current()->path == QFileInfo(path).canonicalFilePath())
            navigatePosition(qMax(0, line - 1), qMax(0, column - 1));
    };
    console.diagnosticFound = [this](const QString &path, int line, int column, const QString &message) {
        if (taskDiagnostics.size() >= 1000)
            return;
        const auto file = QDir::isAbsolutePath(path) ? path : QDir(console.directory).filePath(path);
        taskDiagnostics.append(
            QJsonObject{{"uri", QUrl::fromLocalFile(file).toString()},
                        {"severity", message.contains("warning", Qt::CaseInsensitive) ? 2 : 1},
                        {"message", message},
                        {"range", QJsonObject{{"start", QJsonObject{{"line", qMax(0, line - 1)},
                                                                    {"character", qMax(0, column - 1)}}}}}});
        showDiagnostics(currentDiagnostics);
    };
}
void Window::taskFlowDialog() {
    if (activeRoot.isEmpty()) {
        problem(tr("Open a project first."));
        return;
    }
    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("Task Dependency Graph"));
    dialog->resize(1000, 700);
    auto *layout = new QVBoxLayout(dialog);
    auto *config = new QPlainTextEdit(dialog);
    const auto key = "taskGraph/" + QString::fromUtf8(activeRoot.toUtf8().toHex());
    const QJsonObject example{
        {"maximumParallel", 2},
        {"tasks",
         QJsonArray{
             QJsonObject{{"id", "prepare"}, {"command", "echo prepare"}, {"dependsOn", QJsonArray{}}},
             QJsonObject{{"id", "build"}, {"command", "echo build"}, {"dependsOn", QJsonArray{"prepare"}}}}}};
    config->setPlainText(
        QSettings().value(key, QString::fromUtf8(QJsonDocument(example).toJson())).toString());
    layout->addWidget(config);
    auto *target = new QLineEdit(dialog);
    target->setPlaceholderText(tr("Target id, or empty for all tasks"));
    layout->addWidget(target);
    auto *rows = new QTreeWidget(dialog);
    rows->setHeaderLabels({tr("Task"), tr("State"), tr("Exit"), tr("Elapsed ms")});
    layout->addWidget(rows);
    auto *output = new QPlainTextEdit(dialog);
    output->setReadOnly(true);
    output->document()->setMaximumBlockCount(5000);
    layout->addWidget(output);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    auto *save = buttons->addButton(tr("Save Graph"), QDialogButtonBox::ActionRole);
    auto *run = buttons->addButton(tr("Run Graph"), QDialogButtonBox::ActionRole);
    auto *stop = buttons->addButton(tr("Stop"), QDialogButtonBox::ActionRole);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::close);
    connect(save, &QPushButton::clicked, dialog, [this, config, key] {
        QMap<QString, TaskGraphs::Node> nodes;
        QString error;
        const auto object = QJsonDocument::fromJson(config->toPlainText().toUtf8()).object();
        if (!TaskGraphs::parse(object, nodes, error)) {
            problem(error);
            return;
        }
        QSettings().setValue(key, config->toPlainText());
    });
    connect(run, &QPushButton::clicked, dialog, [this, config, target, rows, output] {
        if (taskGraph && taskGraph->running()) {
            problem(tr("A task graph is already running."));
            return;
        }
        if (taskGraph)
            taskGraph->deleteLater();
        taskGraph = new TaskGraphRunner(this);
        taskGraph->directory = activeRoot;
        taskGraph->environment = ProjectPreferences::environment(activeRoot);
        rows->clear();
        QPointer<QTreeWidget> safeRows(rows);
        QPointer<QPlainTextEdit> safeOutput(output);
        taskGraph->output = [safeOutput](const QString &id, const QString &text) {
            if (safeOutput)
                safeOutput->appendPlainText('[' + id + "] " + text);
        };
        taskGraph->changed = [safeRows](const QString &id, const QString &state, int code, qint64 elapsed) {
            if (!safeRows)
                return;
            QTreeWidgetItem *row = nullptr;
            for (int i = 0; i < safeRows->topLevelItemCount(); ++i)
                if (safeRows->topLevelItem(i)->text(0) == id)
                    row = safeRows->topLevelItem(i);
            if (!row)
                row = new QTreeWidgetItem(safeRows, {id});
            row->setText(1, state);
            row->setText(2, QString::number(code));
            row->setText(3, QString::number(elapsed));
        };
        taskGraph->finished = [this] {
            statusBar()->showMessage(tr("Task dependency graph finished."), 6000);
        };
        QString error;
        if (!taskGraph->start(QJsonDocument::fromJson(config->toPlainText().toUtf8()).object(),
                              target->text().trimmed(), error))
            problem(error);
    });
    connect(stop, &QPushButton::clicked, dialog, [this] {
        if (taskGraph)
            taskGraph->stop();
    });
    dialog->show();
}
