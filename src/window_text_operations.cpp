#include "window.hpp"
#include <QMenu>
#include <QLineEdit>
#include <QFileInfo>
#include <QRegularExpression>
#include <QInputDialog>
#include <QMessageBox>
#include <QRandomGenerator>
#include <QTextBlock>
#include <QFileDialog>
#include <QSaveFile>
#include <QFile>
#include <QStringConverter>
#include <algorithm>

void Window::addTextOperations(QMenu *edit) {
    edit->addAction(tr("Complete Statement with Semicolon"), this, [this] {
        if (current()) current()->source->completeStatement();
    });
    auto *carets = edit->addMenu(tr("Multiple Cursors"));
    carets->addAction(tr("Add Cursor Above"), this, [this] { if (current()) current()->source->addCaretVertically(true); });
    carets->addAction(tr("Add Cursor Below"), this, [this] { if (current()) current()->source->addCaretVertically(false); });
    carets->addAction(tr("Select Next Occurrence"), this, [this] { if (current()) current()->source->selectNextOccurrence(); });
    carets->addAction(tr("Skip to Next Occurrence"), this, [this] { if (current()) current()->source->selectNextOccurrence(true); });
    carets->addAction(tr("Split Selection into Cursors"), this, [this] { if (current()) current()->source->splitSelectionCarets(false); });
    carets->addAction(tr("Rectangular Selection from Endpoints"), this, [this] { if (current()) current()->source->splitSelectionCarets(true); });
    auto *snippets = edit->addMenu(tr("Snippets"));
    snippets->addAction(tr("Global Snippets…"), this, [this] { snippetLibrary(false); });
    snippets->addAction(tr("Project Snippets…"), this, [this] { snippetLibrary(true); });
    auto *menu = edit->addMenu(tr("Selection Tools"));
    const auto change = [this](const std::function<QString(QString)> &operation) {
        transformSelection(operation);
    };
    for (const bool prefix : {true, false}) {
        menu->addAction(prefix ? tr("Prefix Selected Lines…") : tr("Suffix Selected Lines…"), this, [this, prefix, change] {
            bool accepted = false;
            const auto value = QInputDialog::getText(this, tr("Selected Lines"),
                prefix ? tr("Prefix") : tr("Suffix"), QLineEdit::Normal, {}, &accepted);
            if (!accepted) return;
            change([prefix, value](const QString &text) {
                auto lines = text.split('\n');
                const int count = lines.size() - int(text.endsWith('\n'));
                for (int i = 0; i < count; ++i) lines[i] = prefix ? value + lines.at(i) : lines.at(i) + value;
                return lines.join('\n');
            });
        });
    }
    for (const bool equals : {true, false}) {
        menu->addAction(equals ? tr("Align Selected Lines at =") : tr("Align Selected Lines at Separator…"),
            this, [this, change, equals] {
                bool accepted = true;
                const auto delimiter = equals ? QStringLiteral("=") : QInputDialog::getText(this,
                    tr("Align Selected Lines"), tr("Separator"), QLineEdit::Normal, {}, &accepted);
                if (!accepted || delimiter.isEmpty()) return;
                change([delimiter](const QString &text) {
                    auto lines = text.split('\n');
                    qsizetype width = 0;
                    for (const auto &line : lines) {
                        const auto position = line.indexOf(delimiter);
                        if (position >= 0) width = qMax(width, line.left(position).trimmed().size());
                    }
                    for (auto &line : lines) {
                        const auto position = line.indexOf(delimiter);
                        if (position < 0) continue;
                        const auto left = line.left(position).trimmed();
                        const auto indentation = line.left(line.indexOf(QRegularExpression("\\S")));
                        line = indentation + left + QString(qMax<qsizetype>(1, width - left.size() + 1), ' ')
                            + delimiter + line.mid(position + delimiter.size());
                    }
                    return lines.join('\n');
                });
            });
    }
    menu->addAction(tr("Number Selected Lines…"), this, [this, change] {
        bool accepted = false;
        const int start = QInputDialog::getInt(this, tr("Number Lines"), tr("Starting number"), 1,
            -1000000, 1000000, 1, &accepted);
        if (!accepted) return;
        change([start](const QString &text) {
            auto lines = text.split('\n');
            const int count = lines.size() - int(text.endsWith('\n'));
            for (int i = 0; i < count; ++i) lines[i] = QString::number(qint64(start) + i) + " " + lines.at(i);
            return lines.join('\n');
        });
    });
    for (const bool shuffle : {false, true}) {
        menu->addAction(shuffle ? tr("Shuffle Selected Lines") : tr("Reverse Selected Lines"), this, [change, shuffle] {
            change([shuffle](const QString &text) {
                auto lines = text.split('\n');
                const bool finalNewline = text.endsWith('\n');
                if (finalNewline) lines.removeLast();
                if (shuffle) {
                    for (qsizetype i = lines.size(); i > 1; --i)
                        lines.swapItemsAt(i - 1, QRandomGenerator::global()->bounded(int(i)));
                } else std::reverse(lines.begin(), lines.end());
                return lines.join('\n') + (finalNewline ? "\n" : "");
            });
        });
    }
    menu->addAction(tr("Collapse Repeated Blank Lines"), this, [change] {
        change([](const QString &text) {
            QStringList result;
            bool blank = false;
            for (const auto &line : text.split('\n')) {
                const bool next = line.trimmed().isEmpty();
                if (!blank || !next) result.append(line);
                blank = next;
            }
            return result.join('\n');
        });
    });
    menu->addAction(tr("Convert Selected Tabs to Spaces…"), this, [this, change] {
        bool accepted = false;
        const int width = QInputDialog::getInt(this, tr("Tab Width"), tr("Columns"), 4, 1, 16, 1, &accepted);
        if (!accepted) return;
        change([width](const QString &text) {
            QString result;
            int column = 0;
            for (const auto character : text) {
                if (character == '\t') {
                    const int spaces = width - column % width;
                    result += QString(spaces, ' ');
                    column += spaces;
                } else {
                    result += character;
                    column = character == '\n' ? 0 : column + 1;
                }
            }
            return result;
        });
    });
    auto *surround = menu->addMenu(tr("Surround Selection"));
    for (const auto &pair : QStringList{"()", "[]", "{}", "\"\"", "''", "``"}) {
        surround->addAction(pair, this, [change, pair] {
            change([pair](const QString &text) { return pair.left(1) + text + pair.right(1); });
        });
    }
    menu->addAction(tr("Swap Quote Style"), this, [change] {
        change([](const QString &text) {
            if (text.size() < 2 || (text.front() != '\'' && text.front() != '"') || text.back() != text.front()) return text;
            const QChar old = text.front();
            const QChar next = old == '\'' ? '"' : '\'';
            QString result(next);
            for (qsizetype i = 1; i < text.size() - 1; ++i) {
                const auto character = text.at(i);
                if (character == '\\' && i + 1 < text.size() - 1) {
                    const auto escaped = text.at(++i);
                    if (escaped == old) result += escaped;
                    else { result += '\\'; result += escaped; }
                } else {
                    if (character == next) result += '\\';
                    result += character;
                }
            }
            return result + next;
        });
    });
    menu->addAction(tr("Convert Line Endings in Selected Files…"), this, [this] {
        const auto paths = QFileDialog::getOpenFileNames(this, tr("Choose Text Files"), activeRoot);
        if (paths.isEmpty()) return;
        bool accepted = false;
        const auto ending = QInputDialog::getItem(this, tr("Line Endings"), tr("New line ending"),
            {"LF", "CRLF", "CR"}, 0, false, &accepted);
        if (!accepted) return;
        if (QMessageBox::question(this, tr("Convert Line Endings"),
                tr("Convert %1 files? Open files will be updated in their editors.").arg(paths.size()))
            != QMessageBox::Yes) return;
        const QByteArray separator = ending == "CRLF" ? "\r\n" : ending == "CR" ? "\r" : "\n";
        int changed = 0, skipped = 0;
        for (const auto &path : paths) {
            const auto canonical = QFileInfo(path).canonicalFilePath();
            Document *opened = nullptr;
            for (int i = 0; i < tabs.count(); ++i) {
                auto *doc = static_cast<Document *>(tabs.widget(i));
                if (doc->path == canonical) { opened = doc; break; }
            }
            if (opened) {
                if (opened->source->isReadOnly()) { ++skipped; continue; }
                opened->lineEnding = separator;
                label(opened);
                checkpoint(opened);
                ++changed;
                continue;
            }
            QFile input(path);
            if (!input.open(QIODevice::ReadOnly) || input.size() > 8 * 1024 * 1024) { ++skipped; continue; }
            const auto original = input.readAll();
            input.close();
            QStringDecoder decoder(QStringDecoder::Utf8);
            const QString text = decoder(original);
            if (decoder.hasError() || text.contains(QChar::Null)) { ++skipped; continue; }
            auto converted = original;
            converted.replace("\r\n", "\n");
            converted.replace("\r", "\n");
            converted.replace("\n", separator);
            if (converted == original) continue;
            QSaveFile output(path);
            if (!output.open(QIODevice::WriteOnly) || output.write(converted) != converted.size() || !output.commit())
                ++skipped;
            else ++changed;
        }
        QMessageBox::information(this, tr("Line Endings"), tr("%1 files updated; %2 skipped.").arg(changed).arg(skipped));
    });
    menu->addAction(tr("Move Selection to New File…"), this, [this] {
        if (!current()) return;
        const QPointer<Document> original = current()->focusedDocument();
        auto *editor = original->source;
        auto cursor = editor->textCursor();
        if (!cursor.hasSelection() || editor->isReadOnly()) return;
        const auto snapshot = editor->toPlainText();
        QString text = cursor.selectedText();
        text.replace(QChar::ParagraphSeparator, '\n');
        const auto path = QFileDialog::getSaveFileName(this, tr("Move Selection to New File"));
        if (path.isEmpty() || !original || original->source->toPlainText() != snapshot) return;
        const auto canonical = QFileInfo(path).canonicalFilePath();
        for (int i = 0; i < tabs.count(); ++i)
            if (!canonical.isEmpty() && static_cast<Document *>(tabs.widget(i))->path == canonical) {
                problem(tr("Choose a destination that is not already open."));
                return;
            }
        QSaveFile file(path);
        const auto bytes = text.toUtf8();
        if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
            problem(file.errorString());
            return;
        }
        cursor.removeSelectedText();
        openFile(path);
    });
}
