#pragma once
#include "vt_screen.hpp"
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSettings>
#include <QSpinBox>
#include <QSplitter>
#include <QStandardPaths>
#include <QStringConverter>
#include <QTabBar>
#include <QTabWidget>
#include <QTextBlock>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTimer>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <array>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <TlHelp32.h>
#include <windows.h>

class TerminalSession : public QPlainTextEdit {
  public:
    TerminalSession(const QString &program, const QString &arguments, const QString &directory,
                    QWidget *parent)
        : QPlainTextEdit(parent) {
        setReadOnly(true);
        setUndoRedoEnabled(false);
        setLineWrapMode(NoWrap);
        setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
        document()->setMaximumBlockCount(100300);
        engine.setLimits(QSettings().value("terminal/scrollbackLines", 2500).toInt(),
                         qint64(QSettings().value("terminal/scrollbackMiB", 32).toInt()) * 1024 * 1024);
        engine.write = [this](const QByteArray &bytes) {
            forward(bytes);
        };
        engine.titleChanged = [this](const QString &title) {
            if (titleChanged)
                titleChanged(title);
        };
        workingDirectory = directory;
        setProperty("shellProgram", program);
        setProperty("shellArguments", arguments);
        setProperty("shellDirectory", directory);
        if (!start(program, arguments, directory)) {
            setPlainText(tr("Could not start the shell (Windows error %1).").arg(startError));
            return;
        }
        reader = std::thread([state = data, output = outputPipe] {
            std::array<char, 4096> buffer;
            DWORD size;
            while (ReadFile(output, buffer.data(), DWORD(buffer.size()), &size, nullptr) && size) {
                std::unique_lock lock(state->mutex);
                state->outputSpace.wait(lock, [&] {
                    return state->closing || state->incoming.size() < 256 * 1024;
                });
                if (!state->closing)
                    state->incoming.append(buffer.data(), size);
            }
            CloseHandle(output);
        });
        outputPipe = nullptr;
        writer = std::thread([state = data, input = inputPipe] {
            for (;;) {
                QByteArray bytes;
                {
                    std::unique_lock lock(state->mutex);
                    state->changed.wait(lock, [&] {
                        return state->closing || !state->outgoing.isEmpty();
                    });
                    if (state->closing)
                        break;
                    bytes.swap(state->outgoing);
                }
                qsizetype offset = 0;
                while (offset < bytes.size()) {
                    DWORD written = 0;
                    if (!WriteFile(input, bytes.constData() + offset, DWORD(bytes.size() - offset), &written,
                                   nullptr) ||
                        !written)
                        break;
                    offset += written;
                }
                if (offset != bytes.size())
                    break;
            }
            CloseHandle(input);
        });
        inputPipe = nullptr;
        blink.start();
        refresh.setInterval(20);
        connect(&refresh, &QTimer::timeout, this, [this] {
            flush();
            const bool next = !engine.cursorBlinks || (blink.elapsed() / 500) % 2 == 0;
            if (next != cursorPhase) {
                cursorPhase = next;
                viewport()->update();
            }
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
        if (inputPipe)
            CloseHandle(inputPipe);
        if (outputPipe)
            CloseHandle(outputPipe);
        auto input = std::move(writer);
        auto output = std::move(reader);
        if (pseudo || input.joinable() || output.joinable())
            std::thread([handle = pseudo, input = std::move(input), output = std::move(output)]() mutable {
                if (handle)
                    ClosePseudoConsole(handle);
                if (input.joinable())
                    input.join();
                if (output.joinable())
                    output.join();
            }).detach();
    }

  public:
    std::function<void(const QString &)> titleChanged;
    std::function<void(const QString &, int, int)> openLocation;
    QString workingDirectory;
    void clearScreen(bool keepHistory) {
        engine.clearScreen(keepHistory);
        display();
    }
    QString foregroundProcess() const {
        const DWORD root = child ? GetProcessId(child) : 0;
        if (!root)
            return {};
        HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snapshot == INVALID_HANDLE_VALUE)
            return {};
        QHash<DWORD, QPair<DWORD, QString>> entries;
        PROCESSENTRY32W entry{};
        entry.dwSize = sizeof(entry);
        if (Process32FirstW(snapshot, &entry))
            do {
                entries.insert(entry.th32ProcessID,
                               {entry.th32ParentProcessID, QString::fromWCharArray(entry.szExeFile)});
            } while (Process32NextW(snapshot, &entry));
        CloseHandle(snapshot);
        DWORD selected = root;
        for (int depth = 0; depth < 12; ++depth) {
            DWORD next = 0;
            for (auto i = entries.cbegin(); i != entries.cend(); ++i)
                if (i.value().first == selected) {
                    next = i.key();
                    break;
                }
            if (!next)
                break;
            selected = next;
        }
        return entries.value(selected).second;
    }
    void updateTerminalSettings() {
        engine.setLimits(QSettings().value("terminal/scrollbackLines", 2500).toInt(),
                         qint64(QSettings().value("terminal/scrollbackMiB", 32).toInt()) * 1024 * 1024);
        engine.dirty = true;
        display();
    }
    void applyTerminalColors() {
        engine.setColors(palette().color(QPalette::Text), palette().color(QPalette::Base));
        display();
    }
    qint64 processId() const {
        return child ? GetProcessId(child) : 0;
    }
    static bool verifyRedraw() {
        TerminalSession terminal({}, {}, {}, nullptr);
        terminal.clear();
        terminal.engine.feed("> ls\r\nfiles\r\n> python3 main.py");
        terminal.engine.feed("\x1b[3;3H\x1b[Kls");
        terminal.display();
        const auto plain = [](const QString &text) {
            QStringList rows;
            for (auto line : text.split('\n')) {
                while (line.endsWith(' '))
                    line.chop(1);
                rows.append(line);
            }
            return rows.join('\n');
        };
        if (plain(terminal.toPlainText()) != "> ls\nfiles\n> ls")
            return false;
        terminal.engine.feed("\x1b[2D\x1b[Kpython3 main.py");
        terminal.display();
        return plain(terminal.toPlainText()) == "> ls\nfiles\n> python3 main.py";
    }

  protected:
    void paintEvent(QPaintEvent *event) override {
        QPlainTextEdit::paintEvent(event);
        if (!hasFocus() || !engine.cursorVisible || !cursorPhase || closedShown || outputCursor.isNull())
            return;
        const auto caret = cursorRect(outputCursor);
        if (!viewport()->rect().intersects(caret))
            return;
        QPainter painter(viewport());
        painter.fillRect(QRect(caret.left(), caret.top(), 2, caret.height()), palette().text());
    }
    void resizeEvent(QResizeEvent *event) override {
        QPlainTextEdit::resizeEvent(event);
        const int cols = qBound(10, viewport()->width() / qMax(1, fontMetrics().horizontalAdvance('M')), 400),
                  rows = qBound(2, viewport()->height() / qMax(1, fontMetrics().height()), 200);
        engine.resize(rows, cols);
        if (pseudo)
            ResizePseudoConsole(pseudo, COORD{SHORT(cols), SHORT(rows)});
        display();
    }
    void changeEvent(QEvent *event) override {
        QPlainTextEdit::changeEvent(event);
        if (event->type() == QEvent::FontChange) {
            const int columns =
                qBound(10, viewport()->width() / qMax(1, fontMetrics().horizontalAdvance('M')), 400);
            const int rows = qBound(2, viewport()->height() / qMax(1, fontMetrics().height()), 200);
            engine.resize(rows, columns);
            if (pseudo)
                ResizePseudoConsole(pseudo, COORD{SHORT(columns), SHORT(rows)});
            display();
        }
    }
    void wheelEvent(QWheelEvent *event) override {
        if (event->modifiers().testFlag(Qt::ControlModifier) && event->angleDelta().y()) {
            auto chosen = font();
            chosen.setPointSize(qBound(6, chosen.pointSize() + (event->angleDelta().y() > 0 ? 1 : -1), 36));
            setFont(chosen);
            event->accept();
        } else
            QPlainTextEdit::wheelEvent(event);
    }
    static VTermModifier modifiers(Qt::KeyboardModifiers m) {
        int flags = 0;
        if (m & Qt::ControlModifier)
            flags |= VTERM_MOD_CTRL;
        if (m & Qt::AltModifier)
            flags |= VTERM_MOD_ALT;
        if (m & Qt::ShiftModifier)
            flags |= VTERM_MOD_SHIFT;
        return VTermModifier(flags);
    }
    void pasteText() {
        auto text = QApplication::clipboard()->text();
        if (text.toUtf8().size() > 1024 * 1024)
            return;
        if ((text.contains('\n') || text.contains('\r')) &&
            QSettings().value("terminal/confirmMultilinePaste", true).toBool() &&
            QMessageBox::question(
                this, tr("Paste Multiple Lines"),
                tr("Paste this multiline text into the running shell?\n%1").arg(text.left(2000))) !=
                QMessageBox::Yes)
            return;
        engine.paste(text.toUtf8(), QSettings().value("terminal/bracketedPaste", true).toBool());
    }
    void keyPressEvent(QKeyEvent *event) override {
        if ((event->matches(QKeySequence::Copy) ||
             (event->modifiers() == (Qt::ControlModifier | Qt::ShiftModifier) &&
              event->key() == Qt::Key_C)) &&
            textCursor().hasSelection()) {
            copy();
            return;
        }
        if (event->matches(QKeySequence::Paste) ||
            (event->modifiers() == (Qt::ControlModifier | Qt::ShiftModifier) && event->key() == Qt::Key_V)) {
            pasteText();
            return;
        }
        VTermKey key = VTERM_KEY_NONE;
        switch (event->key()) {
        case Qt::Key_Return:
        case Qt::Key_Enter:
            key = VTERM_KEY_ENTER;
            break;
        case Qt::Key_Tab:
        case Qt::Key_Backtab:
            key = VTERM_KEY_TAB;
            break;
        case Qt::Key_Backspace:
            key = VTERM_KEY_BACKSPACE;
            break;
        case Qt::Key_Escape:
            key = VTERM_KEY_ESCAPE;
            break;
        case Qt::Key_Up:
            key = VTERM_KEY_UP;
            break;
        case Qt::Key_Down:
            key = VTERM_KEY_DOWN;
            break;
        case Qt::Key_Left:
            key = VTERM_KEY_LEFT;
            break;
        case Qt::Key_Right:
            key = VTERM_KEY_RIGHT;
            break;
        case Qt::Key_Home:
            key = VTERM_KEY_HOME;
            break;
        case Qt::Key_End:
            key = VTERM_KEY_END;
            break;
        case Qt::Key_Delete:
            key = VTERM_KEY_DEL;
            break;
        case Qt::Key_Insert:
            key = VTERM_KEY_INS;
            break;
        case Qt::Key_PageUp:
            key = VTERM_KEY_PAGEUP;
            break;
        case Qt::Key_PageDown:
            key = VTERM_KEY_PAGEDOWN;
            break;
        }
        if (event->key() >= Qt::Key_F1 && event->key() <= Qt::Key_F35)
            key = VTermKey(VTERM_KEY_FUNCTION(event->key() - Qt::Key_F1 + 1));
        if (key != VTERM_KEY_NONE)
            engine.key(key, modifiers(event->modifiers()));
        else if (event->modifiers().testFlag(Qt::ControlModifier) && event->key() >= Qt::Key_A &&
                 event->key() <= Qt::Key_Z)
            engine.character('a' + event->key() - Qt::Key_A, modifiers(event->modifiers()));
        else
            for (auto c : event->text().toUcs4())
                engine.character(c, modifiers(event->modifiers()));
    }
    void mousePressEvent(QMouseEvent *event) override {
        if (event->modifiers().testFlag(Qt::ControlModifier) && event->button() == Qt::LeftButton) {
            const auto line = cursorForPosition(event->position().toPoint()).block().text();
            auto match = QRegularExpression("https?://[^\\s<>\"]+").match(line);
            if (match.hasMatch()) {
                QDesktopServices::openUrl(QUrl(match.captured()));
                return;
            }
            match = QRegularExpression(R"(^(.+?):(\d+)(?::(\d+))?(?:\s|:|$))").match(line.trimmed());
            if (match.hasMatch() && openLocation) {
                auto path = match.captured(1);
                if (!QDir::isAbsolutePath(path))
                    path = QDir(workingDirectory).filePath(path);
                openLocation(path, match.captured(2).toInt(), match.captured(3).toInt());
                return;
            }
        }
        if (engine.mouseMode && !event->modifiers().testFlag(Qt::ShiftModifier)) {
            engine.mouse(event->position().y() / qMax(1, fontMetrics().height()),
                         event->position().x() / qMax(1, fontMetrics().horizontalAdvance('M')),
                         event->button() == Qt::LeftButton     ? 1
                         : event->button() == Qt::MiddleButton ? 2
                                                               : 3,
                         true, modifiers(event->modifiers()));
            return;
        }
        QPlainTextEdit::mousePressEvent(event);
    }
    void mouseReleaseEvent(QMouseEvent *event) override {
        if (engine.mouseMode && !event->modifiers().testFlag(Qt::ShiftModifier)) {
            engine.mouse(event->position().y() / qMax(1, fontMetrics().height()),
                         event->position().x() / qMax(1, fontMetrics().horizontalAdvance('M')),
                         event->button() == Qt::LeftButton ? 1 : 3, false, modifiers(event->modifiers()));
            return;
        }
        QPlainTextEdit::mouseReleaseEvent(event);
    }

  private:
    VtScreen engine;
    QList<VtScreen::Line> displayed;
    QTextCursor outputCursor;
    struct Buffers {
        std::mutex mutex;
        std::condition_variable changed, outputSpace;
        QByteArray incoming, outgoing;
        bool closing = false;
    };
    std::shared_ptr<Buffers> data = std::make_shared<Buffers>();
    std::thread reader, writer;
    QTimer refresh;
    HANDLE inputPipe = nullptr, outputPipe = nullptr, child = nullptr;
    HPCON pseudo = nullptr;
    DWORD startError = 0;
    bool closedShown = false;
    bool cursorPhase = true;
    QElapsedTimer blink;
    static constexpr int screenRows = 32, screenColumns = 120;

    bool start(const QString &program, const QString &arguments, const QString &directory) {
        if (program.isEmpty()) {
            startError = ERROR_FILE_NOT_FOUND;
            return false;
        }
        HANDLE pseudoInput = nullptr, pseudoOutput = nullptr;
        if (!CreatePipe(&pseudoInput, &inputPipe, nullptr, 0) ||
            !CreatePipe(&outputPipe, &pseudoOutput, nullptr, 0)) {
            startError = GetLastError();
            if (pseudoInput)
                CloseHandle(pseudoInput);
            if (pseudoOutput)
                CloseHandle(pseudoOutput);
            return false;
        }
        const HRESULT result = CreatePseudoConsole(COORD{SHORT(engine.columns()), SHORT(engine.rows())},
                                                   pseudoInput, pseudoOutput, 0, &pseudo);
        CloseHandle(pseudoInput);
        CloseHandle(pseudoOutput);
        if (FAILED(result)) {
            startError = HRESULT_CODE(result);
            return false;
        }
        SIZE_T bytes = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
        auto *raw = HeapAlloc(GetProcessHeap(), 0, bytes);
        auto *attributes = static_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(raw);
        if (!attributes) {
            startError = ERROR_NOT_ENOUGH_MEMORY;
            return false;
        }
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
            started = CreateProcessW(
                executable.c_str(), command.data(), nullptr, nullptr, FALSE, EXTENDED_STARTUPINFO_PRESENT,
                nullptr, working.empty() ? nullptr : working.c_str(), &info.StartupInfo, &process);
            if (started) {
                child = process.hProcess;
                CloseHandle(process.hThread);
            }
        }
        if (!started)
            startError = GetLastError();
        if (initialized)
            DeleteProcThreadAttributeList(attributes);
        HeapFree(GetProcessHeap(), 0, raw);
        return started;
    }

