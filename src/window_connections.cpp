#include "git_client.hpp"
#include "project_operations.hpp"
#include "window.hpp"
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>
#include <QVBoxLayout>

void Window::githubConnection() {
    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("GitHub Connection"));
    dialog->resize(850, 550);
    auto *layout = new QVBoxLayout(dialog);
    auto *intro = new QLabel(tr("Git works locally without a GitHub login. GitHub authorization is handled "
                                "by the installed GitHub CLI (gh), using its browser/device flow and "
                                "credential storage. MyEd does not request or store your password or token."),
                             dialog);
    intro->setWordWrap(true);
    layout->addWidget(intro);
    auto *status = new QLabel(dialog);
    layout->addWidget(status);
    auto *output = new QPlainTextEdit(dialog);
    output->setReadOnly(true);
    output->document()->setMaximumBlockCount(1500);
    layout->addWidget(output);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    layout->addWidget(buttons);
    auto *check = buttons->addButton(tr("Check Connection"), QDialogButtonBox::ActionRole);
    auto *login = buttons->addButton(tr("Authorize…"), QDialogButtonBox::ActionRole);
    auto *next = buttons->addButton(tr("Continue / Enter"), QDialogButtonBox::ActionRole);
    auto *setup = buttons->addButton(tr("Use Account for Git…"), QDialogButtonBox::ActionRole);
    auto *logout = buttons->addButton(tr("Disconnect…"), QDialogButtonBox::ActionRole);
    auto *stop = buttons->addButton(tr("Cancel Operation"), QDialogButtonBox::ActionRole);
    auto *install = buttons->addButton(tr("GitHub CLI Website"), QDialogButtonBox::ActionRole);
    const auto gh = QStandardPaths::findExecutable("gh");
    auto *process = new QProcess(dialog);
    guardProcessTree(process);
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("NO_COLOR", "1");
    env.insert("GH_PAGER", "cat");
    process->setProcessEnvironment(env);
    process->setProcessChannelMode(QProcess::MergedChannels);
    const auto redact = [](QString text) {
        text.replace(QRegularExpression(R"((?:gh[pousr]_[A-Za-z0-9_]+|github_pat_[A-Za-z0-9_]+))"),
                     "[redacted token]");
        return text;
    };
    connect(process, &QProcess::readyRead, dialog, [process, output, redact] {
        output->moveCursor(QTextCursor::End);
        output->insertPlainText(redact(QString::fromUtf8(process->readAll())));
    });
    connect(process, &QProcess::finished, dialog, [process, status](int code) {
        status->setText(
            code == 0
                ? (process->property("checkingAuth").toBool()
                       ? QObject::tr("GitHub account authentication verified.")
                       : QObject::tr("Operation completed. Use Check Connection to verify account status."))
                : QObject::tr("Operation failed or canceled (%1): %2").arg(code).arg(process->errorString()));
    });
    connect(process, &QProcess::errorOccurred, dialog, [process, status] {
        status->setText(process->errorString());
    });
    const auto run = [dialog, process, status, output, gh](const QStringList &args, bool confirm) {
        if (process->state() != QProcess::NotRunning)
            return;
        if (gh.isEmpty()) {
            status->setText(QObject::tr(
                "GitHub CLI is not installed or not on PATH. Install gh, then reopen this window."));
            return;
        }
        if (confirm &&
            QMessageBox::question(dialog, QObject::tr("Review GitHub Operation"),
                                  QObject::tr("Run GitHub CLI on this computer?\n%1 %2\nAuthorization and "
                                              "account changes affect this gh installation.")
                                      .arg(gh, args.join(' '))) != QMessageBox::Yes)
            return;
        output->clear();
        process->setProperty("checkingAuth", args.value(1) == "status");
        status->setText(QObject::tr("Running…"));
        process->start(gh, args);
    };
    connect(check, &QPushButton::clicked, dialog, [run] {
        run({"auth", "status", "--hostname", "github.com"}, false);
    });
    connect(login, &QPushButton::clicked, dialog, [run] {
        run({"auth", "login", "--hostname", "github.com", "--git-protocol", "https", "--web"}, true);
    });
    connect(next, &QPushButton::clicked, dialog, [process] {
        if (process->state() == QProcess::Running)
            process->write("\n");
    });
    connect(setup, &QPushButton::clicked, dialog, [run] {
        run({"auth", "setup-git", "--hostname", "github.com"}, true);
    });
    connect(logout, &QPushButton::clicked, dialog, [dialog, run] {
        bool ok;
        const auto user = QInputDialog::getText(dialog, QObject::tr("Disconnect GitHub CLI Account"),
                                                QObject::tr("Account login to sign out from this computer"),
                                                QLineEdit::Normal, {}, &ok);
        if (ok && !user.trimmed().isEmpty())
            run({"auth", "logout", "--hostname", "github.com", "--user", user.trimmed()}, true);
    });
    connect(stop, &QPushButton::clicked, dialog, [process] {
        killProcessTree(process);
    });
    connect(install, &QPushButton::clicked, dialog, [] {
        QDesktopServices::openUrl(QUrl("https://cli.github.com/"));
    });
    connect(buttons, &QDialogButtonBox::rejected, dialog, [dialog, process] {
        if (process->state() != QProcess::NotRunning)
            killProcessTree(process);
        dialog->close();
    });
    connect(dialog, &QDialog::finished, dialog, [process] {
        if (process->state() != QProcess::NotRunning)
            killProcessTree(process);
    });
    dialog->show();
    status->setText(gh.isEmpty() ? tr("GitHub CLI is required for authorization.")
                                 : tr("Ready. Check Connection reads account status; authorization starts "
                                      "only when you choose Authorize."));
}
void Window::repositoryConnection() {
    const auto root =
        activeRoot.isEmpty() && current() ? QFileInfo(current()->path).absolutePath() : activeRoot;
    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("Repository Connection"));
    dialog->resize(850, 450);
    auto *layout = new QVBoxLayout(dialog);
    auto *view = new QPlainTextEdit(dialog);
    view->setReadOnly(true);
    layout->addWidget(view);
    auto *close = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    layout->addWidget(close);
    connect(close, &QDialogButtonBox::rejected, dialog, &QDialog::close);
    dialog->show();
    if (root.isEmpty()) {
        view->setPlainText(tr("Open a local repository first."));
        return;
    }
    GitTools::run(dialog, root, {"remote", "-v"}, [view, root](GitTools::Result r) {
        auto text = QString::fromUtf8(r.output + r.error);
        text.replace(QRegularExpression(R"((https?://)[^\s/@]+(?::[^\s/@]*)?@)"), "\\1[redacted]@");
        view->setPlainText(
            QObject::tr("Local root: %1\n\nRemotes:\n%2\n\nLocal Git status and commits do not require "
                        "GitHub login. Remote credentials are handled by Git / its credential helper; use "
                        "GitHub Connection to manage gh authorization.")
                .arg(root, text));
    });
}
void Window::editGitIgnore() {
    auto root = activeRoot;
    if (root.isEmpty() && current())
        root = QFileInfo(current()->path).absolutePath();
    if (root.isEmpty()) {
        problem(tr("Open a project folder first."));
        return;
    }
    GitTools::run(this, root, {"rev-parse", "--show-toplevel"}, [this, root](GitTools::Result r) {
        const auto folder = r.ok() ? QString::fromUtf8(r.output).trimmed() : root;
        const auto path = QDir(folder).filePath(".gitignore");
        for (int i = 0; i < tabs.count(); ++i)
            if (static_cast<Document *>(tabs.widget(i))->path == path) {
                tabs.setCurrentIndex(i);
                return;
            }
        if (QFileInfo::exists(path)) {
            openFile(path);
            return;
        }
        if (QMessageBox::question(this, tr("Create .gitignore"),
                                  tr("Create an editable ignore file here?\n%1").arg(path)) !=
            QMessageBox::Yes)
            return;
        addDocument(
            path, "# Add project-specific ignore patterns below.\n# Examples: build/   *.log   !keep.log\n");
        current()->setLanguage("Git Ignore");
        current()->markRecovered();
        label(current());
    });
}
