#pragma once
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QSettings>
#include <QFileInfo>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSplitter>
#include <QStandardPaths>
#include <QStringConverter>
#include <QTabWidget>
#include <QTextCursor>
#include <QTimer>
#include <QVBoxLayout>
#include <memory>
#include <array>
#include <condition_variable>
#include <mutex>
#include <thread>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

class TerminalSession : public QPlainTextEdit {
public:
    TerminalSession(const QString &program, const QString &arguments, const QString &directory, QWidget *parent)
        : QPlainTextEdit(parent) {
        setReadOnly(true);
        setUndoRedoEnabled(false);
        setLineWrapMode(NoWrap);
        setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
        document()->setMaximumBlockCount(2500);
        if (!start(program, arguments, directory)) {
            setPlainText(tr("Could not start the shell (Windows error %1).").arg(startError));
            return;
        }
        reader = std::thread([state = data, output = outputPipe] {
            std::array<char, 4096> buffer;
            DWORD size;
            while (ReadFile(output, buffer.data(), DWORD(buffer.size()), &size, nullptr) && size) {
                std::lock_guard lock(state->mutex);
                if (state->incoming.size() < 4 * 1024 * 1024) state->incoming.append(buffer.data(), size);
            }
            CloseHandle(output);
        });
        outputPipe = nullptr;
        writer = std::thread([state = data, input = inputPipe] {
            for (;;) {
                QByteArray bytes;
                {
                    std::unique_lock lock(state->mutex);
                    state->changed.wait(lock, [&] { return state->closing || !state->outgoing.isEmpty(); });
                    if (state->closing) break;
                    bytes.swap(state->outgoing);
                }
                DWORD written = 0;
                if (!WriteFile(input, bytes.data(), DWORD(bytes.size()), &written, nullptr)) break;
            }
            CloseHandle(input);
        });
        inputPipe = nullptr;
        refresh.setInterval(25);
        connect(&refresh, &QTimer::timeout, this, [this] { flush(); });
        refresh.start();
        QTimer::singleShot(1800, this, [this] {
            if (document()->isEmpty() && child && WaitForSingleObject(child, 0) == WAIT_TIMEOUT)
                setPlaceholderText(tr("Shell connected. Click here and type a command."));
        });
    }
    ~TerminalSession() override {
        refresh.stop();
        if (child) {
            TerminateProcess(child, 1);
            CloseHandle(child);
        }
        {
            std::lock_guard lock(data->mutex);
            data->closing = true;
        }
        data->changed.notify_one();
        if (inputPipe) CloseHandle(inputPipe);
        if (outputPipe) CloseHandle(outputPipe);
        auto input = std::move(writer);
        auto output = std::move(reader);
        if (pseudo || input.joinable() || output.joinable())
            std::thread([handle = pseudo, input = std::move(input), output = std::move(output)]() mutable {
                if (handle) ClosePseudoConsole(handle);
                if (input.joinable()) input.join();
                if (output.joinable()) output.join();
            }).detach();
    }

protected:
    void keyPressEvent(QKeyEvent *event) override {
        if (event->matches(QKeySequence::Copy) && textCursor().hasSelection()) { copy(); return; }
        if (event->matches(QKeySequence::Paste)) { forward(QApplication::clipboard()->text().toUtf8()); return; }
        if (event->modifiers() & Qt::ControlModifier && event->key() >= Qt::Key_A && event->key() <= Qt::Key_Z) {
            forward(QByteArray(1, char(event->key() - Qt::Key_A + 1)));
            return;
        }
        switch (event->key()) {
        case Qt::Key_Return: case Qt::Key_Enter: forward("\r"); return;
        case Qt::Key_Backspace: forward("\x7f"); return;
        case Qt::Key_Tab: forward("\t"); return;
        case Qt::Key_Escape: forward("\x1b"); return;
        case Qt::Key_Up: forward("\x1b[A"); return;
        case Qt::Key_Down: forward("\x1b[B"); return;
        case Qt::Key_Right: forward("\x1b[C"); return;
        case Qt::Key_Left: forward("\x1b[D"); return;
        case Qt::Key_Delete: forward("\x1b[3~"); return;
        case Qt::Key_Home: forward("\x1b[H"); return;
        case Qt::Key_End: forward("\x1b[F"); return;
        default:
            if (!event->text().isEmpty()) forward(event->text().toUtf8());
            else QPlainTextEdit::keyPressEvent(event);
        }
    }

private:
    struct Buffers {
        std::mutex mutex;
        std::condition_variable changed;
        QByteArray incoming, outgoing;
        bool closing = false;
    };
    std::shared_ptr<Buffers> data = std::make_shared<Buffers>();
    std::thread reader, writer;
    QTimer refresh;
    QStringDecoder decode{QStringDecoder::Utf8};
    HANDLE inputPipe = nullptr, outputPipe = nullptr, child = nullptr;
    HPCON pseudo = nullptr;
    DWORD startError = 0;
    QString escape;
    int mode = 0;
    bool closedShown = false;