    void forward(const QByteArray &bytes) {
        if (!child || !writer.joinable())
            return;
        {
            std::lock_guard lock(data->mutex);
            if (data->outgoing.size() > 1024 * 1024)
                return;
            data->outgoing.append(bytes);
            blink.restart();
            cursorPhase = true;
        }
        data->changed.notify_one();
    }

    void flush() {
        QByteArray bytes;
        {
            std::lock_guard lock(data->mutex);
            bytes.swap(data->incoming);
        }
        data->outputSpace.notify_one();
        if (!bytes.isEmpty()) {
            engine.feed(bytes);
            display();
        }
        if (child && WaitForSingleObject(child, 0) == WAIT_OBJECT_0 && !closedShown) {
            closedShown = true;
            setPlaceholderText(tr("Shell exited. Open a new tab to restart."));
        }
    }
    void display() {
        if (!engine.dirty)
            return;
        const auto frame = engine.frame();
        int first = 0;
        const auto same = [](const VtScreen::Line &a, const VtScreen::Line &b) {
            if (a.text != b.text || a.spans.size() != b.spans.size())
                return false;
            for (int i = 0; i < a.spans.size(); ++i)
                if (a.spans[i].start != b.spans[i].start || a.spans[i].length != b.spans[i].length ||
                    a.spans[i].format != b.spans[i].format)
                    return false;
            return true;
        };
        while (first < displayed.size() && first < frame.size() && same(displayed[first], frame[first]))
            ++first;
        const bool follow = verticalScrollBar()->value() >= verticalScrollBar()->maximum() - 2;
        const int scroll = verticalScrollBar()->value();
        if (first < displayed.size() || first < frame.size()) {
            QTextCursor edit(document());
            const auto block = document()->findBlockByNumber(first);
            if (block.isValid())
                edit.setPosition(block.position());
            else
                edit.movePosition(QTextCursor::End);
            edit.beginEditBlock();
            edit.movePosition(QTextCursor::End, QTextCursor::KeepAnchor);
            edit.removeSelectedText();
            if (first >= document()->blockCount() && first > 0)
                edit.insertBlock();
            for (int i = first; i < frame.size(); ++i) {
                if (i > first)
                    edit.insertBlock();
                for (const auto &span : frame[i].spans)
                    edit.insertText(frame[i].text.mid(span.start, span.length), span.format);
            }
            edit.endEditBlock();
            displayed = frame;
        }
        const auto block = document()->findBlockByNumber(engine.cursorLine());
        if (block.isValid()) {
            outputCursor = QTextCursor(block);
            outputCursor.setPosition(block.position() + qMin(engine.cursorOffset(), block.length() - 1));
        }
        if (follow && !textCursor().hasSelection()) {
            verticalScrollBar()->setValue(verticalScrollBar()->maximum());
        } else
            verticalScrollBar()->setValue(scroll);
        viewport()->update();
    }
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
        profile.addItems({"PowerShell", "PowerShell (no profile)", "Command Prompt", "WSL", "Git Bash",
                          "Bash", "C shell"});
        controls->addWidget(new QLabel(tr("Select a shell, then choose New tab or Split."), this));
#endif
        for (const auto &item : {tr("New tab"), tr("Split"), tr("Close pane")}) {
            auto *button = new QPushButton(item, this);
            controls->addWidget(button);
            if (item == tr("New tab"))
                connect(button, &QPushButton::clicked, this, [this] {
                    open(false);
                });
            else if (item == tr("Split"))
                connect(button, &QPushButton::clicked, this, [this] {
                    open(true);
                });
            else
                connect(button, &QPushButton::clicked, this, [this] {
                    closePane();
                });
        }
        controls->addStretch();
        layout->addLayout(controls);
        layout->addWidget(&tabs);
        tabs.setTabsClosable(true);
        for (const auto &item : QSettings().value("terminal/profiles").toList()) {
            const auto profileData = item.toMap();
            profile.addItem(profileData.value("name").toString(), profileData);
        }
        tabs.setContextMenuPolicy(Qt::CustomContextMenu);
        connect(&tabs, &QWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
            QMenu menu(this);
            menu.addAction(tr("Rename Tab…"), this, [this] {
                if (tabs.currentIndex() < 0)
                    return;
                bool ok;
                const auto name =
                    QInputDialog::getText(this, tr("Terminal Name"), tr("Name"), QLineEdit::Normal,
                                          tabs.tabText(tabs.currentIndex()), &ok);
                if (ok && !name.trimmed().isEmpty()) {
                    tabs.setTabText(tabs.currentIndex(), name.left(100));
                    tabs.currentWidget()->setProperty("manualTitle", true);
                }
            });
            menu.addAction(tr("Move Active Pane to New Tab"), this, [this] {
                movePane(-1);
            });
            auto *targets = menu.addMenu(tr("Move Active Pane to Tab"));
            for (int i = 0; i < tabs.count(); ++i)
                if (i != tabs.currentIndex())
                    targets->addAction(tabs.tabText(i), this, [this, i] {
                        movePane(i);
                    });
            menu.addAction(tr("Clear Screen, Keep Scrollback"), this, [this] {
                clearActive(true);
            });
            menu.addAction(tr("Clear Screen and Scrollback"), this, [this] {
                clearActive(false);
            });
            menu.exec(tabs.mapToGlobal(pos));
        });
        metadata.setInterval(2500);
        connect(&metadata, &QTimer::timeout, this, [this] {
#ifdef Q_OS_WIN
            if (!QSettings().value("terminal/showProcess", true).toBool())
                return;
            for (int i = 0; i < tabs.count(); ++i)
                if (!tabs.widget(i)->property("manualTitle").toBool()) {
                    for (auto *view : tabs.widget(i)->findChildren<QPlainTextEdit *>())
                        if (auto *session = dynamic_cast<TerminalSession *>(view)) {
                            const auto process = session->foregroundProcess();
                            if (!process.isEmpty())
                                tabs.setTabText(i, process);
                            break;
                        }
                }
#endif
        });
        metadata.start();
        connect(&tabs, &QTabWidget::tabCloseRequested, this, [this](int index) {
            auto *pane = tabs.widget(index);
            tabs.removeTab(index);
            delete pane;
        });
    }
    void activate() {
        if (tabs.count() == 0)
            open(false);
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
        return QSettings()
            .value("terminal/font", QFontDatabase::systemFont(QFontDatabase::FixedFont))
            .value<QFont>();
    }

    void applyAppearance() {
#ifdef Q_OS_WIN
        for (auto *session : tabs.findChildren<QPlainTextEdit *>())
            styleSession(session);
#endif
    }

    bool findOutput(const QString &text) {
        auto *page = tabs.currentWidget();
        if (!page)
            return false;
        for (auto *session : page->findChildren<QPlainTextEdit *>()) {
            if (!session->find(text)) {
                session->moveCursor(QTextCursor::Start);
                if (!session->find(text))
                    continue;
            }
            session->setFocus();
            return true;
        }
        return false;
    }
    void openAt(const QString &path) {
        forcedDirectory = path;
        open(false);
        forcedDirectory.clear();
    }
    std::function<void(const QString &, int, int)> openLocation;
    void clearActive(bool keep) {
#ifdef Q_OS_WIN
        if (auto *s = activeSession())
            s->clearScreen(keep);
#else
        Q_UNUSED(keep);
#endif
    }
    void saveSessions() {
        QVariantList records;
        for (int i = 0; i < tabs.count() && i < 20; ++i) {
            QVariantList panes;
            for (auto *s : tabs.widget(i)->findChildren<QPlainTextEdit *>())
                panes.append(QVariantMap{{"program", s->property("shellProgram")},
                                         {"arguments", s->property("shellArguments")},
                                         {"directory", s->property("shellDirectory")}});
            records.append(QVariantMap{{"name", tabs.tabText(i)}, {"panes", panes}});
        }
        QSettings().setValue("terminal/savedSessions", records);
    }
    void restoreSessions() {
        for (const auto &value : QSettings().value("terminal/savedSessions").toList().mid(0, 20)) {
            const auto record = value.toMap();
            auto *pane = new QSplitter(Qt::Horizontal, &tabs);
            tabs.addTab(pane, record.value("name").toString());
            for (const auto &p : record.value("panes").toList().mid(0, 10)) {
                const auto data = p.toMap();
                auto *start = new QPushButton(
                    tr("Start saved shell in %1").arg(data.value("directory").toString()), pane);
                pane->addWidget(start);
                connect(start, &QPushButton::clicked, this, [this, pane, start, data] {
#ifdef Q_OS_WIN
                    auto *session = new TerminalSession(data.value("program").toString(),
                                                        data.value("arguments").toString(),
                                                        data.value("directory").toString(), pane);
                    styleSession(session);
                    pane->replaceWidget(pane->indexOf(start), session);
                    session->openLocation = openLocation;
                    start->deleteLater();
#endif
                });
            }
        }
    }
    void configure() {
        QDialog dialog(this);
        dialog.setWindowTitle(tr("Terminal Profiles and Behavior"));
        QFormLayout layout(&dialog);
        QPlainTextEdit profiles;
        profiles.setPlainText(QString::fromUtf8(
            QJsonDocument::fromVariant(QSettings().value("terminal/profiles").toList()).toJson()));
        layout.addRow(tr("Profiles JSON array: name, program, arguments, directory, color"), &profiles);
        QSpinBox lines, memory;
        lines.setRange(0, 100000);
        lines.setValue(QSettings().value("terminal/scrollbackLines", 2500).toInt());
        memory.setRange(1, 256);
        memory.setValue(QSettings().value("terminal/scrollbackMiB", 32).toInt());
        layout.addRow(tr("Scrollback lines"), &lines);
        layout.addRow(tr("Scrollback MiB"), &memory);
        QCheckBox paste(tr("Bracketed paste")), warning(tr("Confirm multiline paste")),
            process(tr("Show process name"));
        paste.setChecked(QSettings().value("terminal/bracketedPaste", true).toBool());
        warning.setChecked(QSettings().value("terminal/confirmMultilinePaste", true).toBool());
        process.setChecked(QSettings().value("terminal/showProcess", true).toBool());
        layout.addRow(&paste);
        layout.addRow(&warning);
        layout.addRow(&process);
        QDialogButtonBox b(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        layout.addRow(&b);
        connect(&b, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        connect(&b, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        if (dialog.exec() != QDialog::Accepted)
            return;
        QJsonParseError error;
        const auto data = QJsonDocument::fromJson(profiles.toPlainText().toUtf8(), &error);
        if (error.error != QJsonParseError::NoError || !data.isArray() || data.array().size() > 30) {
            QMessageBox::warning(this, tr("Invalid Profiles"),
                                 tr("Use a JSON array of at most 30 profiles."));
            return;
        }
        for (const auto &v : data.array()) {
            const auto p = v.toObject();
            if (p.value("name").toString().trimmed().isEmpty() || p.value("program").toString().isEmpty() ||
                p.value("program").toString().size() > 4096 ||
                p.value("arguments").toString().size() > 8192) {
                QMessageBox::warning(this, tr("Invalid Profile"),
                                     tr("Every profile needs a name and executable."));
                return;
            }
        }
        QSettings().setValue("terminal/profiles", data.toVariant());
        QSettings().setValue("terminal/scrollbackLines", lines.value());
        QSettings().setValue("terminal/scrollbackMiB", memory.value());
        QSettings().setValue("terminal/bracketedPaste", paste.isChecked());
        QSettings().setValue("terminal/confirmMultilinePaste", warning.isChecked());
        QSettings().setValue("terminal/showProcess", process.isChecked());
        while (profile.count() > 7)
            profile.removeItem(profile.count() - 1);
        for (const auto &v : data.array())
            profile.addItem(v.toObject().value("name").toString(), v.toObject().toVariantMap());
#ifdef Q_OS_WIN
        for (auto *view : tabs.findChildren<QPlainTextEdit *>())
            if (auto *s = dynamic_cast<TerminalSession *>(view))
                s->updateTerminalSettings();
#endif
    }
    QString directory;

  private:
    QString forcedDirectory;
    QTimer metadata;
#ifdef Q_OS_WIN
    TerminalSession *activeSession() const {
        auto *focus = QApplication::focusWidget();
        if (auto *pane = tabs.currentWidget()) {
            for (auto *view : pane->findChildren<QPlainTextEdit *>())
                if (auto *s = dynamic_cast<TerminalSession *>(view);
                    s && (s == focus || s->isAncestorOf(focus)))
                    return s;
            const auto views = pane->findChildren<QPlainTextEdit *>();
            if (!views.isEmpty())
                return dynamic_cast<TerminalSession *>(views.last());
        }
        return nullptr;
    }
#endif
    void movePane(int target) {
        auto *source = qobject_cast<QSplitter *>(tabs.currentWidget());
        if (!source || !source->count())
            return;
        QWidget *device = QApplication::focusWidget();
        while (device && device->parentWidget() != source)
            device = device->parentWidget();
        if (!device)
            device = source->widget(source->count() - 1);
        auto *destination = target >= 0 ? qobject_cast<QSplitter *>(tabs.widget(target)) : nullptr;
        if (!destination) {
            destination = new QSplitter(Qt::Horizontal, &tabs);
            target = tabs.addTab(destination, tr("Moved Terminal"));
        }
        device->setParent(destination);
        destination->addWidget(device);
        tabs.setCurrentIndex(target);
        if (!source->count()) {
            tabs.removeTab(tabs.indexOf(source));
            source->deleteLater();
        }
    }
    QComboBox profile;
    QTabWidget tabs;
    void closePane() {
        auto *pane = static_cast<QSplitter *>(tabs.currentWidget());
        if (!pane)
            return;
        auto *focus = QApplication::focusWidget();
        for (int i = 0; i < pane->count(); ++i) {
            auto *device = pane->widget(i);
            if (device == focus || device->isAncestorOf(focus)) {
                delete device;
                break;
            }
            if (i == pane->count() - 1) {
                delete device;
                break;
            }
        }
        if (!pane->count()) {
            tabs.removeTab(tabs.indexOf(pane));
            delete pane;
        }
    }
    static void styleSession(QPlainTextEdit *session) {
        QSettings settings;
        auto colors = qApp->palette();
        const auto text = settings.value("terminal/text").value<QColor>();
        const auto background = settings.value("terminal/background").value<QColor>();
        if (text.isValid())
            colors.setColor(QPalette::Text, text);
        if (background.isValid())
            colors.setColor(QPalette::Base, background);
        session->setPalette(colors);
        session->setFont(configuredFont());
#ifdef Q_OS_WIN
        if (auto *s = dynamic_cast<TerminalSession *>(session))
            s->applyTerminalColors();
#endif
    }

    void open(bool split) {
#ifdef Q_OS_WIN
        const auto name = profile.currentText();
        QString program, arguments;
        const auto configured = profile.currentData().toMap();
        if (!configured.isEmpty()) {
            program = configured.value("program").toString();
            arguments = configured.value("arguments").toString();
        } else if (name == "Git Bash") {
            program = qEnvironmentVariable("ProgramFiles") + "/Git/bin/bash.exe";
            if (!QFileInfo::exists(program))
                program = QStandardPaths::findExecutable("bash.exe");
            arguments = "--login -i";
        } else if (name == "PowerShell" || name == "PowerShell (no profile)") {
            program = QStandardPaths::findExecutable("pwsh.exe");
            if (program.isEmpty())
                program = QStandardPaths::findExecutable("powershell.exe");
            arguments =
                name == "PowerShell" && QSettings().value("terminal/loadPowerShellProfile", false).toBool()
                    ? "-NoLogo"
                    : "-NoLogo -NoProfile";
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
            if (program.isEmpty())
                program = QStandardPaths::findExecutable("csh.exe");
            if (program.isEmpty()) {
                program = QStandardPaths::findExecutable("wsl.exe");
                arguments = "--exec csh -i";
            } else
                arguments = "-i";
        }
        auto *pane = split ? static_cast<QSplitter *>(tabs.currentWidget()) : nullptr;
        if (!pane) {
            pane = new QSplitter(Qt::Horizontal, &tabs);
            tabs.setCurrentIndex(tabs.addTab(pane, name));
        }
        const auto desiredDirectory = !forcedDirectory.isEmpty()
                                          ? forcedDirectory
                                          : configured.value("directory", directory).toString();
        auto *session = new TerminalSession(
            program, arguments, QFileInfo(desiredDirectory).isDir() ? desiredDirectory : QString(), pane);
        session->openLocation = openLocation;
        const QPointer<QSplitter> safe(pane);
        session->titleChanged = [this, safe](const QString &title) {
            if (safe && !safe->property("manualTitle").toBool())
                tabs.setTabText(tabs.indexOf(safe), title);
        };
        const auto color = QColor(configured.value("color").toString());
        if (color.isValid())
            tabs.tabBar()->setTabTextColor(tabs.indexOf(pane), color);
        styleSession(session);
        pane->addWidget(session);
        session->setFocus();
#else
        Q_UNUSED(split);
#endif
    }
};
