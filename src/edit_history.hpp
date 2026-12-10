#pragma once

#include <QTextCursor>
#include <QTextDocument>
#include <QList>
#include <QString>

class EditHistory {
public:
    explicit EditHistory(QTextDocument *document) : document(document), snapshot(document->toRawText()) {
        document->setUndoRedoEnabled(false);
        connection = QObject::connect(document, &QTextDocument::contentsChange, document,
            [this](int position, int removed, int added) {
                const auto oldSize = snapshot.size();
                if (position > oldSize) return;
                QTextCursor cursor(this->document);
                const auto last = qMax(0, this->document->characterCount() - 1);
                cursor.setPosition(qMin(position, last));
                cursor.setPosition(qMin(position + added, last), QTextCursor::KeepAnchor);
                const auto inserted = cursor.selectedText();
                const auto erased = snapshot.mid(position, removed);
                if (erased == inserted) return;
                snapshot.replace(position, removed, inserted);
                if (replaying) return;
                redoSteps.clear();
                undoSteps.append(Change{position, erased, inserted});
                trim();
            });
    }

    ~EditHistory() { QObject::disconnect(connection); }

    void setLimit(int value) { limit = qBound(1, value, 10000); trim(); }
    bool canUndo() const { return !undoSteps.isEmpty(); }
    bool canRedo() const { return !redoSteps.isEmpty(); }

    QTextCursor apply(bool redo) {
        auto &from = redo ? redoSteps : undoSteps;
        auto &to = redo ? undoSteps : redoSteps;
        if (from.isEmpty()) return {};
        const auto change = from.takeLast();
        QTextCursor cursor(document);
        cursor.setPosition(change.position);
        cursor.setPosition(change.position + (redo ? change.before.size() : change.after.size()), QTextCursor::KeepAnchor);
        replaying = true;
        cursor.insertText(redo ? change.after : change.before);
        replaying = false;
        to.append(change);
        return cursor;
    }

private:
    struct Change { int position; QString before, after; };
    QTextDocument *document;
    QString snapshot;
    QList<Change> undoSteps, redoSteps;
    QMetaObject::Connection connection;
    int limit = 20;
    bool replaying = false;

    void trim() {
        if (undoSteps.size() > limit) undoSteps.remove(0, undoSteps.size() - limit);
        if (redoSteps.size() > limit) redoSteps.remove(0, redoSteps.size() - limit);
    }
};