    bool start(const QString &program, const QString &arguments, const QString &directory) {
        if (program.isEmpty()) { startError = ERROR_FILE_NOT_FOUND; return false; }
        HANDLE pseudoInput = nullptr, pseudoOutput = nullptr;
        if (!CreatePipe(&pseudoInput, &inputPipe, nullptr, 0) ||
            !CreatePipe(&outputPipe, &pseudoOutput, nullptr, 0)) {
            startError = GetLastError();
            if (pseudoInput) CloseHandle(pseudoInput);
            if (pseudoOutput) CloseHandle(pseudoOutput);
            return false;
        }
        const HRESULT result = CreatePseudoConsole(COORD{120, 32}, pseudoInput, pseudoOutput, 0, &pseudo);
        CloseHandle(pseudoInput);
        CloseHandle(pseudoOutput);
        if (FAILED(result)) { startError = HRESULT_CODE(result); return false; }
        SIZE_T bytes = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
        auto *raw = HeapAlloc(GetProcessHeap(), 0, bytes);
        auto *attributes = static_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(raw);
        if (!attributes) { startError = ERROR_NOT_ENOUGH_MEMORY; return false; }
        const BOOL initialized = InitializeProcThreadAttributeList(attributes, 1, 0, &bytes);
        bool started = false;
        if (initialized && UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE,
                                                      pseudo, sizeof(HPCON), nullptr, nullptr)) {
            STARTUPINFOEXW info{};
            info.StartupInfo.cb = sizeof(info);
            info.lpAttributeList = attributes;
            PROCESS_INFORMATION process{};
            auto command = (QString("\"%1\" %2").arg(program, arguments)).toStdWString();
            const auto executable = program.toStdWString();
            const auto working = directory.toStdWString();
            started = CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, FALSE,
                                     EXTENDED_STARTUPINFO_PRESENT, nullptr,
                                     working.empty() ? nullptr : working.c_str(), &info.StartupInfo, &process);
            if (started) { child = process.hProcess; CloseHandle(process.hThread); }
        }
        if (!started) startError = GetLastError();
        if (initialized) DeleteProcThreadAttributeList(attributes);
        HeapFree(GetProcessHeap(), 0, raw);
        return started;
    }

    void forward(const QByteArray &bytes) {
        if (!child || !writer.joinable()) return;
        {
            std::lock_guard lock(data->mutex);
            if (data->outgoing.size() > 1024 * 1024) return;
            data->outgoing.append(bytes);
        }
        data->changed.notify_one();
    }

    void flush() {
        QByteArray bytes;
        {
            std::lock_guard lock(data->mutex);
            bytes.swap(data->incoming);
        }
        if (bytes.isEmpty()) {
            if (child && WaitForSingleObject(child, 0) == WAIT_OBJECT_0 && !closedShown) {
                closedShown = true;
                appendPlainText(tr("[Shell exited. Open a new tab to restart.]"));
            }
            return;
        }
        const QString text = decode(bytes);
        auto cursor = outputCursor.isNull() ? QTextCursor(document()) : outputCursor;
        cursor.beginEditBlock();
        for (auto c : text) {
            const auto code = c.unicode();
            if (mode == 2) {
                if (code >= 0x40 && code <= 0x7e) {
                    bool ok;
                    const auto n = escape.section(';', 0, 0).toInt(&ok);
                    const auto count = ok ? qBound(1, n, 1000) : 1;
                    if (c == 'D') cursor.movePosition(QTextCursor::Left, QTextCursor::MoveAnchor, count);
                    else if (c == 'C') cursor.movePosition(QTextCursor::Right, QTextCursor::MoveAnchor, count);
                    else if (c == 'G') {
                        cursor.movePosition(QTextCursor::StartOfBlock);
                        cursor.movePosition(QTextCursor::Right, QTextCursor::MoveAnchor, count - 1);
                    } else if (c == 'K') {
                        cursor.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
                        cursor.removeSelectedText();
                    } else if (c == 'J' && n == 2) {
                        cursor.select(QTextCursor::Document);
                        cursor.removeSelectedText();
                    }
                    mode = 0;
                } else if (escape.size() < 32) escape += c;
                else mode = 0;
                continue;
            }
            if (mode == 3 || mode == 4) {
                if (code == 7 || (mode == 4 && c == '\\')) mode = 0;
                else mode = code == 27 ? 4 : 3;
                continue;
            }
            if (mode == 1) {
                mode = c == '[' ? 2 : c == ']' ? 3 : 0;
                escape.clear();
                continue;
            }
            if (code == 27) { mode = 1; continue; }
            if (code == 13) cursor.movePosition(QTextCursor::StartOfBlock);
            else if (code == 10) {
                if (!cursor.movePosition(QTextCursor::NextBlock)) {
                    cursor.movePosition(QTextCursor::EndOfBlock);
                    cursor.insertBlock();
                }
            } else if (code == 8) cursor.movePosition(QTextCursor::Left);
            else if (code >= 32 || code == 9) {
                if (!cursor.atBlockEnd()) cursor.movePosition(QTextCursor::Right, QTextCursor::KeepAnchor);
                cursor.insertText(QString(c));
            }
        }
        cursor.endEditBlock();
        outputCursor = cursor;
        if (!textCursor().hasSelection()) {
            setTextCursor(cursor);
            ensureCursorVisible();
        }
    }
    QTextCursor outputCursor;
};
#endif

