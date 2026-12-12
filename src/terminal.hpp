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
#include <QPainter>
#include <QElapsedTimer>
#include <QPushButton>
#include <QRegularExpression>
#include <QSplitter>
#include <QStandardPaths>
#include <QStringConverter>
#include <QTabWidget>
#include <QTextCursor>
#include <QTextBlock>
#include <QTextCharFormat>
#include <QWheelEvent>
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
                std::unique_lock lock(state->mutex);
                state->outputSpace.wait(lock, [&] { return state->closing || state->incoming.size() < 256 * 1024; });
                if (!state->closing) state->incoming.append(buffer.data(), size);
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
                qsizetype offset = 0;
                while (offset < bytes.size()) {
                    DWORD written = 0;
                    if (!WriteFile(input, bytes.constData() + offset, DWORD(bytes.size() - offset), &written, nullptr)
                        || !written) break;
                    offset += written;
                }
                if (offset != bytes.size()) break;
            }
            CloseHandle(input);
        });
        inputPipe = nullptr;
        blink.start();
        refresh.setInterval(20);
        connect(&refresh, &QTimer::timeout, this, [this] {
            flush();
            const bool next = !cursorBlinks || (blink.elapsed() / 500) % 2 == 0;
            if (next != cursorPhase) { cursorPhase = next; viewport()->update(); }
        });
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
        data->outputSpace.notify_one();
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
    void paintEvent(QPaintEvent *event) override {
        QPlainTextEdit::paintEvent(event);
        if (!hasFocus() || !cursorVisible || !cursorPhase || closedShown || outputCursor.isNull()) return;
        auto caret = cursorRect(outputCursor);
        if (!viewport()->rect().intersects(caret)) return;
        QPainter painter(viewport());
        painter.fillRect(QRect(caret.left(), caret.top(), 2, caret.height()), palette().text());
    }

    void wheelEvent(QWheelEvent *event) override {
        if (event->modifiers().testFlag(Qt::ControlModifier) && event->angleDelta().y()) {
            auto chosen = font();
            chosen.setPointSize(qBound(6, chosen.pointSize() + (event->angleDelta().y() > 0 ? 1 : -1), 36));
            setFont(chosen);
            event->accept();
        } else QPlainTextEdit::wheelEvent(event);
    }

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
        case Qt::Key_Up: forward(applicationCursor ? "\x1bOA" : "\x1b[A"); return;
        case Qt::Key_Down: forward(applicationCursor ? "\x1bOB" : "\x1b[B"); return;
        case Qt::Key_Right: forward(applicationCursor ? "\x1bOC" : "\x1b[C"); return;
        case Qt::Key_Left: forward(applicationCursor ? "\x1bOD" : "\x1b[D"); return;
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
        std::condition_variable changed, outputSpace;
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
    bool closedShown = false, cursorVisible = true, cursorBlinks = true;
    bool cursorPhase = true, applicationCursor = false;
    QElapsedTimer blink;
    int savedRow = 0, savedColumn = 0;
    static constexpr int screenRows = 32, screenColumns = 120;
    int screenTop() const { return qMax(0, document()->blockCount() - screenRows); }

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
        const HRESULT result = CreatePseudoConsole(COORD{screenColumns, screenRows}, pseudoInput, pseudoOutput, 0, &pseudo);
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
            blink.restart();
            cursorPhase = true;
        }
        data->changed.notify_one();
    }

    static QColor ansiColor(int index) {
        static const QStringList base{"#000000", "#cd3131", "#0dbc79", "#b7950b", "#3971ed", "#bc3fbc",
            "#1596a3", "#d0d0d0", "#666666", "#f14c4c", "#23d18b", "#f5d94a", "#5a98ff",
            "#d670d6", "#29b8db", "#ffffff"};
        if (index < 0 || index > 255) return {};
        if (index < 16) return QColor(base.at(index));
        if (index >= 232) {
            const int gray = 8 + 10 * (index - 232);
            return QColor(gray, gray, gray);
        }
        index -= 16;
        const auto component = [](int n) { return n == 0 ? 0 : 55 + 40 * n; };
        return QColor(component(index / 36), component(index / 6 % 6), component(index % 6));
    }

    void applySgr(const QString &parameters) {
        const auto codes = parameters.split(';');
        for (qsizetype i = 0; i < codes.size(); ++i) {
            bool valid;
            const int code = codes[i].isEmpty() ? 0 : codes[i].toInt(&valid);
            if (!codes[i].isEmpty() && !valid) continue;
            if (code == 0) outputFormat = QTextCharFormat();
            else if (code == 1) outputFormat.setFontWeight(QFont::Bold);
            else if (code == 22) outputFormat.clearProperty(QTextFormat::FontWeight);
            else if (code == 3 || code == 23) outputFormat.setFontItalic(code == 3);
            else if (code == 4 || code == 24) outputFormat.setFontUnderline(code == 4);
            else if (code == 39) outputFormat.clearForeground();
            else if (code == 49) outputFormat.clearBackground();
            else if ((code >= 30 && code <= 37) || (code >= 90 && code <= 97))
                outputFormat.setForeground(ansiColor(code >= 90 ? code - 82 : code - 30));
            else if ((code >= 40 && code <= 47) || (code >= 100 && code <= 107))
                outputFormat.setBackground(ansiColor(code >= 100 ? code - 92 : code - 40));
            else if ((code == 38 || code == 48) && i + 1 < codes.size()) {
                QColor color;
                const int flavor = codes[++i].toInt();
                if (flavor == 5 && i + 1 < codes.size()) color = ansiColor(codes[++i].toInt());
                if (flavor == 2 && i + 3 < codes.size()) {
                    const int r = codes[++i].toInt(), g = codes[++i].toInt(), b = codes[++i].toInt();
                    color = QColor(qBound(0, r, 255), qBound(0, g, 255), qBound(0, b, 255));
                }
                if (color.isValid()) {
                    if (code == 38) outputFormat.setForeground(color);
                    else outputFormat.setBackground(color);
                }
            }
        }
    }

    void moveToCell(QTextCursor &cursor, int row, int column) {
        row = qBound(0, row, screenTop() + screenRows - 1);
        column = qBound(0, column, screenColumns - 1);
        if (row >= document()->blockCount()) {
            cursor.movePosition(QTextCursor::End);
            while (row >= document()->blockCount()) cursor.insertBlock();
        }
        const auto block = document()->findBlockByNumber(row);
        cursor.setPosition(block.position() + qMin(column, block.length() - 1));
        if (column >= block.length()) cursor.insertText(QString(column - block.length() + 1, ' '), outputFormat);
    }

    void applyCsi(QTextCursor &cursor, QChar command) {
        if (escape.startsWith('?')) {
            if (command != 'h' && command != 'l') return;
            const bool enabled = command == 'h';
            const auto options = escape.mid(1).split(';');
            if (options.contains("1")) applicationCursor = enabled;
            if (options.contains("12")) cursorBlinks = enabled;
            if (options.contains("25")) cursorVisible = enabled;
            return;
        }
        const auto parameters = escape.split(';');
        const auto number = [&parameters](int index) { return parameters.value(index).toInt(); };
        const auto count = [&number](int index) { return qBound(1, number(index), 1000); };
        const int row = cursor.blockNumber(), column = cursor.positionInBlock();
        if (command == 'm') applySgr(escape);
        else if (command == 'H' || command == 'f') moveToCell(cursor, screenTop() + count(0) - 1, count(1) - 1);
        else if (command == 'A') moveToCell(cursor, qMax(screenTop(), row - count(0)), column);
        else if (command == 'B' || command == 'e') moveToCell(cursor, row + count(0), column);
        else if (command == 'C' || command == 'a') moveToCell(cursor, row, column + count(0));
        else if (command == 'D') moveToCell(cursor, row, column - count(0));
        else if (command == 'E') moveToCell(cursor, row + count(0), 0);
        else if (command == 'F') moveToCell(cursor, qMax(screenTop(), row - count(0)), 0);
        else if (command == 'G' || command == '`') moveToCell(cursor, row, count(0) - 1);
        else if (command == 'd') moveToCell(cursor, screenTop() + count(0) - 1, column);
        else if (command == 's') { savedRow = row - screenTop(); savedColumn = column; }
        else if (command == 'u') moveToCell(cursor, screenTop() + savedRow, savedColumn);
        else if (command == 'K') {
            const int start = cursor.block().position();
            const int end = start + cursor.block().length() - 1;
            const int position = cursor.position();
            if (number(0) == 0) {
                cursor.setPosition(end, QTextCursor::KeepAnchor);
                cursor.removeSelectedText();
            } else if (number(0) == 1 || number(0) == 2) {
                cursor.setPosition(start);
                cursor.setPosition(number(0) == 1 ? qMin(end, position + 1) : end, QTextCursor::KeepAnchor);
                cursor.insertText(QString(number(0) == 1 ? qMin(column + 1, end - start) : column, ' '));
                cursor.setPosition(start + column);
            }
        } else if (command == 'J') {
            if (number(0) == 0) {
                cursor.movePosition(QTextCursor::End, QTextCursor::KeepAnchor);
                cursor.removeSelectedText();
            } else if (number(0) == 2 || number(0) == 3) {
                cursor.select(QTextCursor::Document);
                cursor.removeSelectedText();
            }
        } else if (command == 'P' || command == 'X' || command == '@') {
            const int length = qMin(count(0), screenColumns - qMin(column, screenColumns));
            if (command != '@') {
                const int remaining = cursor.block().length() - 1 - column;
                cursor.setPosition(cursor.position() + qMin(length, remaining), QTextCursor::KeepAnchor);
            }
            if (command == 'P') cursor.removeSelectedText();
            else {
                const int pos = cursor.selectionStart();
                cursor.insertText(QString(length, ' '), outputFormat);
                cursor.setPosition(pos);
            }
        }
    }

    void flush() {
        QByteArray bytes;
        {
            std::lock_guard lock(data->mutex);
            bytes.swap(data->incoming);
        }
        data->outputSpace.notify_one();
        if (bytes.isEmpty()) {
            if (child && WaitForSingleObject(child, 0) == WAIT_OBJECT_0 && !closedShown) {
                closedShown = true;
                appendPlainText(tr("[Shell exited. Open a new tab to restart.]"));
            }
            return;
        }
        render(decode(bytes));
    }

    void render(const QString &text) {
        auto cursor = outputCursor.isNull() ? QTextCursor(document()) : outputCursor;
        cursor.beginEditBlock();
        for (auto c : text) {
            const auto code = c.unicode();
            if (mode == 2) {
                if (code >= 0x40 && code <= 0x7e) {
                    applyCsi(cursor, c);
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
                const int column = cursor.positionInBlock();
                if (!cursor.movePosition(QTextCursor::NextBlock)) {
                    cursor.movePosition(QTextCursor::EndOfBlock);
                    cursor.insertBlock();
                }
                moveToCell(cursor, cursor.blockNumber(), column);
            } else if (code == 8) {
                if (!cursor.atBlockStart()) cursor.movePosition(QTextCursor::PreviousCharacter);
            }
            else if (code >= 32 || code == 9) {
                if (!cursor.atBlockEnd()) cursor.movePosition(QTextCursor::Right, QTextCursor::KeepAnchor);
                cursor.insertText(QString(c), outputFormat);
            }
        }
        cursor.endEditBlock();
        outputCursor = cursor;
        viewport()->update();
        if (!textCursor().hasSelection()) {
            setTextCursor(cursor);
            ensureCursorVisible();
        }
    }
public:
    static bool verifyRedraw() {
        TerminalSession terminal({}, {}, {}, nullptr);
        terminal.clear();
        terminal.render("> ls\r\nfiles\r\n> python3 main.py");
        terminal.render("\x1b[3;3H\x1b[Kls");
        if (terminal.toPlainText() != "> ls\nfiles\n> ls") return false;
        terminal.render("\x1b[2D\x1b[Kpython3 main.py");
        return terminal.toPlainText() == "> ls\nfiles\n> python3 main.py";
    }
private:
    QTextCursor outputCursor;
    QTextCharFormat outputFormat;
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
        profile.addItems({"PowerShell", "PowerShell (no profile)", "Command Prompt", "WSL", "Bash", "C shell"});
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

    bool findOutput(const QString &text) {
        auto *page = tabs.currentWidget(); if (!page) return false;
        for (auto *session : page->findChildren<QPlainTextEdit *>()) {
            if (!session->find(text)) { session->moveCursor(QTextCursor::Start); if (!session->find(text)) continue; }
            session->setFocus(); return true;
        }
        return false;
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
        if (name == "PowerShell" || name == "PowerShell (no profile)") {
            program = QStandardPaths::findExecutable("pwsh.exe");
            if (program.isEmpty()) program = QStandardPaths::findExecutable("powershell.exe");
            arguments = name == "PowerShell" && QSettings().value("terminal/loadPowerShellProfile", false).toBool()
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
