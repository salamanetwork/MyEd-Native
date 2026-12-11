#include "window.hpp"

#include <functional>
#include <memory>
#include <QSettings>
#include <QTextCursor>
#include <QUrl>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QSaveFile>
#include <QStatusBar>
#include <QTextDocument>
#include <QTimer>

void Window::showTerminal() {
        syncConsole();
        terminalDock->show();
        terminalDock->raise();
        terminal.activate();
    }

void Window::syncConsole() {
        console.directory = activeRoot;
        if (console.directory.isEmpty() && current() && !current()->path.isEmpty())
            console.directory = QFileInfo(current()->path).absolutePath();
        if (console.directory.isEmpty()) console.directory = QDir::homePath();
        terminal.directory = console.directory;
    }

void Window::addDocument(const QString &path, const QString &text) {
        auto *doc = new Document(path, text);
        doc->source->applyFont(codeFont());
        doc->source->setMinimapVisible(QSettings().value("editor/minimap", false).toBool());
        doc->source->workspaceCompletions = [this](const QString &language) {
            const auto found = projectSymbols.constFind(language);
            return found == projectSymbols.cend() ? QStringList() : found.value().values();
        };
        doc->source->inspectSymbol = [this, doc](Editor *editor, int position, bool jump, bool declaration) {
            if (current() != doc || doc->path.isEmpty() || serverKey(doc).isEmpty()) return;
            QTextCursor target(editor->document());
            target.setPosition(position);
            if (jump) {
                if (!outline.running() || outlineKind != serverKey(doc)) startLanguageServer();
                if (!outline.goToDefinition(target.blockNumber(), target.positionInBlock(), declaration, true))
                    statusBar()->showMessage(tr("Language server is starting. Try again when it is ready."), 5000);
            } else if (outlineKind == serverKey(doc)) {
                hoverEditor = editor;
                hoverPosition = position;
                outline.requestHover(target.blockNumber(), target.positionInBlock(), ++hoverId);
            }
        };
        doc->source->semanticCompletion = [this, doc](Editor *editor) {
            if (current() != doc || doc->path.isEmpty() || serverKey(doc).isEmpty()) return;
            if (!outline.running() || outlineKind != serverKey(doc)) startLanguageServer(false);
            if (!outline.running() || outlineKind != serverKey(doc)) return;
            const auto cursor = editor->textCursor();
            completionEditor = editor;
            completionPosition = cursor.position();
            completionGeneration = editor->completionGeneration;
            outline.requestCompletions(cursor.blockNumber(), cursor.positionInBlock(), ++completionId);
        };
        connect(doc->source, &QPlainTextEdit::textChanged, this, [this, doc] {
            if (current() != doc || !doc->source->hasFocus()) return;
            QTimer::singleShot(0, doc, [this, doc] {
                if (current() != doc) return;
                const auto cursor = doc->source->textCursor();
                const auto left = cursor.block().text().left(cursor.positionInBlock());
                if (left.endsWith('(') || left.endsWith(',')) requestSignature(false);
                else if (left.endsWith(')') || left.trimmed().isEmpty()) doc->source->hideSignature();
            });
        });
        doc->source->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(doc->source, &QWidget::customContextMenuRequested, this, [this, doc](const QPoint &position) {
            auto menu = std::unique_ptr<QMenu>(doc->source->createStandardContextMenu());
            menu->addSeparator();
            auto *undo = menu->addAction(tr("Undo edit"), doc->source, &Editor::undo);
            undo->setEnabled(doc->source->hasUndo());
            auto *redo = menu->addAction(tr("Redo edit"), doc->source, &Editor::redo);
            redo->setEnabled(doc->source->hasRedo());
            menu->addAction(tr("Find in document…"), this, [this] { showFind(); });
            menu->addAction(tr("Find next"), this, [this] { findNext(); });
            menu->addAction(tr("Go to Definition"), this, [this] { requestDefinition(); });
            menu->exec(doc->source->viewport()->mapToGlobal(position));
        });
        connect(doc->source, &QPlainTextEdit::textChanged, this, [this, doc] {
            if (current() == doc && outline.running()) refreshOutline(false);
        });
        const auto index = tabs.addTab(doc, tr("Untitled"));
        tabs.setCurrentIndex(index);
        connect(doc->source->document(), &QTextDocument::modificationChanged, this, [this, doc] { label(doc); });
        connect(doc->source, &QPlainTextEdit::cursorPositionChanged, this, [this] { updateEditorStatus(); });
        connect(doc->source, &QPlainTextEdit::selectionChanged, this, [this] { updateEditorStatus(); });
        label(doc);
        doc->source->setFocus();
    }

void Window::updateEditorStatus() {
        const auto *doc = current();
        if (!doc) { editorStatus.clear(); return; }
        const auto cursor = doc->source->textCursor();
        editorStatus.setText(tr("%1   |   Ln %2, Col %3   |   %4 selected   |   %5   |   %6   |   %7 pt")
            .arg(doc->language).arg(cursor.blockNumber() + 1).arg(cursor.positionInBlock() + 1)
             .arg(qAbs(cursor.anchor() - cursor.position()))
            .arg(doc->utf8Bom ? "UTF-8 BOM" : "UTF-8")
            .arg(doc->lineEnding == "\r\n" ? "CRLF" : doc->lineEnding == "\r" ? "CR" : "LF")
            .arg(doc->source->font().pointSize()));
    }

