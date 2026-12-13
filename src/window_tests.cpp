#include "project_preferences.hpp"
#include "test_explorer.hpp"
#include "window.hpp"
#include <QFileDialog>
#include <QMenu>
#include <QStatusBar>
#include <QXmlStreamReader>
void Window::addTestTools(QMenu *tools) {
    auto *menu = tools->addMenu(tr("Tests and Coverage"));
    auto *openTests = menu->addAction(tr("Open Test Explorer"), this, [this] {
        if (activeRoot.isEmpty()) {
            problem(tr("Open a project root first."));
            return;
        }
        for (auto *existing : findChildren<QDockWidget *>()) {
            if (existing->property("myedTestRoot").toString() != activeRoot)
                continue;
            existing->setVisible(!existing->isVisible());
            if (existing->isVisible())
                existing->raise();
            return;
        }
        auto *explorer = new TestExplorer(activeRoot, ProjectPreferences::environment(activeRoot));
        explorer->openLocation = [this](const QString &path, int line, int column) {
            openFile(path);
            if (current() && current()->path == QFileInfo(path).canonicalFilePath())
                navigatePosition(qMax(0, line - 1), qMax(0, column - 1));
        };
        auto *panel =
            dock(tr("Tests — %1").arg(QFileInfo(activeRoot).fileName()), explorer, Qt::BottomDockWidgetArea);
        panel->setObjectName(
            "Tests:" +
            QString::fromLatin1(
                QCryptographicHash::hash(activeRoot.toUtf8(), QCryptographicHash::Sha256).toHex()));
        panel->setProperty("myedTestRoot", activeRoot);
        panel->show();
        panel->raise();
    });
    openTests->setObjectName("OpenTestExplorer");
    menu->addAction(tr("Import LCOV / Cobertura Coverage…"), this, [this] {
        importCoverage();
    });
    menu->addAction(tr("Clear Coverage Decorations"), this, [this] {
        coverageData.clear();
        for (int i = 0; i < tabs.count(); ++i) {
            auto *editor = static_cast<Document *>(tabs.widget(i))->source;
            editor->coverage.clear();
            editor->refreshInsightDecorations();
        }
    });
    menu->addAction(tr("Create Custom Test Adapter Configuration"), this, [this] {
        const QJsonObject example{{"discoverProgram", "python"},
                                  {"discoverArguments", QJsonArray{"tools/discover_tests.py"}},
                                  {"runProgram", "python"},
                                  {"runArguments", QJsonArray{"tools/run_test.py", "${id}"}}};
        addDocument({}, QString::fromUtf8(QJsonDocument(example).toJson()));
        current()->setProperty("suggestedFilename", QDir(activeRoot).filePath(".myed/tests.json"));
        current()->markRecovered();
        label(current());
    });
}
void Window::importCoverage() {
    QFile input(QFileDialog::getOpenFileName(this, tr("Import Coverage"), activeRoot,
                                             tr("LCOV / XML (*.info *.lcov *.xml);;All Files (*)")));
    if (!input.open(QIODevice::ReadOnly) || input.size() > 16 * 1024 * 1024) {
        problem(tr("Cannot read coverage report, or it exceeds 16 MiB."));
        return;
    }
    const auto bytes = input.readAll();
    QHash<QString, QMap<int, int>> parsed;
    int records = 0;
    const auto path = [this](const QString &file) {
        const auto name = QDir::isAbsolutePath(file) ? file : QDir(activeRoot).filePath(file);
        const auto canonical = QFileInfo(name).canonicalFilePath();
        return canonical.isEmpty() ? QDir::cleanPath(name) : canonical;
    };
    if (bytes.trimmed().startsWith('<')) {
        QXmlStreamReader xml(bytes);
        QString currentFile;
        while (!xml.atEnd() && records < 200000) {
            xml.readNext();
            if (xml.isStartElement() && xml.name() == QStringLiteral("class"))
                currentFile = path(xml.attributes().value("filename").toString());
            if (xml.isStartElement() && xml.name() == QStringLiteral("line") && !currentFile.isEmpty()) {
                bool ok;
                const int line = xml.attributes().value("number").toInt(&ok);
                if (ok && line > 0) {
                    parsed[currentFile][line - 1] += xml.attributes().value("hits").toInt();
                    ++records;
                }
            }
            if (xml.isEndElement() && xml.name() == QStringLiteral("class"))
                currentFile.clear();
        }
        if (xml.hasError()) {
            problem(xml.errorString());
            return;
        }
    } else {
        QString currentFile;
        for (const auto &line : QString::fromUtf8(bytes).split('\n')) {
            if (line.startsWith("SF:"))
                currentFile = path(line.mid(3).trimmed());
            else if (line.startsWith("DA:") && !currentFile.isEmpty()) {
                const auto parts = line.mid(3).split(',');
                bool ok;
                const int number = parts.value(0).toInt(&ok);
                if (ok && number > 0) {
                    parsed[currentFile][number - 1] += parts.value(1).toInt();
                    if (++records >= 200000)
                        break;
                }
            } else if (line == "end_of_record")
                currentFile.clear();
        }
    }
    coverageData = parsed;
    for (int i = 0; i < tabs.count(); ++i) {
        auto *doc = static_cast<Document *>(tabs.widget(i));
        doc->source->coverage = coverageData.value(doc->path);
        doc->source->refreshInsightDecorations();
    }
    statusBar()->showMessage(
        tr("Loaded %1 coverage line records in %2 files").arg(records).arg(parsed.size()), 6000);
}
