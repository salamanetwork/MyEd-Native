#pragma once
#ifdef small
#pragma push_macro("small")
#undef small
#define MYED_POP_SMALL
#endif
#include <vterm.h>
#ifdef MYED_POP_SMALL
#pragma pop_macro("small")
#undef MYED_POP_SMALL
#endif
#include <QColor>
#include <QList>
#include <QString>
#include <QTextCharFormat>
#include <QVector>
#include <cstring>
#include <deque>
#include <functional>
class VtScreen {
  public:
    struct Span {
        int start, length;
        QTextCharFormat format;
    };
    struct Line {
        QString text;
        QList<Span> spans;
    };
    VtScreen(int rows = 32, int columns = 120) : rowCount(rows), columnCount(columns) {
        terminal = vterm_new(rows, columns);
        vterm_set_utf8(terminal, 1);
        screen = vterm_obtain_screen(terminal);
        state = vterm_obtain_state(terminal);
        callbacks.damage = [](VTermRect, void *u) {
            static_cast<VtScreen *>(u)->dirty = true;
            return 1;
        };
        callbacks.movecursor = [](VTermPos p, VTermPos, int visible, void *u) {
            auto *s = static_cast<VtScreen *>(u);
            s->cursor = p;
            s->cursorVisible = visible;
            s->dirty = true;
            return 1;
        };
        callbacks.settermprop = [](VTermProp prop, VTermValue *v, void *u) {
            auto *s = static_cast<VtScreen *>(u);
            if (prop == VTERM_PROP_ALTSCREEN)
                s->alternate = v->boolean;
            if (prop == VTERM_PROP_CURSORVISIBLE)
                s->cursorVisible = v->boolean;
            if (prop == VTERM_PROP_CURSORBLINK)
                s->cursorBlinks = v->boolean;
            if (prop == VTERM_PROP_MOUSE)
                s->mouseMode = v->number;
            if (prop == VTERM_PROP_REVERSE)
                s->reverseScreen = v->boolean;
            if (prop == VTERM_PROP_TITLE) {
                if (v->string.initial)
                    s->titleBytes.clear();
                s->titleBytes.append(v->string.str, qsizetype(v->string.len));
                if (s->titleBytes.size() > 4096)
                    s->titleBytes = s->titleBytes.left(4096);
                if (v->string.final) {
                    s->title = QString::fromUtf8(s->titleBytes).left(256);
                    if (s->titleChanged)
                        s->titleChanged(s->title);
                }
            }
            s->dirty = true;
            return 1;
        };
        callbacks.sb_pushline = [](int columns, const VTermScreenCell *cells, void *u) {
            auto *s = static_cast<VtScreen *>(u);
            QVector<VTermScreenCell> line(columns);
            std::memcpy(line.data(), cells, columns * sizeof(*cells));
            s->history.push_back(std::move(line));
            s->historyBytes += columns * sizeof(*cells);
            s->trim();
            return 1;
        };
        callbacks.sb_popline = [](int columns, VTermScreenCell *cells, void *u) {
            auto *s = static_cast<VtScreen *>(u);
            if (s->history.empty())
                return 0;
            const auto &line = s->history.back();
            std::memset(cells, 0, columns * sizeof(*cells));
            std::memcpy(cells, line.data(), qMin(columns, int(line.size())) * sizeof(*cells));
            s->historyBytes -= line.size() * sizeof(*cells);
            s->history.pop_back();
            return 1;
        };
        callbacks.sb_clear = [](void *u) {
            static_cast<VtScreen *>(u)->clearHistory();
            return 1;
        };
        vterm_screen_set_callbacks(screen, &callbacks, this);
        vterm_screen_enable_altscreen(screen, 1);
        vterm_screen_set_damage_merge(screen, VTERM_DAMAGE_SCROLL);
        vterm_output_set_callback(
            terminal,
            [](const char *bytes, size_t count, void *u) {
                auto *s = static_cast<VtScreen *>(u);
                if (s->write)
                    s->write(QByteArray(bytes, count));
            },
            this);
        vterm_screen_reset(screen, 1);
    }
    ~VtScreen() {
        vterm_free(terminal);
    }
    VtScreen(const VtScreen &) = delete;
    VtScreen &operator=(const VtScreen &) = delete;
    void feed(const QByteArray &bytes) {
        vterm_input_write(terminal, bytes.constData(), bytes.size());
        vterm_screen_flush_damage(screen);
        vterm_state_get_cursorpos(state, &cursor);
        dirty = true;
    }
    void resize(int rows, int columns) {
        rows = qBound(2, rows, 200);
        columns = qBound(10, columns, 400);
        if (rows == rowCount && columns == columnCount)
            return;
        rowCount = rows;
        columnCount = columns;
        vterm_set_size(terminal, rows, columns);
        vterm_screen_flush_damage(screen);
        dirty = true;
    }
    void setColors(const QColor &fg, const QColor &bg) {
        VTermColor f, b;
        vterm_color_rgb(&f, fg.red(), fg.green(), fg.blue());
        vterm_color_rgb(&b, bg.red(), bg.green(), bg.blue());
        vterm_screen_set_default_colors(screen, &f, &b);
        dirty = true;
    }
    void setLimits(int lines, qint64 bytes) {
        historyLimit = qBound(0, lines, 100000);
        memoryLimit = qBound(qint64(1024 * 1024), bytes, qint64(256 * 1024 * 1024));
        trim();
    }
    void clearHistory() {
        history.clear();
        historyBytes = 0;
        dirty = true;
    }
    void clearScreen(bool keepHistory) {
        if (!keepHistory)
            clearHistory();
        feed("\x1b[2J\x1b[H");
    }
    void key(VTermKey key, VTermModifier modifiers) {
        vterm_keyboard_key(terminal, key, modifiers);
    }
    void character(uint32_t c, VTermModifier modifiers) {
        vterm_keyboard_unichar(terminal, c, modifiers);
    }
    void paste(const QByteArray &bytes, bool bracketed) {
        if (bracketed)
            vterm_keyboard_start_paste(terminal);
        if (write)
            write(bytes);
        if (bracketed)
            vterm_keyboard_end_paste(terminal);
    }
    void mouse(int row, int col, int button, bool pressed, VTermModifier modifiers) {
        vterm_mouse_move(terminal, row, col, modifiers);
        if (button)
            vterm_mouse_button(terminal, button, pressed, modifiers);
    }
    QList<Line> frame() {
        QList<Line> lines;
        if (!alternate)
            for (const auto &h : history)
                lines.append(convert(h));
        for (int row = 0; row < rowCount; ++row) {
            QVector<VTermScreenCell> cells(columnCount);
            for (int col = 0; col < columnCount; ++col)
                vterm_screen_get_cell(screen, {row, col}, &cells[col]);
            lines.append(convert(cells));
        }
        if (!alternate)
            while (lines.size() > int(history.size()) + cursor.row + 1 &&
                   lines.last().text.trimmed().isEmpty())
                lines.removeLast();
        dirty = false;
        return lines;
    }
    int cursorLine() const {
        return (alternate ? 0 : int(history.size())) + cursor.row;
    }
    int cursorOffset() const {
        QVector<VTermScreenCell> cells(qMax(0, cursor.col));
        for (int col = 0; col < cursor.col; ++col)
            vterm_screen_get_cell(screen, {cursor.row, col}, &cells[col]);
        return const_cast<VtScreen *>(this)->convert(cells).text.size();
    }
    int rows() const {
        return rowCount;
    }
    int columns() const {
        return columnCount;
    }
    bool dirty = true, cursorVisible = true, cursorBlinks = true, alternate = false;
    int mouseMode = 0;
    QString title;
    std::function<void(const QByteArray &)> write;
    std::function<void(const QString &)> titleChanged;

