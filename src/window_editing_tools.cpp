#include "window.hpp"
#include "text_operations.hpp"
#include <QAction>
#include <QClipboard>
#include <QDesktopServices>
#include <QFileInfo>
#include <QMenu>
#include <QMessageBox>
#include <QRegularExpression>
#include <QTextBlock>
#include <QTextCursor>
#include <QUrl>
#include <algorithm>

void Window::addEditingTools(QMenu *file, QMenu *edit, QMenu *view) {
    file->addAction(tr("Copy Relative File Path"), this, [this] {
        if (!current() || current()->path.isEmpty()) return;
        QApplication::clipboard()->setText(activeRoot.isEmpty() ? current()->path
            : QDir(activeRoot).relativeFilePath(current()->path));
    });
    file->addAction(tr("Open Containing Folder"), this, [this] {
        if (current() && !current()->path.isEmpty())
            QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(current()->path).absolutePath()));
    });
    auto *lines = edit->addMenu(tr("Line Operations"));
    lines->addAction(tr("Delete Current Line"), this, [this] {
        if (!current()) return;
        auto *editor = current()->focusedEditor();
        if (editor->isReadOnly()) return;
        auto cursor = editor->textCursor();
        cursor.beginEditBlock();
        cursor.movePosition(QTextCursor::StartOfBlock);
        if (!cursor.movePosition(QTextCursor::NextBlock, QTextCursor::KeepAnchor)) {
            cursor.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
            if (cursor.blockNumber() > 0) {
                const int end = cursor.position();
                cursor.setPosition(cursor.block().position() - 1);
                cursor.setPosition(end, QTextCursor::KeepAnchor);
            }
        }
        cursor.removeSelectedText();
        cursor.endEditBlock();
        editor->setTextCursor(cursor);
    });
    lines->addAction(tr("Duplicate Line or Selection"), this, [this] {
        if (!current()) return;
        auto *editor = current()->focusedEditor();
        if (editor->isReadOnly()) return;
        auto cursor = editor->textCursor();
        cursor.beginEditBlock();
        if (cursor.hasSelection()) {
            auto text = cursor.selectedText();
            text.replace(QChar::ParagraphSeparator, '\n');
            cursor.setPosition(cursor.selectionEnd());
            cursor.insertText(text);
        } else {
            const auto text = cursor.block().text();
            cursor.movePosition(QTextCursor::EndOfBlock);
            cursor.insertText("\n" + text);
        }
        cursor.endEditBlock();
        editor->setTextCursor(cursor);
    });
    for (const auto &[label, direction] : QList<QPair<QString, int>>{
        {tr("Move Lines Up"), -1}, {tr("Move Lines Down"), 1}}) {
        lines->addAction(label, this, [this, direction] {
            if (!current()) return;
            auto *editor = current()->focusedEditor();
            if (editor->isReadOnly()) return;
            auto cursor = editor->textCursor();
            auto first = editor->document()->findBlock(cursor.selectionStart());
            auto last = editor->document()->findBlock(cursor.selectionEnd());
            if (cursor.hasSelection() && cursor.selectionEnd() == last.position()) last = last.previous();
            auto neighbor = direction < 0 ? first.previous() : last.next();
            if (!neighbor.isValid()) return;
            const int start = direction < 0 ? neighbor.position() : first.position();
            const auto endBlock = direction < 0 ? last : neighbor;
            const int end = endBlock.position() + endBlock.length() - 1;
            QStringList selected;
            for (auto block = first; block.isValid(); block = block.next()) {
                selected.append(block.text());
                if (block == last) break;
            }
            const auto neighborText = neighbor.text();
            const auto moved = selected.join('\n');
            const auto replacement = direction < 0 ? moved + "\n" + neighborText : neighborText + "\n" + moved;
            cursor.beginEditBlock();
            cursor.setPosition(start);
            cursor.setPosition(end, QTextCursor::KeepAnchor);
            cursor.insertText(replacement);
            cursor.endEditBlock();
            const int movedStart = direction < 0 ? start : start + neighborText.size() + 1;
            cursor.setPosition(movedStart);
            cursor.setPosition(movedStart + moved.size(), QTextCursor::KeepAnchor);
            editor->setTextCursor(cursor);
        });
    }
    auto *sort = lines->addMenu(tr("Sort Selected Lines"));
    for (const bool descending : {false, true}) {
        for (const bool insensitive : {false, true}) {
            const auto title = descending
                ? (insensitive ? tr("Descending, Ignore Case") : tr("Descending"))
                : (insensitive ? tr("Ascending, Ignore Case") : tr("Ascending"));
            sort->addAction(title, this, [this, descending, insensitive] {
                transformSelection([=](const QString &text) {
                    return TextOperations::sortLines(text, false, descending,
                        insensitive ? Qt::CaseInsensitive : Qt::CaseSensitive);
                });
            });
        }
    }
    sort->addAction(tr("Ascending and Remove Duplicates"), this, [this] {
        transformSelection([](const QString &text) { return TextOperations::sortLines(text, true); });
    });
    lines->addAction(tr("Remove Duplicate Selected Lines"), this, [this] {
        transformSelection([](QString text) {
            auto lines = text.split('\n');
            lines.removeDuplicates();
            return lines.join('\n');
        });
    });
    edit->addAction(tr("Text Statistics"), this, [this] {
        if (!current()) return;
        auto cursor = current()->focusedEditor()->textCursor();
        QString text = cursor.hasSelection() ? cursor.selectedText() : current()->focusedEditor()->toPlainText();
        text.replace(QChar::ParagraphSeparator, '\n');
        const auto words = text.split(QRegularExpression("\\s+"), Qt::SkipEmptyParts);
        QMessageBox::information(this, tr("Text Statistics"), tr("%1 UTF-16 characters\n%2 words\n%3 lines")
            .arg(text.size()).arg(words.size()).arg(text.isEmpty() ? 0 : text.count('\n') + 1));
    });
    for (const auto &[label, direction] : QList<QPair<QString, Qt::LayoutDirection>>{
        {tr("Text Direction Left to Right"), Qt::LeftToRight}, {tr("Text Direction Right to Left"), Qt::RightToLeft}}) {
        view->addAction(label, this, [this, direction] {
            if (current()) current()->focusedDocument()->source->setDirection(direction);
        });
    }
}
