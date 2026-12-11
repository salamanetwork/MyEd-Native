#pragma once

#include <QWidget>
#include <QVBoxLayout>
#include <QPlainTextEdit>
#include <QLineEdit>
#include <QProcess>
#include <QStringConverter>
#include <QStandardPaths>
#include <QTextCursor>
#include <QTextBlock>
#include <QRegularExpression>
#include <QMouseEvent>
#include <functional>

class CommandConsole : public QWidget {
public:
    explicit CommandConsole(QWidget *parent = nullptr) : QWidget(parent) {
        auto *layout = new QVBoxLayout(this);
        output.setReadOnly(true);
        output.viewport()->installEventFilter(this);
        output.document()->setMaximumBlockCount(4000);
        input.setPlaceholderText(tr("Enter a command"));
        layout->addWidget(&output);
        layout->addWidget(&input);
        process.setProcessChannelMode(QProcess::MergedChannels);
        connect(&input, &QLineEdit::returnPressed, this, [this] {
            if (run(input.text()))
                input.clear();
        });
        connect(&process, &QProcess::readyRead, this, [this] { drain(); });
        connect(&process, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
            drain();
            output.appendPlainText(status == QProcess::NormalExit
                ? tr("Exited with code %1").arg(code) : tr("Process stopped"));
            input.setEnabled(true);
            input.setFocus();
        });
        connect(&process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart) {
                output.appendPlainText(process.errorString());
                input.setEnabled(true);
            }
        });
    }

    bool run(const QString &command) {
        if (command.trimmed().isEmpty() || process.state() != QProcess::NotRunning)
            return false;
#ifdef Q_OS_WIN
        const auto shell = QStandardPaths::findExecutable(QStringLiteral("powershell.exe"));
        const QStringList arguments{QStringLiteral("-NoLogo"), QStringLiteral("-NoProfile"),
            QStringLiteral("-NonInteractive"), QStringLiteral("-Command"),
            QStringLiteral("[Console]::OutputEncoding = [Text.Encoding]::UTF8; ") + command};
#else
        const QString shell = QStringLiteral("/bin/sh");
        const QStringList arguments{QStringLiteral("-c"), command};
#endif
        if (shell.isEmpty()) {
            output.appendPlainText(tr("PowerShell could not be located."));
            return false;
        }
        decoder.resetState();
        output.appendPlainText(QStringLiteral("> ") + command);
        input.setEnabled(false);
        process.setWorkingDirectory(directory);
        process.start(shell, arguments, QIODevice::ReadOnly);
        return true;
    }

    void stop() { if (process.state() != QProcess::NotRunning) process.kill(); }
    void focusInput() { input.setFocus(); }
    std::function<void(const QString &, int, int)> openDiagnostic;
    QString directory;
    QProcess process;
    QPlainTextEdit output;

protected:
    bool eventFilter(QObject *object, QEvent *event) override {
        if (object == output.viewport() && event->type() == QEvent::MouseButtonDblClick && openDiagnostic) {
            const auto *click = static_cast<QMouseEvent *>(event);
            const auto text = output.cursorForPosition(click->position().toPoint()).block().text();
            static const QRegularExpression unixStyle(R"(^(.+?):(\d+)(?::(\d+))?:)");
            static const QRegularExpression msvcStyle(R"(^(.+?)\((\d+)(?:,(\d+))?\)\s*:)");
            auto match = unixStyle.match(text);
            if (!match.hasMatch()) match = msvcStyle.match(text);
            if (match.hasMatch()) {
                openDiagnostic(match.captured(1).trimmed(), match.captured(2).toInt(), match.captured(3).toInt());
                return true;
            }
        }
        return QWidget::eventFilter(object, event);
    }

private:
    QLineEdit input;
    QStringDecoder decoder{QStringDecoder::Utf8};
    void drain() {
        auto cursor = output.textCursor();
        cursor.movePosition(QTextCursor::End);
        const QString text = decoder(process.readAll());
        cursor.insertText(text);
        output.setTextCursor(cursor);
    }
};
