#pragma once
#include <QWidget>
#include <QVBoxLayout>
#include <QPlainTextEdit>
#include <QLineEdit>
#include <QProcess>
#include <QProcessEnvironment>
#include <QStringConverter>
#include <QStandardPaths>
#include <QTextCursor>
#include <QTextBlock>
#include <QRegularExpression>
#include <QMouseEvent>
#include <QElapsedTimer>
#include <QDateTime>
#include <QFile>
#include <QDir>
#include <QUuid>
#include <QJsonObject>
#include <QSettings>
#include <functional>

class CommandConsole : public QWidget {
public:
    explicit CommandConsole(QWidget *parent = nullptr) : QWidget(parent) {
        auto *layout = new QVBoxLayout(this); output.setReadOnly(true); output.viewport()->installEventFilter(this);
        output.document()->setMaximumBlockCount(4000); input.setPlaceholderText(tr("Enter a command"));
        layout->addWidget(&output); layout->addWidget(&input); process.setProcessChannelMode(QProcess::MergedChannels);
        connect(&input, &QLineEdit::returnPressed, this, [this] { if (run(input.text())) input.clear(); });
        connect(&process, &QProcess::started, this, [this] {
            if (!pendingInput.isEmpty()) process.write(pendingInput);
            pendingInput.clear(); process.closeWriteChannel();
        });
        connect(&process, &QProcess::readyRead, this, [this] { drain(); });
        connect(&process, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
            drain(); output.appendPlainText(status == QProcess::NormalExit ? tr("Exited with code %1").arg(code) : tr("Process stopped"));
            settle(code, status == QProcess::NormalExit ? "finished" : canceled ? "canceled" : "crashed"); input.setEnabled(true); input.setFocus();
        });
        connect(&process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart) { output.appendPlainText(process.errorString()); settle(-1, "failed-to-start"); input.setEnabled(true); }
        });
    }
    bool run(const QString &command) {
        if (command.trimmed().isEmpty() || process.state() != QProcess::NotRunning) return false;
#ifdef Q_OS_WIN
        auto shell = QStandardPaths::findExecutable("powershell.exe");
        QStringList arguments{"-NoLogo", "-NoProfile", "-NonInteractive", "-Command", "[Console]::OutputEncoding = [Text.Encoding]::UTF8; " + command};
#else
        const QString shell = "/bin/sh"; const QStringList arguments{"-c", command};
#endif
#ifdef Q_OS_WIN
        if(!environment.value("MYED_WSL_ROOT").isEmpty()){shell=QStandardPaths::findExecutable("wsl.exe");arguments.clear();const auto distribution=environment.value("MYED_WSL_DISTRO");if(!distribution.isEmpty())arguments<<"--distribution"<<distribution;arguments<<"--cd"<<environment.value("MYED_WSL_ROOT")<<"--exec"<<"/bin/sh"<<"-lc"<<command;}
#endif
        if (shell.isEmpty()) { output.appendPlainText(tr("The task shell could not be located.")); return false; }
        return runProgram(shell, arguments, command);
    }
    bool runProgram(const QString &program, const QStringList &arguments, const QString &displayCommand = {}) {
        if (program.isEmpty() || process.state() != QProcess::NotRunning) return false;
        settled = false; canceled = false; started = QDateTime::currentDateTimeUtc(); elapsed.start();
        actualDirectory = directory; actualCommand = displayCommand.isEmpty() ? program + " " + arguments.join(' ') : displayCommand;
        decoder.resetState(); output.appendPlainText("> " + actualCommand); input.setEnabled(false);
        logPath.clear(); logBytes = 0; log.close();
        if (QSettings().value("tasks/saveLogs", false).toBool() && !logDirectory.isEmpty() && QDir().mkpath(logDirectory)) {
            logPath = QDir(logDirectory).filePath("task_" + QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss_zzz") + "_" + QUuid::createUuid().toString(QUuid::Id128).left(8) + ".log");
            log.setFileName(logPath);
            if (!log.open(QIODevice::WriteOnly | QIODevice::NewOnly)) { output.appendPlainText(tr("Could not create task log: %1").arg(log.errorString())); logPath.clear(); }
        }
        process.setProcessEnvironment(environment); process.setWorkingDirectory(directory); process.start(program, arguments, QIODevice::ReadWrite); return true;
    }
    bool setInput(const QByteArray &data) { if (process.state() != QProcess::NotRunning || data.size() > 8 * 1024 * 1024) return false; pendingInput = data; return true; }
    void stop() { if (process.state() != QProcess::NotRunning) { canceled = true; process.kill(); } }
    void focusInput() { input.setFocus(); }
    std::function<void(const QString &, int, int)> openDiagnostic;
    std::function<void(const QString &,int,int,const QString &)> diagnosticFound;
    std::function<void(const QJsonObject &)> completed;
    QString directory, logDirectory;
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    QProcess process;
    QPlainTextEdit output;
protected:
    bool eventFilter(QObject *object, QEvent *event) override {
        if (object == output.viewport() && event->type() == QEvent::MouseButtonDblClick && openDiagnostic) {
            const auto *click = static_cast<QMouseEvent *>(event); const auto text = output.cursorForPosition(click->position().toPoint()).block().text();
            static const QRegularExpression unixStyle(R"(^(.+?):(\d+)(?::(\d+))?:)");
            static const QRegularExpression msvcStyle(R"(^(.+?)\((\d+)(?:,(\d+))?\)\s*:)");
            auto match = unixStyle.match(text); if (!match.hasMatch()) match = msvcStyle.match(text);
            if (match.hasMatch()) { openDiagnostic(match.captured(1).trimmed(), match.captured(2).toInt(), match.captured(3).toInt()); return true; }
        }
        return QWidget::eventFilter(object, event);
    }
private:
    QLineEdit input;
    QStringDecoder decoder{QStringDecoder::Utf8};
    QElapsedTimer elapsed;
    QDateTime started;
    QByteArray pendingInput;
    QString actualDirectory, actualCommand, logPath;
    QFile log;
    qint64 logBytes = 0;
    bool settled = true, canceled = false;
    QByteArray diagnosticBuffer;
    void drain() {
        const auto bytes = process.readAll();
        diagnosticBuffer += bytes;
        while (diagnosticBuffer.contains('\n')) { const int end=diagnosticBuffer.indexOf('\n');const auto line=QString::fromUtf8(diagnosticBuffer.left(end)).trimmed();diagnosticBuffer.remove(0,end+1);auto match=QRegularExpression(R"(^(.+?):(\d+)(?::(\d+))?:\s*(.*)$)").match(line);if(!match.hasMatch())match=QRegularExpression(R"(^(.+?)\((\d+)(?:,(\d+))?\)\s*:\s*(.*)$)").match(line);if(match.hasMatch()&&diagnosticFound)diagnosticFound(match.captured(1),match.captured(2).toInt(),match.captured(3).toInt(),match.captured(4)); }
        if(diagnosticBuffer.size()>16384)diagnosticBuffer=diagnosticBuffer.right(16384);
        if (log.isOpen()) {
            const qint64 available = 8 * 1024 * 1024 - 128 - logBytes;
            const auto part = bytes.left(qMax<qint64>(0, available));
            if (log.write(part) != part.size()) { output.appendPlainText(tr("Task log write failed.")); log.close(); }
            logBytes += part.size();
            if (bytes.size() > available) { log.write("\n[Log truncated at 8 MiB]\n"); log.close(); }
        }
        const QString text = decoder(bytes);
        auto cursor = output.textCursor(); cursor.movePosition(QTextCursor::End);
        cursor.insertText(text.left(65536));
        if (text.size() > 65536) cursor.insertText(tr("\n[Console display chunk truncated]\n"));
        output.setTextCursor(cursor);
    }
    void settle(int code, const QString &state) {
        if (settled) return; settled = true; pendingInput.clear(); log.close();
        if (completed) completed({{"command", actualCommand}, {"directory", actualDirectory}, {"started", started.toString(Qt::ISODateWithMs)},
            {"finished", QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)}, {"durationMs", double(elapsed.elapsed())},
            {"exitCode", code}, {"state", state}, {"log", logPath}});
    }
};