  private:
    QByteArray titleBytes;
    bool reverseScreen = false;
    VTerm *terminal;
    VTermScreen *screen;
    VTermState *state;
    VTermScreenCallbacks callbacks{};
    VTermPos cursor{};
    int rowCount, columnCount, historyLimit = 2500;
    qint64 historyBytes = 0, memoryLimit = 32 * 1024 * 1024;
    std::deque<QVector<VTermScreenCell>> history;
    void trim() {
        while (!history.empty() && (history.size() > size_t(historyLimit) || historyBytes > memoryLimit)) {
            historyBytes -= history.front().size() * sizeof(VTermScreenCell);
            history.pop_front();
        }
    }
    Line convert(const QVector<VTermScreenCell> &cells) {
        Line line;
        for (const auto &cell : cells) {
            if (cell.chars[0] == uint32_t(-1) || cell.width == 0)
                continue;
            QString text;
            if (!cell.chars[0])
                text = ' ';
            else {
                char32_t chars[VTERM_MAX_CHARS_PER_CELL];
                int size = 0;
                while (size < VTERM_MAX_CHARS_PER_CELL && cell.chars[size]) {
                    chars[size] = cell.chars[size];
                    ++size;
                }
                text = QString::fromUcs4(chars, size);
            }
            auto fg = cell.fg, bg = cell.bg;
            vterm_screen_convert_color_to_rgb(screen, &fg);
            vterm_screen_convert_color_to_rgb(screen, &bg);
            QColor foreground(fg.rgb.red, fg.rgb.green, fg.rgb.blue),
                background(bg.rgb.red, bg.rgb.green, bg.rgb.blue);
            if (bool(cell.attrs.reverse) != reverseScreen)
                std::swap(foreground, background);
            if (cell.attrs.conceal)
                foreground = background;
            QTextCharFormat format;
            format.setForeground(foreground);
            format.setBackground(background);
            format.setFontWeight(cell.attrs.bold ? QFont::Bold : QFont::Normal);
            format.setFontItalic(cell.attrs.italic);
            format.setFontUnderline(cell.attrs.underline);
            format.setFontStrikeOut(cell.attrs.strike);
            const int start = line.text.size();
            line.text += text;
            if (!line.spans.isEmpty() && line.spans.last().format == format)
                line.spans.last().length += text.size();
            else
                line.spans.append({start, int(text.size()), format});
        }
        return line;
    }
};