void Window::label(Document *doc) {
        const auto name = doc->path.isEmpty() ? tr("Untitled") : QFileInfo(doc->path).fileName();
        tabs.setTabText(tabs.indexOf(doc), name + (doc->source->document()->isModified() ? "*" : ""));
        updateTitle();
    }

void Window::updateTitle() {
        const auto name = QStringLiteral("MyEd Native %1").arg(QCoreApplication::applicationVersion());
        setWindowTitle(current() ? tabs.tabText(tabs.currentIndex()) + QStringLiteral(" — ") + name : name);
    }

void Window::openFile(const QString &path, bool report) {
        QFileInfo info(path);
        const auto canonical = info.canonicalFilePath();
        for (int i = 0; i < tabs.count(); ++i) {
            if (!canonical.isEmpty() && static_cast<Document *>(tabs.widget(i))->path == canonical) {
                tabs.setCurrentIndex(i);
                return;
            }
        }
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly) || file.size() > 8 * 1024 * 1024) {
            if (report) problem(tr("Could not read file, or it exceeds 8 MiB: %1").arg(path));
            return;
        }
        const auto bytes = file.readAll();
        QStringDecoder decode(QStringDecoder::Utf8);
        const QString text = decode(bytes);
        if (decode.hasError() || text.contains(QChar::Null)) {
            if (report) problem(tr("Only UTF-8 text files are supported by this build."));
            return;
        }
        const auto index = tabs.count() == 1 && current()->path.isEmpty()
            && current()->source->document()->isEmpty() && !current()->source->document()->isModified() ? 0 : -1;
        if (index == 0) closeTab(index);
        addDocument(canonical, text);
        current()->utf8Bom = bytes.startsWith("\xef\xbb\xbf");
        if (bytes.contains("\r\n")) current()->lineEnding = "\r\n";
        else if (bytes.contains('\r')) current()->lineEnding = "\r";
    }

bool Window::save(Document *doc, bool as) {
        auto path = doc->path;
        if (as || path.isEmpty()) path = QFileDialog::getSaveFileName(this, tr("Save File"), path);
        if (path.isEmpty()) return false;
        QSaveFile file(path);
        auto bytes = doc->source->toPlainText().toUtf8();
        if (doc->lineEnding != "\n") bytes.replace("\n", doc->lineEnding);
        if (doc->utf8Bom) bytes.prepend("\xef\xbb\xbf");
        if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
            problem(file.errorString());
            return false;
        }
        const auto previousPath = doc->path;
        doc->path = QFileInfo(path).canonicalFilePath();
        if (QFileInfo(previousPath).suffix() != QFileInfo(doc->path).suffix()) {
            doc->setLanguage(Document::detect(doc->path));
            if (!doc->canPreview()) setMode(true, false);
        }
        updateEditorStatus();
        doc->preview->document()->setBaseUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath() + '/'));
        doc->source->document()->setModified(false);
        label(doc);
        syncConsole();
        refreshOutline();
        return true;
    }

bool Window::confirm(Document *doc) {
        if (!doc->source->document()->isModified()) return true;
        const auto answer = QMessageBox::question(this, tr("Unsaved Changes"),
            tr("Save changes to %1?").arg(tabs.tabText(tabs.indexOf(doc))),
            QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
        return answer == QMessageBox::Discard || (answer == QMessageBox::Save && save(doc));
    }

void Window::closeTab(int index) {
        auto *doc = static_cast<Document *>(tabs.widget(index));
        if (!doc || !confirm(doc)) return;
        for (int i = 0; i < tabs.count(); ++i) {
            auto *panel = static_cast<Document *>(tabs.widget(i));
            if (panel == doc || panel->splitTarget() == doc) panel->closeCodeSplit();
        }
        tabs.removeTab(index);
        doc->deleteLater();
    }

void Window::setMode(bool source, bool preview) {
        auto *doc = current();
        if (!doc || (preview && !doc->canPreview())) return;
        doc->showSource(source);
        doc->preview->setVisible(preview);
        if (preview) doc->refresh();
    }

Window::~Window() {
    for (int i = 0; i < tabs.count(); ++i)
        static_cast<Document *>(tabs.widget(i))->closeCodeSplit();
}

void Window::splitWithFile() {
    auto *first = current();
    if (!first) return;
    const auto path = QFileDialog::getOpenFileName(this, tr("Open File in Split"), activeRoot);
    if (path.isEmpty()) return;
    if (first->path.isEmpty() && first->source->document()->isEmpty() &&
        !first->source->document()->isModified() && tabs.count() == 1) {
        openFile(path);
        return;
    }
    openFile(path);
    auto *second = current();
    if (!second || second->path != QFileInfo(path).canonicalFilePath()) return;
    tabs.setCurrentWidget(first);
    first->splitCode(Qt::Horizontal, second);
}
