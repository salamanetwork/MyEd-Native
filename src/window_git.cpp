#include "git_client.hpp"
#include "window.hpp"
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSaveFile>
#include <QSplitter>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QVBoxLayout>

void Window::showGit(const QString &initialOperation) {
    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("Git Review and Repository Tools"));
    dialog->resize(1200, 780);
    auto *layout = new QVBoxLayout(dialog);
    auto *repository = new QComboBox(dialog);
    repository->setEditable(true);
    QStringList roots = workspaceRoots;
    if (!activeRoot.isEmpty() && !roots.contains(activeRoot))
        roots.prepend(activeRoot);
    for (const auto &p : projects)
        if (!roots.contains(p.root))
            roots.append(p.root);
    for (const auto &p : projects) roots.append(p.folders);
    roots.removeDuplicates();
    if (roots.isEmpty() && current())
        roots.append(QFileInfo(current()->path).absolutePath());
    repository->addItems(roots);
    layout->addWidget(repository);
    auto *status = new QLabel(dialog);
    layout->addWidget(status);
    auto *split = new QSplitter(dialog);
    auto *files = new QTreeWidget(split);
    files->setHeaderLabels({tr("State"), tr("File")});
    files->setSelectionMode(QAbstractItemView::ExtendedSelection);
    auto *diff = new QPlainTextEdit(split);
    diff->setReadOnly(true);
    diff->setFont(codeFont());
    layout->addWidget(split);
    auto *hunks = new QComboBox(dialog);
    layout->addWidget(hunks);
    auto *notes = new QPlainTextEdit(dialog);
    notes->setPlaceholderText(tr("Local review notes / commit message"));
    notes->setMaximumHeight(100);
    layout->addWidget(notes);
    auto *operationFilter=new QLineEdit(dialog);operationFilter->setPlaceholderText(tr("Find a Git action: commit, branch, stash, worktree…"));layout->addWidget(operationFilter);
    auto *operations = new QListWidget(dialog);operations->setMaximumHeight(150);
    operations->addItems({"Refresh",
                          "Diff Working File",
                          "Diff Staged File",
                          "Stage Selected Files",
                          "Unstage Selected Files",
                          "Stage Hunk",
                          "Unstage Hunk",
                          "Discard Hunk",
                          "Commit Staged",
                          "Edit Commit Template",
                          "File History",
                          "Blame Current Line",
                          "Compare File with Ref",
                          "Compare Two Refs",
                          "Resolve Conflict",
                          "Create Branch",
                          "Switch Branch",
                          "List Branches",
                          "List Stashes",
                          "Preview Stash",
                          "Apply Stash",
                          "Drop Stash",
                          "Create Stash",
                          "Ignore Reason",
                          "List Ignored Files",
                          "List Worktrees",
                          "Open Worktree in New Window",
                          "Add Worktree",
                          "Remove Worktree",
                          "Save Review Notes"});
    layout->addWidget(operations);
    operations->setCurrentRow(0);
    if(!initialOperation.isEmpty()){const auto matches=operations->findItems(initialOperation,Qt::MatchExactly);if(!matches.isEmpty())operations->setCurrentItem(matches.first());}
    connect(operationFilter,&QLineEdit::textChanged,dialog,[operations](const QString &text){for(int i=0;i<operations->count();++i)operations->item(i)->setHidden(!operations->item(i)->text().contains(text,Qt::CaseInsensitive));});

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    auto *run = buttons->addButton(operations->currentItem()->text(), QDialogButtonBox::ActionRole);
    connect(operations,&QListWidget::currentTextChanged,run,&QPushButton::setText);
    auto *cancel = buttons->addButton(tr("Stop Git Command"), QDialogButtonBox::ActionRole);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::close);
    struct State {
        QString root, patchKind, patchFile, patchRoot;
        QByteArray patch;
        QList<GitTools::Hunk> hunks;
        QPointer<QProcess> process;
        bool busy = false;
    };
    auto state = std::make_shared<State>();
    state->root = repository->currentText();
    auto execute = std::make_shared<
        std::function<void(QStringList, QByteArray, std::function<void(GitTools::Result)>)>>();
    *execute = [dialog, status, run, state](QStringList args, QByteArray input,
                                            std::function<void(GitTools::Result)> after) {
        if (state->busy)
            return;
        state->busy = true;
        run->setEnabled(false);
        status->setText("git " + args.join(' '));
        state->process = GitTools::run(
            dialog, state->root, args,
            [status, run, state, after](GitTools::Result result) {
                state->busy = false;
                run->setEnabled(true);
                status->setText(result.ok() ? QObject::tr("Completed")
                                            : QObject::tr("Git failed (%1): %2")
                                                  .arg(result.code)
                                                  .arg(QString::fromUtf8(result.error.left(4000))));
                after(result);
            },
            input);
    };
    auto refresh = std::make_shared<std::function<void()>>();
    *refresh = [execute, state, files, status] {
        (*execute)({"status", "--porcelain=v1", "-z", "--untracked-files=all"}, {},
                   [files, status](GitTools::Result r) {
                       if (!r.ok())
                           return;
                       files->clear();
                       for (const auto &s : GitTools::status(r.output)) {
                           auto *row = new QTreeWidgetItem(files, {s.state, s.path});
                           row->setData(0, Qt::UserRole, s.path);
                           row->setData(0, Qt::UserRole + 1, s.original);
                       }
                       status->setText(QObject::tr("%1 changed files").arg(files->topLevelItemCount()));
                   });
    };
    const auto showPatch = [state, diff, hunks](const QByteArray &patch) {
        state->patchKind.clear();
        state->patchFile.clear();
        state->patchRoot.clear();
        state->patch = patch;
        state->hunks = GitTools::hunks(patch);
        diff->setPlainText(QString::fromUtf8(patch));
        hunks->clear();
        for (const auto &h : state->hunks)
            hunks->addItem(h.header);
    };
    const auto selectedPath = [files]() {
        return files->currentItem() ? files->currentItem()->data(0, Qt::UserRole).toString() : QString();
    };
    connect(cancel, &QPushButton::clicked, dialog, [state] {
        if (state->process)
            killProcessTree(state->process);
    });
    connect(repository, &QComboBox::currentTextChanged, dialog, [state](const QString &root) {
        if (!state->busy)
            state->root = root;
    });
    connect(hunks, &QComboBox::currentIndexChanged, dialog, [state, diff](int i) {
        if (i < 0 || i >= state->hunks.size())
            return;
        const auto text = diff->toPlainText();
        auto c = diff->textCursor();
        const auto pos = text.indexOf(state->hunks[i].header);
        if (pos >= 0) {
            c.setPosition(pos);
            diff->setTextCursor(c);
            diff->centerCursor();
        }
    });
    connect(files, &QTreeWidget::itemActivated, dialog, [execute, selectedPath, showPatch, state] {
        const auto path = selectedPath();
        if (!GitTools::safeRelative(path))
            return;
        (*execute)({"diff", "--no-ext-diff", "--no-color", "--", path}, {},
                   [showPatch, state, path](GitTools::Result r) {
                       if (r.ok()) {
                           showPatch(r.output);
                           state->patchKind = "working";
                           state->patchFile = path;
                           state->patchRoot = state->root;
                       }
                   });
    });
    connect(
        run, &QPushButton::clicked, dialog,
        [this, dialog, operations, repository, status, files, diff, hunks, notes, state, execute, refresh,
         showPatch, selectedPath] {
            state->root = repository->currentText();
            const auto op = operations->currentItem()?operations->currentItem()->text():QString(), path = selectedPath();
            const auto prompt = [dialog](const QString &title, const QString &label,
                                         const QString &initial = QString()) {
                bool ok;
                const auto result =
                    QInputDialog::getText(dialog, title, label, QLineEdit::Normal, initial, &ok);
                return ok ? result : QString();
            };
            const auto confirm = [dialog](const QString &message) {
                return QMessageBox::question(dialog, QObject::tr("Review Git Operation"), message) ==
                       QMessageBox::Yes;
            };
            const auto output = [diff](GitTools::Result r) {
                diff->setPlainText(
                    QString::fromUtf8(r.output + (r.error.isEmpty() ? QByteArray() : "\n" + r.error)));
            };
            if (op == "Refresh") {
                (*refresh)();
                return;
            }
            if (op == "Diff Working File" || op == "Diff Staged File") {
                if (!GitTools::safeRelative(path))
                    return;
                QStringList args{"diff", "--no-ext-diff", "--no-color"};
                if (op.contains("Staged"))
                    args.append("--cached");
                args << "--" << path;
                (*execute)(args, {}, [showPatch, state, path, op](GitTools::Result r) {
                    if (r.ok()) {
                        showPatch(r.output);
                        state->patchKind = op.contains("Staged") ? "staged" : "working";
                        state->patchFile = path;
                        state->patchRoot = state->root;
                    }
                });
                return;
            }
            if (op == "Stage Selected Files" || op == "Unstage Selected Files") {
                QStringList args = op.startsWith("Stage") ? QStringList{"add", "--"}
                                                          : QStringList{"restore", "--staged", "--"};
                for (auto *row : files->selectedItems()) {
                    const auto p = row->data(0, Qt::UserRole).toString();
                    if (GitTools::safeRelative(p))
                        args.append(p);
                    const auto old = row->data(0, Qt::UserRole + 1).toString();
                    if (GitTools::safeRelative(old))
                        args.append(old);
                }
                if (args.size() <= (op.startsWith("Stage") ? 2 : 3))
                    return;
                if (!confirm(args.join(' ')))
                    return;
                (*execute)(args, {}, [refresh](GitTools::Result r) {
                    if (r.ok())
                        (*refresh)();
                });
                return;
            }
            if (op.endsWith("Hunk")) {
                const int i = hunks->currentIndex();
                if (i < 0 || i >= state->hunks.size())
                    return;
                const auto patch = state->hunks[i].patch;
                if (state->patchRoot != state->root || state->patchFile.isEmpty() ||
                    (op == "Unstage Hunk" ? state->patchKind != "staged" : state->patchKind != "working")) {
                    status->setText(
                        tr("Preview the appropriate working/staged file diff again before applying a hunk."));
                    return;
                }
                if (op == "Discard Hunk") {
                    for (int n = 0; n < tabs.count(); ++n) {
                        auto *d = static_cast<Document *>(tabs.widget(n));
                        if (d->isDirty() &&
                            QFileInfo(d->path).canonicalFilePath() ==
                                QFileInfo(QDir(state->root).filePath(state->patchFile)).canonicalFilePath()) {
                            status->setText(
                                tr("Save or resolve the dirty editor before discarding a disk hunk."));
                            return;
                        }
                    }
                }
                if (!confirm(tr("Apply this operation to the displayed hunk?\n%1\n%2")
                                 .arg(op, QString::fromUtf8(patch.left(8000)))))
                    return;
                QStringList args{"apply"};
                if (op != "Discard Hunk")
                    args.append("--cached");
                if (op != "Stage Hunk")
                    args.append("--reverse");
                args.append("--check");
                (*execute)(args, patch, [execute, refresh, args, patch](GitTools::Result checked) mutable {
                    if (!checked.ok())
                        return;
                    args.removeAll("--check");
                    (*execute)(args, patch, [refresh](GitTools::Result r) {
                        if (r.ok())
                            (*refresh)();
                    });
                });
                return;
            }
            if (op == "Edit Commit Template") {
                bool ok;
                const auto t = QInputDialog::getMultiLineText(
                    dialog, tr("Commit Template"), tr("Default message template"),
                    QSettings().value("git/commitTemplate").toString(), &ok);
                if (ok)
                    QSettings().setValue("git/commitTemplate", t);
                return;
            }
            if (op == "Commit Staged") {
                (*execute)({"diff", "--cached", "--no-ext-diff", "--no-color"}, {},
                           [this, dialog, notes, diff, execute, refresh](GitTools::Result r) {
                               if (!r.ok() || r.output.trimmed().isEmpty())
                                   return;
                               QDialog review(dialog);
                               review.setWindowTitle(tr("Review Staged Commit"));
                               review.resize(950, 650);
                               QVBoxLayout layout(&review);
                               QPlainTextEdit patch;
                               patch.setReadOnly(true);
                               patch.setPlainText(QString::fromUtf8(r.output));
                               layout.addWidget(&patch);
                               QPlainTextEdit message;
                               message.setPlainText(notes->toPlainText().isEmpty()
                                                        ? QSettings().value("git/commitTemplate").toString()
                                                        : notes->toPlainText());
                               message.setMaximumHeight(140);
                               layout.addWidget(&message);
                               QDialogButtonBox b(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
                               layout.addWidget(&b);
                               connect(&b, &QDialogButtonBox::accepted, &review, &QDialog::accept);
                               connect(&b, &QDialogButtonBox::rejected, &review, &QDialog::reject);
                               if (review.exec() == QDialog::Accepted &&
                                   !message.toPlainText().trimmed().isEmpty())
                                   (*execute)({"commit", "--file", "-"}, message.toPlainText().toUtf8(),
                                              [refresh, notes, diff](GitTools::Result committed) {
                                                  diff->setPlainText(
                                                      QString::fromUtf8(committed.output + committed.error));
                                                  if (committed.ok()) {
                                                      notes->clear();
                                                      (*refresh)();
                                                  }
                                              });
                           });
                return;
            }
            if (op == "File History") {
                if (GitTools::safeRelative(path))
                    (*execute)({"log", "-n", "100", "--date=iso", "--format=%h %ad %s", "--", path}, {},
                               output);
                return;
            }
            if (op == "Blame Current Line") {
                const int line = current() ? current()->source->textCursor().blockNumber() + 1 : 1;
                if (GitTools::safeRelative(path))
                    (*execute)({"blame", "-L", QString("%1,%1").arg(line), "--porcelain", "--", path}, {},
                               output);
                return;
            }
            if (op == "Compare File with Ref") {
                const auto ref = prompt(op, tr("Branch / commit"), "HEAD");
                if (!ref.isEmpty() && !ref.startsWith('-') && GitTools::safeRelative(path))
                    (*execute)({"diff", "--no-ext-diff", "--no-color", ref, "--", path}, {},
                               [showPatch](GitTools::Result r) {
                                   if (r.ok())
                                       showPatch(r.output);
                               });
                return;
            }
            if (op == "Compare Two Refs") {
                const auto a = prompt(op, tr("First branch / commit"), "HEAD~1"),
                           b = prompt(op, tr("Second branch / commit"), "HEAD");
                if (a.isEmpty() || b.isEmpty() || a.startsWith('-') || b.startsWith('-'))
                    return;
                (*execute)({"diff", "--no-ext-diff", "--no-color", a, b, "--"}, {},
                           [showPatch](GitTools::Result r) {
                               if (r.ok())
                                   showPatch(r.output);
                           });
                return;
            }
            if (op == "Resolve Conflict") {
                if (GitTools::safeRelative(path))
                    showGitConflict(state->root, path);
                return;
            }
            if (op == "List Branches") {
                (*execute)({"branch", "--all", "--verbose", "--no-color"}, {}, output);
                return;
            }
            if (op == "Create Branch" || op == "Switch Branch") {
                const auto branch = prompt(op, tr("Branch name"));
                if (branch.isEmpty() || branch.startsWith('-'))
                    return;
                if (!confirm(op + ": " + branch))
                    return;
                (*execute)({"check-ref-format", "--branch", branch}, {},
                           [execute, refresh, branch, op](GitTools::Result r) {
                               if (r.ok())
                                   (*execute)(op == "Create Branch" ? QStringList{"switch", "-c", branch}
                                                                    : QStringList{"switch", branch},
                                              {}, [refresh](GitTools::Result x) {
                                                  if (x.ok())
                                                      (*refresh)();
                                              });
                           });
                return;
            }
            if (op == "List Stashes") {
                (*execute)({"stash", "list", "--date=iso"}, {}, output);
                return;
            }
            if (op == "Create Stash") {
                const auto message = prompt(op, tr("Stash description"));
                if (!message.isEmpty() &&
                    confirm(tr("Stash tracked working changes? Unsaved editor text is not included.")))
                    (*execute)({"stash", "push", "-m", message}, {}, [refresh](GitTools::Result r) {
                        if (r.ok())
                            (*refresh)();
                    });
                return;
            }
            if (op == "Preview Stash" || op == "Apply Stash" || op == "Drop Stash") {
                const auto stash = prompt(op, tr("Stash identifier"), "stash@{0}");
                if (!QRegularExpression("^stash@\\{\\d+\\}$").match(stash).hasMatch())
                    return;
                (*execute)(
                    {"stash", "show", "--patch", "--no-ext-diff", stash}, {},
                    [execute, refresh, showPatch, op, stash, dialog](GitTools::Result r) {
                        if (!r.ok())
                            return;
                        showPatch(r.output);
                        if (op == "Preview Stash")
                            return;
                        if (QMessageBox::question(
                                dialog, op,
                                tr("Review the displayed patch, then confirm %1 of %2.").arg(op, stash)) !=
                            QMessageBox::Yes)
                            return;
                        (*execute)({"stash", op == "Apply Stash" ? "apply" : "drop", stash}, {},
                                   [refresh](GitTools::Result x) {
                                       if (x.ok())
                                           (*refresh)();
                                   });
                    });
                return;
            }
            if (op == "List Ignored Files") {
                (*execute)({"ls-files", "--others", "--ignored", "--exclude-standard"}, {}, output);
                return;
            }
            if (op == "Open Worktree in New Window") {
                const auto destination = QFileDialog::getExistingDirectory(dialog, op);
                if (!destination.isEmpty()) {
                    auto *window = new Window;
                    window->setAttribute(Qt::WA_DeleteOnClose);
                    window->standaloneFolder = destination;
                    window->updateContext();
                    window->show();
                }
                return;
            }
            if (op == "Ignore Reason") {
                const auto target = prompt(op, tr("Relative path"), path);
                if (GitTools::safeRelative(target))
                    (*execute)({"check-ignore", "-v", "--", target}, {}, output);
                return;
            }
            if (op == "List Worktrees") {
                (*execute)({"worktree", "list", "--porcelain"}, {}, output);
                return;
            }
            if (op == "Add Worktree") {
                const auto destination =
                    QFileDialog::getExistingDirectory(dialog, tr("Choose an Empty Worktree Destination"));
                const auto branch = prompt(op, tr("Existing branch"));
                if (!destination.isEmpty() && !branch.isEmpty() && !branch.startsWith('-') &&
                    confirm(tr("Create worktree %1 for %2?").arg(destination, branch)))
                    (*execute)({"worktree", "add", destination, branch}, {}, output);
                return;
            }
            if (op == "Remove Worktree") {
                const auto destination = QFileDialog::getExistingDirectory(dialog, op);
                if (!destination.isEmpty() &&
                    confirm(
                        tr("Remove clean worktree %1? Git will refuse dirty worktrees.").arg(destination)))
                    (*execute)({"worktree", "remove", destination}, {}, output);
                return;
            }
            if (op == "Save Review Notes") {
                QSettings().setValue("git/review/" + QString::fromUtf8(state->root.toUtf8().toHex()),
                                     notes->toPlainText().left(65536));
                status->setText(tr("Local review notes saved."));
            }
        });
    notes->setPlainText(
        QSettings().value("git/review/" + QString::fromUtf8(state->root.toUtf8().toHex())).toString());
    (*execute)({"rev-parse", "--show-toplevel"}, {}, [state, repository, refresh](GitTools::Result r) {
        if (!r.ok())
            return;
        state->root = QString::fromUtf8(r.output).trimmed();
        repository->setCurrentText(state->root);
        (*refresh)();
    });
    dialog->show();
}
void Window::showGitConflict(const QString &root, const QString &relative) {
    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("Three-way Conflict Editor — %1").arg(relative));
    dialog->resize(1350, 850);
    auto *layout = new QVBoxLayout(dialog);
    auto *sides = new QSplitter(dialog);
    layout->addWidget(sides);
    QList<QPlainTextEdit *> views;
    for (const auto &name : {tr("Base"), tr("Ours"), tr("Theirs")}) {
        auto *container = new QWidget(sides);
        auto *column = new QVBoxLayout(container);
        column->addWidget(new QLabel(name));
        auto *text = new QPlainTextEdit;
        text->setReadOnly(true);
        text->setFont(codeFont());
        column->addWidget(text);
        views.append(text);
    }
    auto *result = new QPlainTextEdit(dialog);
    result->setFont(codeFont());
    layout->addWidget(result);
    QFile input(QDir(root).filePath(relative));
    if (input.open(QIODevice::ReadOnly) && input.size() <= 2 * 1024 * 1024)
        result->setPlainText(QString::fromUtf8(input.readAll()));
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::close);
    for (int i = 0; i < 3; ++i) {
        GitTools::run(dialog, root, {"show", QString(":%1:%2").arg(i + 1).arg(relative)},
                      [view = views[i]](GitTools::Result r) {
                          if (r.ok())
                              view->setPlainText(QString::fromUtf8(r.output));
                      });
        auto *choose = buttons->addButton(i == 0   ? tr("Use Base")
                                          : i == 1 ? tr("Use Ours")
                                                   : tr("Use Theirs"),
                                          QDialogButtonBox::ActionRole);
        connect(choose, &QPushButton::clicked, dialog, [view = views[i], result] {
            result->setPlainText(view->toPlainText());
        });
    }
    auto *next = buttons->addButton(tr("Next Conflict"), QDialogButtonBox::ActionRole);
    connect(next, &QPushButton::clicked, dialog, [result] {
        if (!result->find(
                QRegularExpression("^(<<<<<<<|=======|>>>>>>>)", QRegularExpression::MultilineOption))) {
            result->moveCursor(QTextCursor::Start);
            result->find("<<<<<<<");
        }
    });
    auto *apply = buttons->addButton(tr("Review Result in Editor"), QDialogButtonBox::ActionRole);
    connect(apply, &QPushButton::clicked, dialog, [this, result, root, relative] {
        if (QRegularExpression("^(<<<<<<<|=======|>>>>>>>)", QRegularExpression::MultilineOption)
                .match(result->toPlainText())
                .hasMatch()) {
            problem(tr("Unresolved conflict markers remain."));
            return;
        }
        const auto path = QDir(root).filePath(relative);
        openFile(path);
        if (current() && current()->path == QFileInfo(path).canonicalFilePath())
            previewText(current(), current()->source->toPlainText(), result->toPlainText(),
                        tr("Review Conflict Resolution — Save and Stage Afterwards"));
    });
    dialog->show();
}
void Window::refreshGitMarkers() {
    auto *doc = current();
    if (!doc || doc->path.isEmpty() || gitMarkerBusy || !QSettings().value("git/lineMarkers", true).toBool())
        return;
    const auto before = doc->source->toPlainText();
    if (before.size() > 1024 * 1024)
        return;
    const auto stamp = doc->path + ':' + QString::number(doc->source->document()->revision());
    if (stamp == gitMarkerStamp)
        return;
    gitMarkerStamp = stamp;
    gitMarkerBusy = true;
    const QPointer<Document> guard(doc);
    const auto root = QFileInfo(doc->path).absolutePath(), filename = QFileInfo(doc->path).fileName();
    GitTools::run(
        this, root, {"show", "HEAD:./" + filename}, [this, guard, before, root](GitTools::Result r) {
            if (!guard || current() != guard || !r.ok()) {
                gitMarkerBusy = false;
                return;
            }
            auto folder = std::make_shared<QTemporaryDir>();
            QFile a(folder->filePath("before")), b(folder->filePath("after"));
            if (!folder->isValid() || !a.open(QIODevice::WriteOnly) || !b.open(QIODevice::WriteOnly)) {
                gitMarkerBusy = false;
                return;
            }
            a.write(r.output);
            b.write(before.toUtf8());
            a.close();
            b.close();
            GitTools::run(this, root,
                          {"diff", "--no-index", "--text", "--no-color", "--unified=0", "--", a.fileName(),
                           b.fileName()},
                          [this, guard, before, folder](GitTools::Result d) {
                              gitMarkerBusy = false;
                              if (!guard || current() != guard || guard->source->toPlainText() != before ||
                                  (d.code != 0 && d.code != 1))
                                  return;
                              QMap<int, int> markers;
                              for (const auto &h : GitTools::hunks(d.output)) {
                                  if (!h.newCount)
                                      markers.insert(qMax(0, h.newStart - 1), 3);
                                  else
                                      for (int i = 0; i < h.newCount; ++i)
                                          markers.insert(qMax(0, h.newStart - 1) + i, h.oldCount ? 2 : 1);
                              }
                              guard->source->updateGitMarkers(markers);
                              guard->source->gitLineActivated = [this, patch = d.output](int line) {
                                  auto *dialog = new QDialog(this);
                                  dialog->setAttribute(Qt::WA_DeleteOnClose);
                                  dialog->setWindowTitle(tr("Line Change Preview — Current Editor"));
                                  dialog->resize(900, 500);
                                  auto *layout = new QVBoxLayout(dialog);
                                  auto *text = new QPlainTextEdit(dialog);
                                  text->setReadOnly(true);
                                  QByteArray selected;
                                  for (const auto &h : GitTools::hunks(patch))
                                      if (line >= qMax(0, h.newStart - 1) &&
                                          line < qMax(0, h.newStart - 1) + qMax(1, h.newCount)) {
                                          selected = h.patch;
                                          break;
                                      }
                                  text->setPlainText(
                                      QString::fromUtf8(selected.isEmpty() ? patch : selected));
                                  layout->addWidget(text);
                                  auto *manage = new QPushButton(tr("Open Git Review Tools"), dialog);
                                  layout->addWidget(manage);
                                  connect(manage, &QPushButton::clicked, this, [this] {
                                      showGit();
                                  });
                                  dialog->show();
                              };
                          });
        });
}
