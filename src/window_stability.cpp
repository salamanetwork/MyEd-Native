#include "extension_host.hpp"
#include "index_process.hpp"
#include "stability.hpp"
#include "version.hpp"
#include "window.hpp"
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QLabel>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPushButton>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QVBoxLayout>

void Window::addStabilityCommands() {
    const auto add = [this](const QString &name, const QString &category, auto callback) {
        auto *a = new QAction(name, this);
        connect(a, &QAction::triggered, this, callback);
        registerCommand(a, category + " / " + name, category);
    };
    add(tr("Completion Settings by Language…"), "Code", [this] { completionPreferences(); });
    auto *large = new QAction(tr("Large File Mode"), this);
    large->setCheckable(true);
    connect(large, &QAction::triggered, this, [this](bool on) {
        if (current()) {
            current()->source->setProperty("largeFileMode", on);
            current()->source->refreshSyntax();
            updateEditorStatus();
        }
    });
    registerCommand(large, "Code / Large File Mode", "Code");
    add(tr("Stability and Performance…"), "Help", [this] {
        stabilityCenter();
    });
    add(tr("Updates…"), "Help", [this] {
        updatesCenter();
    });
    add(tr("Local Settings Backups / Restore…"), "Settings", [this] {
        localSettingsBackups();
    });
    add(tr("Index Cache Maintenance…"), "Workspace", [this] {
        indexCacheMaintenance();
    });
    add(tr("Backup Settings…"), "Settings", [this] {
        QString error;
        const auto path = Stability::backupSettings(&error);
        if (path.isEmpty())
            problem(error);
        else
            QMessageBox::information(this, tr("Local Settings Backup"),
                                     tr("Saved locally:\n%1\nBackups can contain private paths and "
                                        "account-related configuration. Review before sharing.")
                                         .arg(path));
    });
    add(tr("Diagnostic Mode on Next Launch"), "Settings", [this] {
        QSettings().setValue("startup/safeModeNext", true);
        QMessageBox::information(
            this, tr("Diagnostic Mode"),
            tr("The next normal launch will skip session/layout restoration, custom syntax, automatic "
               "language servers and indexing. Save your work and close MyEd when ready. Your existing "
               "session settings will be preserved."));
    });
    add(tr("Reset Layout Only…"), "Settings", [this] {
        if (QMessageBox::question(this, tr("Reset Layout"),
                                  tr("Back up settings, then reset only layout/menu placement? Editor "
                                     "preferences and source files are preserved.")) != QMessageBox::Yes)
            return;
        QString error;
        if (!Stability::resetLayout(error)) {
            problem(error);
            return;
        }
        restoreState(defaultLayout, 1);
        rebuildCommandMenus();
    });
}
void Window::stabilityCenter() {
    if (auto *existing = findChild<QDialog *>("StabilityCenter")) {
        existing->show();
        existing->raise();
        return;
    }
    auto *dialog = new QDialog(this);
    dialog->setObjectName("StabilityCenter");
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("Stability and Performance"));
    dialog->resize(1050, 720);
    auto *layout = new QVBoxLayout(dialog);
    auto *intro =
        new QLabel(Stability::safeMode() ? tr("Diagnostic mode: automatic services and previous session "
                                              "restoration are disabled for this run.")
                                         : tr("Measurements stay local. Memory samples are observed usage; "
                                              "index budgets are estimates, not hard process limits."),
                   dialog);
    intro->setWordWrap(true);
    layout->addWidget(intro);
    auto *tabsView = new QTabWidget(dialog);
    layout->addWidget(tabsView);
    auto *performance = new QTreeWidget(tabsView);
    performance->setHeaderLabels({tr("Measurement"), tr("Value"), tr("Details")});
    performance->setColumnWidth(0, 280);
    performance->setRootIsDecorated(false);
    tabsView->addTab(performance, tr("Performance"));
    auto *index = new QPlainTextEdit(tabsView);
    index->setReadOnly(true);
    tabsView->addTab(index, tr("Index Details"));
    auto *extensionsView = new QTreeWidget(tabsView);
    extensionsView->setRootIsDecorated(false);
    extensionsView->setHeaderLabels(
        {tr("Extension"), tr("State"), tr("Memory MiB"), tr("CPU seconds"), tr("Pending / timeouts")});
    tabsView->addTab(extensionsView, tr("Extensions"));
    auto *components = new QTextBrowser(tabsView);
    components->setHtml(
        tr("<h3>MyEd Native %1</h3><p>Qt %2 · C++20 · libvterm · Fira Code.</p><p>Installed license texts: "
           "<code>share/MyEd/licenses</code> and <code>bin/fonts/FiraCode-LICENSE.txt</code>.</p><p>Qt "
           "licensing information: <a href='https://www.qt.io/licensing/'>qt.io/licensing</a>. libvterm uses "
           "the MIT license; Fira Code uses the SIL Open Font License. Application license status is listed "
           "in the repository; no new license terms are assigned here.</p><p>Windows crash dumps need the "
           "matching MyEd.exe and MyEd.pdb from the same CI build. A dump can contain sensitive memory. Dump "
           "capture is opt-in and best effort; a debugger or abnormal OS termination can bypass capture.</p>")
            .arg(QCoreApplication::applicationVersion(), qVersion()));
    components->setOpenExternalLinks(true);
    components->append(tr("<p>Build: %1</p>").arg(MYED_BUILD_ID));
    tabsView->addTab(components, tr("Components / Diagnostics"));
    auto *controls = new QHBoxLayout;
    layout->addLayout(controls);
    auto *live = new QCheckBox(tr("Live measurements"), dialog);
    live->setChecked(true);
    controls->addWidget(live);
    const auto button = [&](const QString &text, auto fn) {
        auto *b = new QPushButton(text, dialog);
        controls->addWidget(b);
        connect(b, &QPushButton::clicked, dialog, fn);
        return b;
    };
    const auto exportReport = [this, dialog] {
        auto report = Stability::performanceReport();
        auto details = lastIndexReport;
        if (indexService)
            details = indexService->summary();
        report.insert("index", details);
        QJsonArray hosts;
        for (auto host : extensions)
            if (host)
                hosts.append(host->health());
        report.insert("extensions", hosts);
        const auto path = QFileDialog::getSaveFileName(dialog, tr("Export Local Report"),
                                                       "MyEd-performance.json", "JSON (*.json)");
        if (path.isEmpty())
            return;
        QSaveFile f(path);
        const auto bytes = QJsonDocument(report).toJson();
        if (!f.open(QIODevice::WriteOnly) || f.write(bytes) != bytes.size() || !f.commit())
            problem(f.errorString());
    };
    button(tr("Export Report…"), exportReport);
    button(tr("Settings…"), [this] {
        settingsCenter();
    });
    button(tr("Local Reports Folder"), [] {
        QDesktopServices::openUrl(QUrl::fromLocalFile(Stability::dataFolder()));
    });
    button(tr("Stop Extension"), [this, extensionsView] {
        const auto *row = extensionsView->currentItem();
        if (row)
            if (auto host = extensions.value(row->data(0, Qt::UserRole).toString()))
                host->stop();
    });
    button(tr("Restart Extension"), [this, extensionsView] {
        const auto *row = extensionsView->currentItem();
        if (!row)
            return;
        auto host = extensions.value(row->data(0, Qt::UserRole).toString());
        if (!host)
            return;
        host->stop();
        QTimer::singleShot(200, host, [host] {
            if (host)
                host->start();
        });
    });
    button(tr("Permissions…"), [this, dialog, extensionsView] {
        const auto *row = extensionsView->currentItem();
        if (!row)
            return;
        auto host = extensions.value(row->data(0, Qt::UserRole).toString());
        if (!host)
            return;
        QDialog review(dialog);
        review.setWindowTitle(tr("Host Protocol Permissions"));
        QVBoxLayout box(&review);
        QLabel note(
            tr("These controls restrict what MyEd sends/accepts through its extension protocol. The external "
               "process still has your operating-system account's file and network access."));
        note.setWordWrap(true);
        box.addWidget(&note);
        QCheckBox context(tr("Send file/selection context")), edit(tr("Accept selection edits")),
            panels(tr("Accept panel updates"));
        context.setChecked(host->permissions().contains("context"));
        edit.setChecked(host->permissions().contains("selection-edit"));
        panels.setChecked(host->permissions().contains("panels"));
        box.addWidget(&context);
        box.addWidget(&edit);
        box.addWidget(&panels);
        QDialogButtonBox buttons(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
        box.addWidget(&buttons);
        connect(&buttons, &QDialogButtonBox::accepted, &review, &QDialog::accept);
        connect(&buttons, &QDialogButtonBox::rejected, &review, &QDialog::reject);
        if (review.exec() == QDialog::Accepted && host) {
            QSet<QString> allowed;
            if (context.isChecked())
                allowed.insert("context");
            if (edit.isChecked())
                allowed.insert("selection-edit");
            if (panels.isChecked())
                allowed.insert("panels");
            host->setAllowed(allowed);
            QSettings().setValue("extensions/permissions/" + host->manifest.id,
                                 QStringList(allowed.values()));
        }
    });
    auto *verify = button(tr("Verify Installation"), [] {});
    auto integrityBusy = std::make_shared<bool>(false);
    connect(verify, &QPushButton::clicked, dialog, [this, dialog, verify, index, tabsView, integrityBusy] {
        const auto root = QDir::cleanPath(QCoreApplication::applicationDirPath() + "/..");
        if (!QFileInfo::exists(root + "/integrity.json")) {
            problem(tr("No installed integrity manifest found. Use the packaged installer; a development "
                       "build may not include one."));
            return;
        }
        auto temp = std::make_shared<QTemporaryDir>();
        if (!temp->isValid())
            return;
        auto *worker = new QProcess(dialog);
        guardProcessTree(worker);
        verify->setEnabled(false);
        *integrityBusy = true;
        index->setPlainText(tr("Checking installed file hashes in a separate process…"));
        tabsView->setCurrentWidget(index);
        connect(worker, &QProcess::finished, dialog, [worker, temp, verify, index, integrityBusy](int code) {
            *integrityBusy = false;
            verify->setEnabled(true);
            QFile f(temp->filePath("report.json"));
            if (f.open(QIODevice::ReadOnly))
                index->setPlainText(QString::fromUtf8(f.read(1024 * 1024)));
            else
                index->setPlainText(
                    QObject::tr("Integrity check failed (%1): %2").arg(code).arg(worker->errorString()));
            worker->deleteLater();
        });
        connect(worker, &QProcess::errorOccurred, dialog,
                [worker, verify, index, integrityBusy](QProcess::ProcessError e) {
                    if (e == QProcess::FailedToStart) {
                        *integrityBusy = false;
                        verify->setEnabled(true);
                        index->setPlainText(worker->errorString());
                        worker->deleteLater();
                    }
                });
        connect(dialog, &QDialog::finished, worker, [worker] {
            killProcessTree(worker);
            worker->disconnect();
        });
        worker->start(QCoreApplication::applicationFilePath(),
                      {"--integrity-worker", root, temp->filePath("report.json")});
    });
    const auto refresh = [this, dialog, performance, index, extensionsView, live, integrityBusy] {
        if (!dialog->isVisible() || !live->isChecked())
            return;
        performance->clear();
        const auto report = Stability::performanceReport();
        const auto usage = report.value("mainProcess").toObject();
        new QTreeWidgetItem(performance, {tr("Main process RSS"),
                                          QString::number(usage.value("rssMiB").toDouble(), 'f', 1), "MiB"});
        new QTreeWidgetItem(performance, {tr("Main process CPU"),
                                          QString::number(usage.value("cpuSeconds").toDouble(), 'f', 2),
                                          tr("cumulative seconds; not CPU percent")});
        new QTreeWidgetItem(performance,
                            {tr("UI lag events"), QString::number(report.value("uiLagEvents").toInt()),
                             tr("Worst delay: %1 ms").arg(report.value("worstUiLagMs").toDouble())});
        auto samples = report.value("samples").toArray();
        for (int i = samples.size() - 1; i >= qMax(0, int(samples.size()) - 60); --i) {
            const auto o = samples[i].toObject();
            new QTreeWidgetItem(performance, {o.value("kind").toString(),
                                              QString::number(o.value("ms").toDouble()) + " ms",
                                              o.value("detail").toString()});
        }
        if (indexService && !indexService->finished) {
            const auto usage = Stability::processUsage(indexService->pid());
            new QTreeWidgetItem(performance, {tr("Index worker RSS"),
                                              usage.contains("rssMiB")
                                                  ? QString::number(usage.value("rssMiB").toDouble(), 'f', 1)
                                                  : tr("Unavailable"),
                                              tr("MiB; separate process")});
        }
        if (!*integrityBusy && indexService && !indexService->finished)
            index->setPlainText(QString::fromUtf8(QJsonDocument(indexService->summary()).toJson()));
        else if (index->toPlainText().isEmpty())
            index->setPlainText(QString::fromUtf8(QJsonDocument(lastIndexReport).toJson()));
        const auto selected = extensionsView->currentItem()
                                  ? extensionsView->currentItem()->data(0, Qt::UserRole).toString()
                                  : QString();
        extensionsView->clear();
        for (auto host : extensions)
            if (host) {
                const auto h = host->health();
                const auto usage = Stability::processUsage(qint64(h.value("pid").toDouble()));
                auto *row = new QTreeWidgetItem(
                    extensionsView,
                    {host->manifest.name,
                     h.value("ready").toBool()     ? tr("Ready")
                     : h.value("running").toBool() ? tr("Initializing / stopping")
                                                   : tr("Stopped"),
                     usage.contains("rssMiB") ? QString::number(usage.value("rssMiB").toDouble(), 'f', 1)
                                              : tr("Unavailable"),
                     usage.contains("cpuSeconds")
                         ? QString::number(usage.value("cpuSeconds").toDouble(), 'f', 2)
                         : tr("Unavailable"),
                     QString("%1 / %2").arg(h.value("pending").toInt()).arg(h.value("timeouts").toInt())});
                row->setData(0, Qt::UserRole, host->manifest.id);
                if (host->manifest.id == selected)
                    extensionsView->setCurrentItem(row);
            }
    };
    auto *timer = new QTimer(dialog);
    timer->setInterval(1000);
    connect(timer, &QTimer::timeout, dialog, refresh);
    timer->start();
    auto *close = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    layout->addWidget(close);
    connect(close, &QDialogButtonBox::rejected, dialog, &QDialog::close);
    dialog->show();
    refresh();
}
void Window::updatesCenter() {
    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("Updates — Review Before Download"));
    dialog->resize(900, 620);
    auto *layout = new QVBoxLayout(dialog);
    auto *channel = new QComboBox(dialog);
    channel->addItems({"stable", "preview"});
    channel->setCurrentText(QSettings().value("updates/channel", "stable").toString());
    layout->addWidget(channel);
    auto *status = new QLabel(tr("Current version: %1. Checking contacts the public GitHub releases API only "
                                 "when you click Check. Download and installation stay manual.")
                                  .arg(QCoreApplication::applicationVersion()),
                              dialog);
    status->setWordWrap(true);
    layout->addWidget(status);
    auto *releases = new QListWidget(dialog);
    layout->addWidget(releases);
    auto *notes = new QTextBrowser(dialog);
    layout->addWidget(notes);
    connect(notes, &QTextBrowser::anchorClicked, dialog, [](const QUrl &u) {
        if (u.scheme() == "https")
            QDesktopServices::openUrl(u);
    });
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    auto *check = buttons->addButton(tr("Check"), QDialogButtonBox::ActionRole);
    auto *open = buttons->addButton(tr("Open Release Page"), QDialogButtonBox::ActionRole);
    open->setEnabled(false);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::close);
    auto *network = new QNetworkAccessManager(dialog);
    connect(channel, &QComboBox::currentTextChanged, dialog, [releases, notes, open](const QString &v) {
        QSettings().setValue("updates/channel", v);
        releases->clear();
        notes->clear();
        open->setEnabled(false);
    });
    connect(releases, &QListWidget::currentItemChanged, dialog, [notes, open](QListWidgetItem *row) {
        notes->setMarkdown(row ? row->data(Qt::UserRole + 1).toString() : QString());
        open->setEnabled(row);
    });
    connect(open, &QPushButton::clicked, dialog, [releases] {
        if (auto *row = releases->currentItem()) {
            const QUrl u(row->data(Qt::UserRole).toString());
            if (Stability::validReleaseUrl(u))
                QDesktopServices::openUrl(u);
        }
    });
    connect(check, &QPushButton::clicked, dialog, [dialog, network, check, channel, status, releases] {
        check->setEnabled(false);
        channel->setEnabled(false);
        releases->clear();
        status->setText(QObject::tr("Checking releases…"));
        QNetworkRequest request(
            QUrl(channel->currentText() == "stable"
                     ? "https://api.github.com/repos/salamanetwork/MyEd-Native/releases/latest"
                     : "https://api.github.com/repos/salamanetwork/MyEd-Native/releases?per_page=20"));
        request.setRawHeader("Accept", "application/vnd.github+json");
        request.setRawHeader("User-Agent", "MyEd-Native");
        request.setTransferTimeout(15000);
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
        auto *reply = network->get(request);
        auto bytes = std::make_shared<QByteArray>();
        reply->setReadBufferSize(65536);
        QObject::connect(reply, &QIODevice::readyRead, reply, [reply, bytes] {
            *bytes += reply->readAll();
            if (bytes->size() > 1024 * 1024)
                reply->abort();
        });
        QTimer::singleShot(20000, reply, [reply] {
            if (!reply->isFinished())
                reply->abort();
        });
        QObject::connect(
            reply, &QNetworkReply::finished, dialog, [reply, bytes, check, channel, status, releases] {
                check->setEnabled(true);
                channel->setEnabled(true);
                *bytes += reply->readAll();
                const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                if (code == 404) {
                    status->setText(QObject::tr("No published release is available. Development CI "
                                                "installers are separate from published releases."));
                    reply->deleteLater();
                    return;
                }
                if (reply->error() != QNetworkReply::NoError || code != 200 || bytes->size() > 1024 * 1024) {
                    status->setText(QObject::tr("Update check failed (%1): %2. No files were installed.")
                                        .arg(code)
                                        .arg(reply->errorString()));
                    reply->deleteLater();
                    return;
                }
                QJsonParseError error;
                const auto data = QJsonDocument::fromJson(*bytes, &error);
                if (error.error != QJsonParseError::NoError || (!data.isArray() && !data.isObject())) {
                    status->setText(QObject::tr("Invalid release response"));
                    reply->deleteLater();
                    return;
                }
                const auto updates =
                    Stability::selectUpdates(data.isArray() ? data.array() : QJsonArray{data.object()},
                                             channel->currentText(), QCoreApplication::applicationVersion());
                for (const auto &v : updates) {
                    const auto o = v.toObject();
                    auto *row = new QListWidgetItem(
                        o.value("tag_name").toString() + " — " + o.value("name").toString(), releases);
                    row->setData(Qt::UserRole, o.value("html_url").toString());
                    row->setData(Qt::UserRole + 1, o.value("body").toString().left(200000));
                }
                status->setText(
                    updates.isEmpty()
                        ? QObject::tr("No newer published release in this channel. Development CI artifacts "
                                      "are separate from GitHub releases.")
                        : QObject::tr(
                              "Review the release notes, then open the release page to download manually."));
                if (releases->count())
                    releases->setCurrentRow(0);
                reply->deleteLater();
            });
    });
    dialog->show();
}