class TerminalPanel : public QWidget {
public:
    explicit TerminalPanel(QWidget *parent = nullptr) : QWidget(parent) {
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(2, 2, 2, 2);
        auto *controls = new QHBoxLayout;
        controls->addWidget(&profile);
#ifdef Q_OS_WIN
        profile.addItems({"PowerShell", "Command Prompt", "WSL", "Bash", "C shell"});
        controls->addWidget(new QLabel(tr("Select a shell, then choose New tab or Split."), this));
#endif
        for (const auto &item : {tr("New tab"), tr("Split"), tr("Close pane")}) {
            auto *button = new QPushButton(item, this);
            controls->addWidget(button);
            if (item == tr("New tab")) connect(button, &QPushButton::clicked, this, [this] { open(false); });
            else if (item == tr("Split")) connect(button, &QPushButton::clicked, this, [this] { open(true); });
            else connect(button, &QPushButton::clicked, this, [this] { closePane(); });
        }
        controls->addStretch();
        layout->addLayout(controls);
        layout->addWidget(&tabs);
        tabs.setTabsClosable(true);
        connect(&tabs, &QTabWidget::tabCloseRequested, this, [this](int index) {
            auto *pane = tabs.widget(index);
            tabs.removeTab(index);
            delete pane;
        });
    }
    void activate() {
        if (tabs.count() == 0) open(false);
        else if (auto *pane = static_cast<QSplitter *>(tabs.currentWidget()); pane && pane->count())
            pane->widget(pane->count() - 1)->setFocus();
    }
    void closeAll() {
        while (tabs.count()) {
            auto *page = tabs.widget(0);
            tabs.removeTab(0);
            delete page;
        }
    }
    static QFont configuredFont() {
        return QSettings().value("terminal/font", QFontDatabase::systemFont(QFontDatabase::FixedFont)).value<QFont>();
    }

    void applyAppearance() {
#ifdef Q_OS_WIN
        for (auto *session : tabs.findChildren<QPlainTextEdit *>()) styleSession(session);
#endif
    }

    QString directory;

private:
    QComboBox profile;
    QTabWidget tabs;
    void closePane() {
        auto *pane = static_cast<QSplitter *>(tabs.currentWidget());
        if (!pane) return;
        auto *focus = QApplication::focusWidget();
        for (int i = 0; i < pane->count(); ++i) {
            auto *device = pane->widget(i);
            if (device == focus || device->isAncestorOf(focus)) { delete device; break; }
            if (i == pane->count() - 1) { delete device; break; }
        }
        if (!pane->count()) { tabs.removeTab(tabs.indexOf(pane)); delete pane; }
    }
    static void styleSession(QPlainTextEdit *session) {
        QSettings settings;
        auto colors = qApp->palette();
        const auto text = settings.value("terminal/text").value<QColor>();
        const auto background = settings.value("terminal/background").value<QColor>();
        if (text.isValid()) colors.setColor(QPalette::Text, text);
        if (background.isValid()) colors.setColor(QPalette::Base, background);
        session->setPalette(colors);
        session->setFont(configuredFont());
    }

    void open(bool split) {
#ifdef Q_OS_WIN
        const auto name = profile.currentText();
        QString program, arguments;
        if (name == "PowerShell") {
            program = QStandardPaths::findExecutable("pwsh.exe");
            if (program.isEmpty()) program = QStandardPaths::findExecutable("powershell.exe");
            arguments = QSettings().value("terminal/loadPowerShellProfile", false).toBool()
                ? "-NoLogo" : "-NoLogo -NoProfile";
        } else if (name == "Command Prompt") {
            program = QStandardPaths::findExecutable("cmd.exe");
            arguments = "/D";
        } else if (name == "WSL") {
            program = QStandardPaths::findExecutable("wsl.exe");
        } else if (name == "Bash") {
            program = QStandardPaths::findExecutable("bash.exe");
            arguments = "-il";
        } else {
            program = QStandardPaths::findExecutable("tcsh.exe");
            if (program.isEmpty()) program = QStandardPaths::findExecutable("csh.exe");
            if (program.isEmpty()) {
                program = QStandardPaths::findExecutable("wsl.exe");
                arguments = "--exec csh -i";
            } else arguments = "-i";
        }
        auto *pane = split ? static_cast<QSplitter *>(tabs.currentWidget()) : nullptr;
        if (!pane) {
            pane = new QSplitter(Qt::Horizontal, &tabs);
            tabs.setCurrentIndex(tabs.addTab(pane, name));
        }
        auto *session = new TerminalSession(program, arguments, QFileInfo(directory).isDir() ? directory : QString(), pane);
        styleSession(session);
        pane->addWidget(session);
        session->setFocus();
#else
        Q_UNUSED(split);
#endif
    }
};
