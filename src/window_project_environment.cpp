#include "editor_config.hpp"
#include "git_client.hpp"
#include "project_preferences.hpp"
#include "recovery_store.hpp"
#include "window.hpp"
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QInputDialog>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QStatusBar>
#include <QTreeWidget>
#include <QVBoxLayout>

QString Window::rootForFile(const QString &path) const {
    QStringList roots = workspaceRoots;
    for (const auto &project : projects) {
        roots.append(project.root);
        roots.append(project.folders);
    }
    const auto addLooseRoot=[&roots](const QString &candidate){
        if(candidate.isEmpty())return;
        for(const auto &root:roots){const auto relative=QDir(root).relativeFilePath(candidate);if(relative!=".."&&!relative.startsWith("../")&&!QDir::isAbsolutePath(relative))return;}
        roots.append(candidate);
    };
    addLooseRoot(standaloneFolder);
    addLooseRoot(activeRoot);
    QString result;
    for (const auto &root : roots) {
        const auto relative = QDir(root).relativeFilePath(path);
        if (!relative.startsWith("../") && relative != ".." && !QDir::isAbsolutePath(relative) &&
            root.size() > result.size())
            result = root;
    }
    return result.isEmpty() ? QFileInfo(path).absolutePath() : result;
}
QVariantMap Window::effectiveEditorSettings(const QString &path, QMap<QString, QString> *sources) const {
    QSettings settings;
    QVariantMap result{
        {"indent_size", settings.value("editor/indentWidth", 4)},
        {"tab_width", settings.value("editor/indentWidth", 4)},
        {"indent_style", settings.value("editor/indentSpaces", true).toBool() ? "space" : "tab"}};
    if (sources)
        for (const auto &key : result.keys())
            sources->insert(key, "Application preferences");
    const auto apply = [&](const QVariantMap &values, const QString &origin) {
        for (auto i = values.cbegin(); i != values.cend(); ++i) {
            result.insert(i.key(), i.value());
            if (sources)
                sources->insert(i.key(), origin);
            if (i.key() == "indent_size" && !values.contains("tab_width") && i.value().toString() != "tab") {
                result.insert("tab_width", i.value());
                if (sources)
                    sources->insert("tab_width", origin);
            }
        }
    };
    if (!workspace.isEmpty())
        apply(loadObject(workspace).value("editor").toObject().toVariantMap(), workspace);
    const auto root = rootForFile(path);
    QString error;
    const auto shared = ProjectPreferences::load(root, error);
    if (error.isEmpty())
        apply(shared.value("editor").toObject().toVariantMap(), ProjectPreferences::path(root));
    apply(settings.value(ProjectPreferences::key(root)).toMap().value("editor").toMap(),
          "Local project overrides");
    if (settings.value("project/editorConfig", true).toBool()) {
        const auto config = EditorConfig::load(path);
        for (auto i = config.values.cbegin(); i != config.values.cend(); ++i) {
            result.insert(i.key(), i.value());
            if (sources)
                sources->insert(i.key(), config.sources.value(i.key()));
            if (i.key() == "indent_size" && !config.values.contains("tab_width") && i.value() != "tab") {
                result.insert("tab_width", i.value());
                if (sources)
                    sources->insert("tab_width", config.sources.value(i.key()));
            }
        }
    }
    return result;
}
void Window::applyProjectEditorSettings(Document *doc) {
    if (!doc || doc->path.isEmpty())
        return;
    const auto settings = effectiveEditorSettings(doc->path);
    bool ok = false;
    int width = settings.value("indent_size").toString().toInt(&ok);
    if (!ok)
        width = settings.value("tab_width", 4).toInt();
    const int tabs = settings.value("tab_width", width).toInt();
    doc->source->applyProjectIndent(qBound(1, width, 16), settings.value("indent_style").toString() != "tab",
                                    qBound(1, tabs, 16));
    doc->setProperty("effectiveEditorSettings", settings);
}
void Window::showEffectiveEditorSettings() {
    if (!current() || current()->path.isEmpty())
        return;
    QMap<QString, QString> origins;
    const auto values = effectiveEditorSettings(current()->path, &origins);
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Effective Editor Settings and Sources"));
    dialog.resize(1000, 500);
    QVBoxLayout layout(&dialog);
    QTreeWidget table;
    table.setHeaderLabels({tr("Setting"), tr("Value"), tr("Source")});
    layout.addWidget(&table);
    for (auto i = values.cbegin(); i != values.cend(); ++i)
        new QTreeWidgetItem(&table, {i.key(), i.value().toString(), origins.value(i.key())});
    QDialogButtonBox b(QDialogButtonBox::Close);
    layout.addWidget(&b);
    connect(&b, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    dialog.exec();
}
void Window::configureRootEditor() {
    if (activeRoot.isEmpty())
        return;
    QString error;
    auto object = ProjectPreferences::load(activeRoot, error);
    if (!error.isEmpty()) {
        problem(error);
        return;
    }
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Root Editor Settings"));
    dialog.resize(800, 500);
    QVBoxLayout layout(&dialog);
    QPlainTextEdit text;
    text.setPlainText(QString::fromUtf8(QJsonDocument(object.value("editor").toObject()).toJson()));
    layout.addWidget(&text);
    QDialogButtonBox b(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    layout.addWidget(&b);
    connect(&b, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(&b, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted)
        return;
    QJsonParseError parse;
    const auto edited = QJsonDocument::fromJson(text.toPlainText().toUtf8(), &parse);
    if (parse.error != QJsonParseError::NoError || !edited.isObject()) {
        problem(tr("Provide a JSON object of EditorConfig-style keys."));
        return;
    }
    object.insert("editor", edited.object());
    if (!RecoveryStore::write(ProjectPreferences::path(activeRoot), QJsonDocument(object).toJson(), error)) {
        problem(error);
        return;
    }
    for (int i = 0; i < tabs.count(); ++i)
        applyProjectEditorSettings(static_cast<Document *>(tabs.widget(i)));
}
void Window::addWorkspaceTools(QMenu *tools) {
    auto *menu = tools->addMenu(tr("Workspace Roots and Environment"));
    menu->addAction(tr("Add Workspace Root…"), this, [this] {
        const auto path = QFileDialog::getExistingDirectory(this, tr("Add Root"));
        if (path.isEmpty() || workspaceRoots.contains(path))
            return;
        openFolderContext(path,0);
    });
    menu->addAction(tr("Remove Selected Root"), this, [this] {
        if (!rootList || !rootList->currentItem())
            return;
        const auto path = rootList->currentItem()->text();
        workspaceRoots.removeAll(path);
        delete rootList->takeItem(rootList->currentRow());
        if (standaloneFolder == path)
            standaloneFolder = workspaceRoots.value(0);
        updateContext();
    });
    rootList = new QListWidget;
    auto *panel = dock(tr("Workspace Roots"), rootList, Qt::RightDockWidgetArea);
    panel->setObjectName("WorkspaceRoots");
    panel->hide();
    menu->addAction(panel->toggleViewAction());
    connect(rootList, &QListWidget::itemActivated, this, [this](QListWidgetItem *item) {
        standaloneFolder = item->text();
        updateContext();
    });
    auto *ec = menu->addAction(tr("Honor EditorConfig"));
    ec->setCheckable(true);
    ec->setChecked(QSettings().value("project/editorConfig", true).toBool());
    connect(ec, &QAction::toggled, this, [this](bool on) {
        QSettings().setValue("project/editorConfig", on);
        for (int i = 0; i < tabs.count(); ++i) {
            auto *d = static_cast<Document *>(tabs.widget(i));
            d->source->applyIndentSettings();
            applyProjectEditorSettings(d);
        }
    });
    for (const auto &entry :
         QList<QPair<QString, QString>>{{"Watch project file changes", "index/watchEnabled"},
                                        {"Index all workspace roots", "index/allWorkspaceRoots"}}) {
        auto *action = menu->addAction(entry.first);
        action->setCheckable(true);
        action->setChecked(QSettings().value(entry.second, true).toBool());
        connect(action, &QAction::toggled, this, [this, entry](bool enabled) {
            QSettings().setValue(entry.second, enabled);
            indexRoot.clear();
            indexWorkspace();
        });
    }
    menu->addAction(tr("Edit Selected Root Settings…"), this, [this] {
        configureRootEditor();
    });
    menu->addAction(tr("Effective Settings / Provenance…"), this, [this] {
        showEffectiveEditorSettings();
    });
    menu->addAction(tr("Detect Build Files / Tool Versions…"), this, [this] {
        discoverProjectTools();
    });
    menu->addAction(tr("Configure WSL Tool Environment…"), this, [this] {
        configureWslProject();
    });
}
void Window::discoverProjectTools() {
    if (activeRoot.isEmpty())
        return;
    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("Build and Tool Discovery — No Build Is Started"));
    dialog->resize(1000, 600);
    auto *layout = new QVBoxLayout(dialog);
    auto *rows = new QTreeWidget(dialog);
    rows->setHeaderLabels({tr("Tool / Build File"), tr("Detected Value / Version")});
    layout->addWidget(rows);
    auto *b = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    layout->addWidget(b);
    connect(b, &QDialogButtonBox::rejected, dialog, &QDialog::close);
    const QMap<QString, QString> build{{"CMakeLists.txt", "cmake --build build"},
                                       {"Makefile", "make"},
                                       {"Cargo.toml", "cargo build"},
                                       {"go.mod", "go build ./..."},
                                       {"pom.xml", "mvn test"},
                                       {"build.gradle", "gradle test"},
                                       {"package.json", "npm test"},
                                       {"pyproject.toml", "python -m pytest"},
                                       {"Gemfile", "bundle exec rake test"}};
    for (auto i = build.cbegin(); i != build.cend(); ++i)
        if (QFileInfo::exists(QDir(activeRoot).filePath(i.key()))) {
            auto *row = new QTreeWidgetItem(rows, {i.key(), i.value()});
            row->setToolTip(1, tr("Suggestion only. Double-click to copy to the local Build task."));
            row->setData(0, Qt::UserRole, i.value());
        }
    connect(rows, &QTreeWidget::itemActivated, dialog, [this](QTreeWidgetItem *row) {
        const auto command = row->data(0, Qt::UserRole).toString();
        if (command.isEmpty())
            return;
        if (QMessageBox::question(this, tr("Configure Build Task"),
                                  tr("Set the local Build task to %1 without running it?").arg(command)) ==
            QMessageBox::Yes)
            QSettings().setValue("projectTasks/" + QString::fromUtf8(activeRoot.toUtf8().toHex()) + "/build",
                                 command);
    });
    for (const auto &name : {"python", "python3", "node", "git", "cmake", "cargo", "rustc", "go", "java",
                             "ruby", "perl", "clang", "gcc"}) {
        const auto path = QStandardPaths::findExecutable(name);
        if (path.isEmpty())
            continue;
        auto *row = new QTreeWidgetItem(rows, {name, path});
        auto *p = new QProcess(dialog);
        auto bytes = std::make_shared<QByteArray>();
        p->setProcessChannelMode(QProcess::MergedChannels);
        connect(p, &QProcess::readyRead, dialog, [p, bytes] {
            *bytes = (*bytes + p->readAll()).left(8192);
        });
        connect(p, &QProcess::finished, dialog, [p, row, bytes](int) {
            *bytes += p->readAll();
            row->setText(1, QString::fromUtf8(*bytes).section('\n', 0, 1));
            p->deleteLater();
        });
        QTimer::singleShot(5000, p, [p] {
            if (p->state() != QProcess::NotRunning)
                p->kill();
        });
        p->setProcessEnvironment(ProjectPreferences::environment(activeRoot));
        p->start(path, QString(name) == "go"     ? QStringList{"version"}
                       : QString(name) == "java" ? QStringList{"-version"}
                                                 : QStringList{"--version"});
    }
    dialog->show();
}
void Window::configureWslProject() {
#ifndef Q_OS_WIN
    problem(tr(
        "WSL integration is available on Windows. Native project tools remain available on this platform."));
#else
    if (activeRoot.isEmpty())
        return;
    const auto executable = QStandardPaths::findExecutable("wsl.exe");
    if (executable.isEmpty()) {
        problem(tr("WSL is not installed or not on PATH."));
        return;
    }
    bool ok;
    const auto distribution = QInputDialog::getText(
        this, tr("WSL Distribution"), tr("Distribution name; leave empty for default. Use :off to disable."),
        QLineEdit::Normal, {}, &ok);
    if (!ok)
        return;
    const auto key = "wsl/" + QString::fromUtf8(activeRoot.toUtf8().toHex());
    if (distribution == ":off") {
        QSettings().remove(key);
        return;
    }
    auto root = QDir::fromNativeSeparators(activeRoot);
    if (root.size() > 2 && root[1] == ':')
        root = "/mnt/" + root.left(1).toLower() + root.mid(2);
    else {
        root = QInputDialog::getText(this, tr("Linux Root Mapping"),
                                     tr("Absolute Linux path corresponding to this Windows project"),
                                     QLineEdit::Normal, root, &ok);
        if (!ok || !root.startsWith('/'))
            return;
    }
    QSettings().setValue(key,
                         QVariantMap{{"enabled", true}, {"distribution", distribution}, {"linuxRoot", root}});
    const auto runtime =
        QInputDialog::getText(this, tr("Optional WSL Runtime / Compiler"),
                              tr("Linux command for Run Current File (empty keeps the current runtime)"),
                              QLineEdit::Normal, {}, &ok);
    if (ok && !runtime.trimmed().isEmpty()) {
        auto args = QProcess::splitCommand(runtime);
        if (!args.isEmpty()) {
            QStringList prefix;
            if (!distribution.isEmpty())
                prefix << "--distribution" << distribution;
            prefix << "--cd" << root << "--exec";
            prefix += args;
            auto local = QSettings().value(ProjectPreferences::key(activeRoot)).toMap();
            local.insert("program", executable);
            local.insert("arguments", prefix);
            QSettings().setValue(ProjectPreferences::key(activeRoot), local);
        }
    }
    statusBar()->showMessage(tr("WSL selected for this root's language servers. Configure the server's Linux "
                                "executable normally; restart existing servers."),
                             10000);
#endif
}
