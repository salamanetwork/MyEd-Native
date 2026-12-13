#pragma once
#include "process_tree.hpp"
#include "project_files.hpp"
#include <QComboBox>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProcessEnvironment>
#include <QPushButton>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QWidget>
#include <QXmlStreamReader>
#include <algorithm>
#include <functional>

class TestExplorer : public QWidget {
  public:
    explicit TestExplorer(const QString &directory, const QProcessEnvironment &environment,
                          QWidget *parent = nullptr)
        : QWidget(parent), environment(environment) {
        auto *layout = new QVBoxLayout(this);
        auto *controls = new QHBoxLayout;
        backend = new QComboBox(this);
        backend->addItems(
            {"Python unittest", "pytest", "CTest", "Go", "Rust cargo", "Node test", "Custom JSON adapter"});
        root = new QLineEdit(directory, this);
        controls->addWidget(backend);
        controls->addWidget(root);
        layout->addLayout(controls);
        auto *buttons = new QHBoxLayout;
        for (const auto &title : {"Discover", "Run All", "Run Selected", "Rerun Failed", "Stop"}) {
            auto *button = new QPushButton(title, this);
            buttons->addWidget(button);
            connect(button, &QPushButton::clicked, this, [this, title = QString(title)] {
                if (title == "Stop") {
                    canceled = true;
                    if (process)
                        killProcessTree(process);
                    scan.stop();
                    iterator.reset();
                    backend->setEnabled(true);
                    root->setEnabled(true);
                    return;
                }
                if (title == "Discover") {
                    discover();
                    return;
                }
                if (process || scan.isActive())
                    return;
                queue.clear();
                if (title == "Run All") {
                    for (int i = 0; i < cases.size(); ++i)
                        queue.append(i);
                } else if (title == "Rerun Failed") {
                    for (int i = 0; i < cases.size(); ++i)
                        if (cases[i].state == "failed")
                            queue.append(i);
                } else {
                    QSet<int> selected;
                    const auto visit = [&](auto &&self, QTreeWidgetItem *row) -> void {
                        if (row->data(0, Qt::UserRole).isValid())
                            selected.insert(row->data(0, Qt::UserRole).toInt());
                        for (int i = 0; i < row->childCount(); ++i)
                            self(self, row->child(i));
                    };
                    for (auto *row : tree->selectedItems())
                        visit(visit, row);
                    queue = selected.values();
                    std::sort(queue.begin(), queue.end());
                }
                canceled = false;
                runNext();
            });
        }
        layout->addLayout(buttons);
        tree = new QTreeWidget(this);
        tree->setHeaderLabels({"Test / File", "State", "Runner ms", "Failure"});
        tree->setSelectionMode(QAbstractItemView::ExtendedSelection);
        layout->addWidget(tree);
        output = new QPlainTextEdit(this);
        output->setReadOnly(true);
        output->document()->setMaximumBlockCount(5000);
        layout->addWidget(output);
        status = new QLabel(this);
        layout->addWidget(status);
        connect(tree, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *row) {
            if (!row->data(0, Qt::UserRole).isValid())
                return;
            const auto &c = cases[row->data(0, Qt::UserRole).toInt()];
            if (openLocation && !c.file.isEmpty())
                openLocation(c.file, c.line, 1);
        });
        scan.setInterval(0);
        connect(&scan, &QTimer::timeout, this, [this] {
            if (!iterator || !iterator->ready())
                return;
            QElapsedTimer budget;
            budget.start();
            while (iterator->hasNext() && budget.elapsed() < 6 && cases.size() < 5000) {
                const auto path = iterator->next();
                if (!QStringList{"js", "mjs", "cjs"}.contains(QFileInfo(path).suffix()))
                    continue;
                QFile input(path);
                if (input.size() > 1024 * 1024 || !input.open(QIODevice::ReadOnly))
                    continue;
                const auto text = QString::fromUtf8(input.readAll());
                auto matches =
                    QRegularExpression(R"test(\b(?:test|it)\s*\(\s*(['"])(.*?)\1)test").globalMatch(text);
                while (matches.hasNext()) {
                    const auto m = matches.next();
                    add({m.captured(2),
                         m.captured(2),
                         path,
                         int(text.left(m.capturedStart()).count('\n')) + 1,
                         {}});
                }
            }
            if (!iterator->hasNext() || cases.size() >= 5000) {
                scan.stop();
                iterator.reset();
                backend->setEnabled(true);
                root->setEnabled(true);
                status->setText(QString("%1 tests discovered (lexical Node names)").arg(cases.size()));
            }
        });
    }
    ~TestExplorer() override {
        if (process) {
            process->disconnect();
            killProcessTree(process);
        }
    }
    std::function<void(const QString &, int, int)> openLocation;

  private:
    struct Case {
        QString id, name, file;
        int line = 1;
        QString state;
        QTreeWidgetItem *row = nullptr;
    };
    QComboBox *backend;
    QLineEdit *root;
    QTreeWidget *tree;
    QPlainTextEdit *output;
    QLabel *status;
    QProcessEnvironment environment;
    QPointer<QProcess> process;
    QList<Case> cases;
    QList<int> queue;
    QHash<QString, QTreeWidgetItem *> groups;
    QByteArray collected;
    QElapsedTimer elapsed;
    QTemporaryDir results;
    QTimer scan;
    std::unique_ptr<AsyncProjectFiles> iterator;
    bool canceled = false;
    QString selectedBackend, selectedRoot;
    QJsonObject custom;
    void add(Case c) {
        if (cases.size() >= 5000)
            return;
        auto *parent = groups.value(c.file);
        if (!parent) {
            parent = new QTreeWidgetItem(tree, {c.file.isEmpty() ? "Tests" : c.file});
            groups.insert(c.file, parent);
        }
        c.row = new QTreeWidgetItem(parent, {c.name, "discovered"});
        c.row->setData(0, Qt::UserRole, cases.size());
        cases.append(c);
    }
    void spawn(const QString &program, const QStringList &arguments, std::function<void(int)> done) {
        collected.clear();
        output->appendPlainText("> " + program + ' ' + arguments.join(' '));
        auto *p = new QProcess(this);
        guardProcessTree(p);
        process = p;
        p->setWorkingDirectory(selectedRoot.isEmpty() ? root->text() : selectedRoot);
        p->setProcessEnvironment(environment);
        p->setProcessChannelMode(QProcess::MergedChannels);
        connect(p, &QProcess::readyRead, this, [this, p] {
            const auto bytes = p->readAll();
            if (collected.size() + bytes.size() <= 8 * 1024 * 1024)
                collected += bytes;
            else
                killProcessTree(p);
            auto cursor = output->textCursor();
            cursor.movePosition(QTextCursor::End);
            cursor.insertText(QString::fromUtf8(bytes).left(65536));
            if (output->document()->characterCount() > 2 * 1024 * 1024) {
                QTextCursor trim(output->document());
                trim.setPosition(0);
                trim.setPosition(1024 * 1024, QTextCursor::KeepAnchor);
                trim.removeSelectedText();
            }
            output->setTextCursor(cursor);
        });
        auto settled = std::make_shared<bool>(false);
        const auto finish = [this, p, done, settled](int code) {
            if (*settled)
                return;
            *settled = true;
            collected += p->readAll();
            process = nullptr;
            p->deleteLater();
            done(code);
            if (queue.isEmpty()) {
                backend->setEnabled(true);
                root->setEnabled(true);
            }
        };
        connect(p, &QProcess::finished, this, [finish](int code, QProcess::ExitStatus status) {
            finish(status == QProcess::NormalExit ? code : -1);
        });
        connect(p, &QProcess::errorOccurred, this, [this, p, finish](QProcess::ProcessError e) {
            if (e == QProcess::FailedToStart) {
                output->appendPlainText(p->errorString());
                finish(-1);
            }
        });
        p->start(program, arguments);
        p->closeWriteChannel();
    }
    QString python() const {
        const auto configured = environment.value("VIRTUAL_ENV");
        if (!configured.isEmpty()) {
#ifdef Q_OS_WIN
            const auto file = QDir(configured).filePath("Scripts/python.exe");
#else
            const auto file = QDir(configured).filePath("bin/python");
#endif
            if (QFileInfo(file).isFile())
                return file;
        }
        return QStandardPaths::findExecutable("python3").isEmpty() ? "python" : "python3";
    }
    void discover() {
        if (process || scan.isActive())
            return;
        selectedBackend = backend->currentText();
        selectedRoot = root->text();
        backend->setEnabled(false);
        root->setEnabled(false);
        cases.clear();
        groups.clear();
        tree->clear();
        canceled = false;
        const auto kind = backend->currentText();
        if (kind == "Node test") {
            iterator = std::make_unique<AsyncProjectFiles>(root->text());
            scan.start();
            return;
        }
        if (kind == "Custom JSON adapter") {
            QFile f(QDir(root->text()).filePath(".myed/tests.json"));
            if (!f.open(QIODevice::ReadOnly) || f.size() > 1024 * 1024) {
                status->setText("Create .myed/tests.json with discoverProgram, discoverArguments, runProgram "
                                "and runArguments.");
                backend->setEnabled(true);
                root->setEnabled(true);
                return;
            }
            QJsonParseError configError;
            const auto customDocument = QJsonDocument::fromJson(f.readAll(), &configError);
            custom = customDocument.object();
            if (configError.error != QJsonParseError::NoError || !customDocument.isObject() ||
                custom.value("discoverProgram").toString().isEmpty() ||
                custom.value("runProgram").toString().isEmpty()) {
                status->setText("Invalid .myed/tests.json: expected discovery and run programs.");
                backend->setEnabled(true);
                root->setEnabled(true);
                return;
            }
            QStringList args;
            for (const auto &v : custom.value("discoverArguments").toArray())
                args.append(v.toString());
            spawn(custom.value("discoverProgram").toString(), args, [this](int code) {
                if (code) {
                    status->setText("Discovery failed");
                    return;
                }
                const auto array = QJsonDocument::fromJson(collected).array();
                for (const auto &v : array) {
                    const auto c = v.toObject();
                    auto file = c.value("file").toString();
                    if (!file.isEmpty() && !QDir::isAbsolutePath(file))
                        file = QDir(root->text()).filePath(file);
                    add({c.value("id").toString(),
                         c.value("name").toString(c.value("id").toString()),
                         file,
                         c.value("line").toInt(1),
                         {}});
                }
                status->setText(QString("%1 tests").arg(cases.size()));
            });
            return;
        }
        QString program;
        QStringList arguments;
        if (kind == "Python unittest") {
            program = python();
            arguments = {"-c", QString::fromLatin1(R"py(import unittest,json,inspect,os
s=unittest.defaultTestLoader.discover(os.getcwd())
r=[]
def walk(s):
 for t in s:
  if isinstance(t,unittest.TestSuite): walk(t)
  else:
   try: f=inspect.getsourcefile(type(t));line=inspect.getsourcelines(getattr(type(t),t._testMethodName))[1]
   except Exception: f='';line=1
   r.append({'id':t.id(),'file':f or '', 'line':line})
walk(s)
print('MYED_TESTS:'+json.dumps(r))
)py")};
        } else if (kind == "pytest") {
            program = python();
            arguments = {"-m", "pytest", "--collect-only", "-q", "--color=no"};
        } else if (kind == "CTest") {
            program = "ctest";
            arguments = {"--show-only=json-v1"};
        } else if (kind == "Go") {
            program = "go";
            arguments = {"test", "-list", "^(Test|Example|Fuzz)", "./..."};
        } else {
            program = "cargo";
            arguments = {"test", "--", "--list"};
        }
        spawn(program, arguments, [this, kind](int code) {
            if (code) {
                status->setText("Discovery failed — see output");
                return;
            }
            const auto text = QString::fromUtf8(collected);
            if (kind == "Python unittest") {
                const int p = text.lastIndexOf("MYED_TESTS:");
                if (p >= 0) {
                    const auto line = text.mid(p + 11).section('\n', 0, 0);
                    for (const auto &v : QJsonDocument::fromJson(line.toUtf8()).array()) {
                        const auto c = v.toObject();
                        add({c.value("id").toString(),
                             c.value("id").toString(),
                             c.value("file").toString(),
                             c.value("line").toInt(1),
                             {}});
                    }
                }
            } else if (kind == "CTest") {
                for (const auto &v : QJsonDocument::fromJson(collected).object().value("tests").toArray()) {
                    const auto name = v.toObject().value("name").toString();
                    add({name, name, {}, 1, {}});
                }
            } else if (kind == "pytest") {
                for (const auto &line : text.split('\n'))
                    if (line.contains("::") && !line.startsWith(' ')) {
                        const auto id = line.trimmed();
                        add({id, id, QDir(root->text()).filePath(id.section("::", 0, 0)), 1, {}});
                    }
            } else if (kind == "Rust cargo") {
                for (const auto &line : text.split('\n')) {
                    const auto match = QRegularExpression("^(.+): (test|benchmark)$").match(line.trimmed());
                    if (match.hasMatch())
                        add({match.captured(1), match.captured(1), {}, 1, {}});
                }
            } else {
                QStringList pending;
                for (const auto &line : text.split('\n')) {
                    if (QRegularExpression("^(Test|Example|Fuzz)[A-Za-z0-9_]+$")
                            .match(line.trimmed())
                            .hasMatch())
                        pending.append(line.trimmed());
                    const auto package = QRegularExpression("^(?:ok|\\?)\\s+(\\S+)").match(line);
                    if (package.hasMatch()) {
                        for (const auto &name : pending)
                            add({package.captured(1) + "::" + name, name, {}, 1, {}});
                        pending.clear();
                    }
                }
            }
            status->setText(QString("%1 tests discovered").arg(cases.size()));
        });
    }
    void runNext() {
        if (canceled || queue.isEmpty()) {
            status->setText(canceled ? "Stopped" : "Selected tests finished");
            return;
        }
        const int index = queue.takeFirst();
        if (index < 0 || index >= cases.size()) {
            runNext();
            return;
        }
        auto &c = cases[index];
        c.state = "running";
        c.row->setText(1, c.state);
        const auto kind = selectedBackend;
        backend->setEnabled(false);
        root->setEnabled(false);
        QString program;
        QStringList args;
        const auto xml = results.filePath("result.xml");
        QFile::remove(xml);
        if (kind == "Python unittest") {
            program = python();
            args = {"-c", QString::fromLatin1(R"py(import unittest,sys,time,json
suite=unittest.defaultTestLoader.loadTestsFromName(sys.argv[1]);start=time.perf_counter();result=unittest.TextTestRunner(verbosity=2).run(suite)
print('MYED_RESULT:'+json.dumps({'seconds':time.perf_counter()-start,'success':result.wasSuccessful()}));sys.exit(not result.wasSuccessful())
)py"),
                    c.id};
        } else if (kind == "pytest") {
            program = python();
            args = {"-m", "pytest", "-v", "--color=no", "--junitxml", xml, c.id};
        } else if (kind == "CTest") {
            program = "ctest";
            args = {"-R", "^" + QRegularExpression::escape(c.id) + "$", "--output-on-failure",
                    "--output-junit", xml};
        } else if (kind == "Go") {
            program = "go";
            args = {"test", "-json", "-run", "^" + QRegularExpression::escape(c.id.section("::", 1)) + "$",
                    c.id.section("::", 0, 0)};
        } else if (kind == "Rust cargo") {
            program = "cargo";
            args = {"test", c.id, "--", "--exact", "--nocapture"};
        } else if (kind == "Node test") {
            program = "node";
            args = {"--test", "--test-name-pattern", "^" + QRegularExpression::escape(c.name) + "$", c.file};
        } else {
            program = custom.value("runProgram").toString();
            for (const auto &v : custom.value("runArguments").toArray()) {
                auto arg = v.toString();
                arg.replace("${id}", c.id).replace("${file}", c.file);
                args.append(arg);
            }
        }
        elapsed.start();
        spawn(program, args, [this, index, xml](int code) {
            auto &c = cases[index];
            c.state = canceled ? "canceled" : code == 0 ? "passed" : "failed";
            double milliseconds = elapsed.elapsed();
            QString failure;
            QFile report(xml);
            if (report.size() <= 1024 * 1024 && report.open(QIODevice::ReadOnly)) {
                QXmlStreamReader parser(&report);
                while (!parser.atEnd()) {
                    parser.readNext();
                    if (parser.isStartElement() && parser.name() == QStringLiteral("testcase"))
                        milliseconds = parser.attributes().value("time").toDouble() * 1000;
                    if (parser.isStartElement() && (parser.name() == QStringLiteral("failure") ||
                                                    parser.name() == QStringLiteral("error")))
                        failure = parser.readElementText(QXmlStreamReader::IncludeChildElements).left(8192);
                    if (parser.isStartElement() && parser.name() == QStringLiteral("skipped"))
                        c.state = "skipped";
                }
            }
            if (c.state == "failed" && failure.isEmpty())
                failure = QString::fromUtf8(collected).right(8192);
            c.row->setText(1, c.state);
            c.row->setText(2, QString::number(milliseconds, 'f', 2));
            c.row->setText(3, failure.left(300));
            c.row->setToolTip(3, failure);
            QTimer::singleShot(0, this, [this] {
                runNext();
            });
        });
    }
};
