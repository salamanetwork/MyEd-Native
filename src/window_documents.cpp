#include "window.hpp"
#include "stability.hpp"
#include "index_process.hpp"
#include "project_preferences.hpp"
#include "recovery_store.hpp"

#include <QDialog>
#include <QListWidget>
#include <QDropEvent>
#include <QTabBar>
#include <QMouseEvent>
#include <QDragEnterEvent>
#include <QMimeData>
#include <QCryptographicHash>
#include <QLabel>
#include <QVBoxLayout>
#include <QDialogButtonBox>
#include <QInputDialog>
#include <QPushButton>
#include <QStandardPaths>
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
        if (terminalDock->isVisible()) { terminalDock->hide(); return; }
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
        console.environment = ProjectPreferences::environment(activeRoot);
        configureTaskLogDirectory();
    }

void Window::addDocument(const QString &path, const QString &text) {
        auto *doc = new Document(path, text);
        doc->setSynchronizedScrolling(QSettings().value("editor/syncScroll", false).toBool());
        doc->resolvePeer = [this](const QString &path) -> Document * {
            for (int i = 0; i < tabs.count(); ++i) if (auto *peer = static_cast<Document *>(tabs.widget(i)); peer->path == path) return peer;
            return nullptr;
        };
        const auto watchDrops = [this](QPlainTextEdit *editor) {
            editor->viewport()->setAcceptDrops(true);
            editor->viewport()->installEventFilter(this);
        };
        watchDrops(doc->source);
        doc->configureSplit = [watchDrops](QPlainTextEdit *editor) {
            editor->viewport()->setProperty("myedSplitDrop", true);
            watchDrops(editor);
        };
        connect(&doc->previewRefresh, &QTimer::timeout, this, [this, doc] { if (current() == doc) refreshMarkdownContents(); });
        doc->recoveryTimer.setSingleShot(true);
        doc->recoveryTimer.setInterval(qBound(1, QSettings().value("recovery/debounceSeconds", 2).toInt(), 60) * 1000);
        connect(&doc->recoveryTimer, &QTimer::timeout, doc, [this, doc] { checkpoint(doc); });
        connect(doc->source->document(), &QTextDocument::contentsChanged, doc, [doc] {
            if (!doc->recoveryTimer.isActive()) doc->recoveryTimer.start();
        });
        doc->source->applyFont(codeFont());
        doc->source->refreshSyntax();
        applyLanguageAppearance(doc);
        if (activeTabGroup != "*") {
            doc->setProperty("tabGroup", activeTabGroup);
            doc->setProperty("tabGroupColor", QSettings().value("tabs/groups").toMap().value(activeTabGroup));
        }
        doc->source->setMinimapVisible(QSettings().value("editor/minimap", false).toBool());
        doc->source->workspaceCompletions = [this](const QString &language) {
            const auto found = projectSymbols.constFind(language);
            return found == projectSymbols.cend() ? QStringList() : found.value().values();
        };
        doc->source->snippetSuggestions = [this, doc](Editor *editor) {
            QMap<QString, QString> result;
            const auto cursor = editor->textCursor();
            const auto left = cursor.block().text().left(cursor.positionInBlock() - editor->completionPrefix().size());
            // Avoid member access, strings on the current line, and comment lines.
            if (left.endsWith('.') || left.endsWith("->") || left.endsWith("::") ||
                left.trimmed().startsWith("//") || left.trimmed().startsWith('#') ||
                left.count('"') % 2 || left.count('\'') % 2) return result;
            QSettings settings;
            QStringList keys{"snippets/global"};
            if (!activeRoot.isEmpty()) keys.append(QStringLiteral("snippets/projects/%1")
                .arg(QString::fromLatin1(activeRoot.toUtf8().toHex())));
            for (const auto &key : keys) {
                const auto entries = settings.value(key).toMap();
                const auto scopes = settings.value(key + "/languages").toMap();
                for (auto entry = entries.cbegin(); entry != entries.cend(); ++entry) {
                    const auto language = scopes.value(entry.key()).toString();
                    if (language.isEmpty() || language == doc->language) {
                        auto body = entry.value().toString();
                        body.replace("${FILE_NAME}", QFileInfo(doc->path).fileName());
                        body.replace("${DATE}", QDate::currentDate().toString(Qt::ISODate));
                        result.insert(entry.key(), body);
                    }
                }
            }
            return result;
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
            if (current() != doc || doc->path.isEmpty() || serverKey(doc).isEmpty() || !completionOption("server", doc->language, true).toBool()) return;
            if (!outline.running() || outlineKind != serverKey(doc)) startLanguageServer(false);
            if (!outline.running() || outlineKind != serverKey(doc)) return;
            const auto cursor = editor->textCursor();
            completionEditor = editor;
            completionPosition = cursor.position();
            completionGeneration = editor->completionGeneration;
            outline.requestCompletions(cursor.blockNumber(), cursor.positionInBlock(), ++completionId);
        };
        connect(doc->source, &QPlainTextEdit::textChanged, this, [this] { propertiesTimer.start(); });
        connect(doc->source->document(), &QTextDocument::modificationChanged, this, [this,doc] { if(current()==doc && propertiesKind=="File")showProperties(doc->path,"File"); });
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
            if (current() == doc && markdownContentsDock && markdownContentsDock->isVisible() && !doc->previewRefresh.isActive()) doc->previewRefresh.start();
        });
        const auto index = tabs.addTab(doc, tr("Untitled"));
        tabs.setCurrentIndex(index);
        connect(doc->source->document(), &QTextDocument::contentsChanged, this, [this, doc] {
            if (doc->lastDirty != doc->isDirty()) label(doc);
        });
        connect(doc->source, &QPlainTextEdit::cursorPositionChanged, this, [this] { updateEditorStatus(); });
        connect(doc->source, &QPlainTextEdit::selectionChanged, this, [this] { updateEditorStatus(); });
        label(doc);
        registerDebugDocument(doc);
        doc->source->coverage=coverageData.value(doc->path);
        applyProjectEditorSettings(doc);
        const auto foldKey = "editor/folds/" + QString::fromUtf8(doc->path.toUtf8().toHex());
        const auto foldState = QSettings().value(foldKey).toMap();
        if (!doc->path.isEmpty() && QSettings().value("insight/rememberFolds", true).toBool() &&
            foldState.value("hash").toByteArray() == QCryptographicHash::hash(text.toUtf8(), QCryptographicHash::Sha256))
            doc->source->restoreFoldedState(foldState.value("lines").toList());
        connect(doc->source, &QPlainTextEdit::cursorPositionChanged, this, [this] { updateInsight(); });
        connect(doc->source, &QPlainTextEdit::textChanged, this, [this, doc] { doc->source->setInlayLabels({}); hintFingerprint.clear(); });
        updateInsight();
        doc->source->setFocus();
        applyTabGroup(activeTabGroup);
    }

bool Window::eventFilter(QObject *watched, QEvent *event) {
    if (watched == tabs.tabBar()) {
        if (event->type() == QEvent::MouseButtonPress) {
            const auto *mouse = static_cast<QMouseEvent *>(event);
            if (mouse->button() == Qt::LeftButton) {
                draggedTab = static_cast<Document *>(tabs.widget(tabs.tabBar()->tabAt(mouse->position().toPoint())));
                tabDragOrigin = mouse->globalPosition().toPoint();
            }
        } else if (event->type() == QEvent::MouseButtonRelease && draggedTab) {
            const auto *mouse = static_cast<QMouseEvent *>(event);
            const auto point = mouse->globalPosition().toPoint();
            const auto doc = draggedTab; draggedTab.clear();
            if ((point - tabDragOrigin).manhattanLength() > QApplication::startDragDistance() && !frameGeometry().contains(point)) {
                QPointer<Window> destination;
                for (auto window : windowRegistry()) if (window && window != this && window->isVisible() && window->frameGeometry().contains(point)) destination = window;
                QTimer::singleShot(0, this, [this, doc, destination] { if (doc) transferTab(doc, destination); });
            }
        }
    }

    if (watched == tabs.tabBar() && event->type() == QEvent::MouseButtonDblClick) {
        const auto *mouse = static_cast<QMouseEvent *>(event);
        if (mouse->button() == Qt::LeftButton && tabs.tabBar()->tabAt(mouse->position().toPoint()) < 0) {
            addDocument({}, {});
            return true;
        }
    }
    if (event->type() != QEvent::DragEnter && event->type() != QEvent::DragMove &&
        event->type() != QEvent::Drop) return QMainWindow::eventFilter(watched, event);
    auto *drop = static_cast<QDropEvent *>(event);
    if (!drop->mimeData()->hasUrls()) return QMainWindow::eventFilter(watched, event);
    QStringList paths;
    for (const auto &url : drop->mimeData()->urls()) {
        if (!url.isLocalFile() || paths.size() >= 50) continue;
        const QFileInfo file(url.toLocalFile());
        if (file.isFile()) paths.append(file.canonicalFilePath());
    }
    if (paths.isEmpty()) return QMainWindow::eventFilter(watched, event);
    drop->setDropAction(Qt::CopyAction);
    drop->accept();
    if (event->type() != QEvent::Drop) return true;
    const bool secondary = watched->property("myedSplitDrop").toBool();
    const QPointer<Document> original = current();
    const auto orientation = original && original->codeSplitState().value("orientation").toInt() == Qt::Vertical
        ? Qt::Vertical : Qt::Horizontal;
    // Defer edits so replacing a split cannot destroy the widget processing the drop.
    QTimer::singleShot(0, this, [this, paths, secondary, original, orientation] {
        for (const auto &path : paths) openFile(path);
        if (!secondary || !original || paths.size() != 1 || !current() || current()->path != paths.first()) return;
        auto *target = current();
        tabs.setCurrentWidget(original.data());
        original->splitCode(orientation, target);
    });
    return true;
}

void Window::updateEditorStatus() {
        const auto *doc = current();
        if (!doc) { editorStatus.clear(); return; }
        const auto cursor = doc->source->textCursor();
        editorStatus.setText(tr("%1   |   Ln %2, Col %3   |   %4 selected   |   %5   |   %6   |   %7 pt")
            .arg(doc->language+(doc->source->property("largeFileMode").toBool()?tr(" [Large File Mode]"):QString())).arg(cursor.blockNumber() + 1).arg(cursor.positionInBlock() + 1)
             .arg(qAbs(cursor.anchor() - cursor.position()))
            .arg(doc->encodingName + (doc->utf8Bom ? " BOM" : ""))
            .arg(doc->lineEnding == "\r\n" ? "CRLF" : doc->lineEnding == "\r" ? "CR" : "LF")
            .arg(doc->source->font().pointSize()));
    }

void Window::label(Document *doc) {
        const bool dirty = doc->isDirty();
        if (dirty != doc->lastDirty) {
            doc->lastDirty = dirty;
            doc->record(dirty ? tr("Unsaved changes") : tr("Matches saved content"));
            if (!dirty && !doc->recoveryPath.isEmpty()) QFile::remove(doc->recoveryPath);
        }
        const auto name = doc->path.isEmpty() ? (doc->property("scratch").toBool() ? tr("Scratch") : tr("Untitled")) : QFileInfo(doc->path).fileName();
        tabs.setTabText(tabs.indexOf(doc), (doc->property("myedPinnedTab").toBool() ? QStringLiteral("◆ ") : QString())
            + name + (doc->isDirty() ? "*" : ""));
        tabs.setTabIcon(tabs.indexOf(doc), myEdFileIcon(doc->path));
        const auto groupColor = doc->property("tabGroupColor").value<QColor>();
        tabs.tabBar()->setTabTextColor(tabs.indexOf(doc), groupColor.isValid() ? groupColor : palette().color(QPalette::Text));
        updateTitle();
    }

void Window::updateTitle() {
        const auto name = QStringLiteral("MyEd Native %1").arg(QCoreApplication::applicationVersion())+(Stability::safeMode()?tr(" [Diagnostic Mode]"):QString());
        setWindowTitle(current() ? tabs.tabText(tabs.currentIndex()) + QStringLiteral(" — ") + name : name);
        if(catalogReady)commandStateTimer.start();
    }

void Window::openFile(const QString &path, bool report) {
        QElapsedTimer timing;timing.start();
        QFileInfo info(path);
        const auto canonical = info.canonicalFilePath();
        for (int i = 0; i < tabs.count(); ++i) {
            if (!canonical.isEmpty() && static_cast<Document *>(tabs.widget(i))->path == canonical) {
                tabs.setCurrentIndex(i);
                Stability::metric("open-cached",timing.elapsed(),QFileInfo(path).suffix());
                return;
            }
        }
        const auto fileIdentity = RecoveryStore::identity(path);
        for (int i = 0; i < tabs.count(); ++i) if (!fileIdentity.isEmpty() && fileIdentity == RecoveryStore::identity(static_cast<Document *>(tabs.widget(i))->path)) { tabs.setCurrentIndex(i); return; }
        if (QSettings().value("recovery/warnOtherWindow", true).toBool()) for (const auto &window : windowRegistry()) if (window && window != this) for (int i = 0; i < window->tabs.count(); ++i) {
            auto *peer = static_cast<Document *>(window->tabs.widget(i)); if (!peer->path.isEmpty() && !fileIdentity.isEmpty() && RecoveryStore::identity(peer->path) == fileIdentity) {
                QMessageBox box(QMessageBox::Question, tr("File Already Open"), tr("This file is open in another MyEd window."), QMessageBox::NoButton, this); auto *focus = box.addButton(tr("Focus Existing Window"), QMessageBox::AcceptRole); auto *independent = box.addButton(tr("Open Independently"), QMessageBox::ActionRole); box.addButton(QMessageBox::Cancel); box.exec(); if (box.clickedButton() == focus) { window->tabs.setCurrentWidget(peer); window->show(); window->raise(); window->activateWindow(); return; } if (box.clickedButton() != independent) return;
            }
        }
        qint64 openBytes=0;for(int i=0;i<tabs.count();++i)openBytes+=static_cast<Document *>(tabs.widget(i))->source->document()->characterCount()*qint64(4);
        if(openBytes+info.size()*4>qBound(32,QSettings().value("files/openBudgetMiB",256).toInt(),4096)*qint64(1024*1024)){if(report)problem(tr("Open-file memory budget reached. Close files or increase the budget in Settings Center."));return;}
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly) || file.size() > 8 * 1024 * 1024) {
            if (report) problem(tr("Could not read file, or it exceeds 8 MiB: %1").arg(path));
            return;
        }
        const auto bytes = file.readAll();
        const auto remembered = QSettings().value("files/encoding/" + QString::fromLatin1(canonical.toUtf8().toHex())).toString();
        const auto preferred = remembered == "System" ? std::optional<QStringConverter::Encoding>(QStringConverter::System)
            : QStringConverter::encodingForName(remembered.toUtf8());
        const auto encoding = QStringConverter::encodingForData(bytes).value_or(preferred.value_or(QStringConverter::Utf8));
        QStringDecoder decode(encoding);
        const QString text = decode(bytes);
        if (decode.hasError() || text.contains(QChar::Null)) {
            if (report) problem(tr("Could not decode text. Use Text Encoding → Open File with Encoding, or the read-only Hex viewer."));
            return;
        }
        const auto index = tabs.count() == 1 && current()->path.isEmpty()
            && current()->source->document()->isEmpty() && !current()->isDirty() ? 0 : -1;
        if (index == 0) closeTab(index);
        addDocument(canonical, text);
        current()->encodingName = QString::fromLatin1(QStringConverter::nameForEncoding(encoding));
        current()->utf8Bom = bytes.startsWith("\xef\xbb\xbf") || bytes.startsWith("\xff\xfe") ||
            bytes.startsWith("\xfe\xff") || bytes.startsWith(QByteArray("\x00\x00\xfe\xff", 4));
        if (text.contains("\r\n")) current()->lineEnding = "\r\n";
        else if (text.contains('\r')) current()->lineEnding = "\r";
        current()->markSaved();
        current()->diskFingerprint = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
        restoreEditorState(current());
        applyLanguageAppearance(current());
        Stability::metric("open",timing.elapsed(),QString("%1 bytes %2").arg(bytes.size()).arg(info.suffix()));
    }

bool Window::save(Document *doc, bool as) {
        auto path = doc->path;
        if (as || path.isEmpty()) path = QFileDialog::getSaveFileName(this, tr("Save File"), path.isEmpty() ? doc->property("suggestedFilename").toString() : path);
        if (path.isEmpty()) return false;
        const auto destination = QFileInfo(path).canonicalFilePath();
        for (int i = 0; i < tabs.count() && !destination.isEmpty(); ++i) {
            const auto *open = static_cast<Document *>(tabs.widget(i));
            if (open != doc && open->path == destination) {
                problem(tr("The destination is already open in another tab."));
                return false;
            }
        }
        if (destination == doc->path && !destination.isEmpty() && !doc->diskFingerprint.isEmpty()) {
            QFile disk(path);
            if (!disk.open(QIODevice::ReadOnly)) { problem(disk.errorString()); return false; }
            QCryptographicHash hash(QCryptographicHash::Sha256);
            if (!hash.addData(&disk)) { problem(tr("Could not check the file on disk.")); return false; }
            if (hash.result() != doc->diskFingerprint) {
                QMessageBox conflict(QMessageBox::Warning, tr("File Changed on Disk"),
                    tr("The file changed outside MyEd since it was opened or saved."), QMessageBox::NoButton, this);
                auto *compare = conflict.addButton(tr("Compare…"), QMessageBox::ActionRole);
                auto *copy = conflict.addButton(tr("Save a Copy…"), QMessageBox::ActionRole);
                auto *overwrite = conflict.addButton(tr("Overwrite"), QMessageBox::DestructiveRole);
                conflict.setDefaultButton(conflict.addButton(QMessageBox::Cancel));
                conflict.exec();
                if (conflict.clickedButton() == compare && disk.size() <= 4 * 1024 * 1024 && disk.seek(0)) {
                    QStringDecoder decode(QStringDecoder::Utf8);
                    QString diskText = decode(disk.readAll());
                    if (!decode.hasError() && !diskText.contains(QChar::Null)) {
                        diskText.replace("\r\n", "\n");
                        showComparison(doc, diskText, tr("File on Disk"), true);
                    }
                }
                disk.close();
                if (conflict.clickedButton() == copy) return save(doc, true);
                if (conflict.clickedButton() != overwrite) return false;
            }
        }
        QSaveFile file(path);
        const auto configured = effectiveEditorSettings(path);
        auto text = doc->source->toPlainText();
        if (configured.value("trim_trailing_whitespace").toString()=="true") { auto lines=text.split('\n'); for(auto &line:lines)while(line.endsWith(' ')||line.endsWith('\t'))line.chop(1); text=lines.join('\n'); }
        if (configured.value("insert_final_newline").toString()=="true"&&!text.endsWith('\n'))text+='\n';
        if (text!=doc->source->toPlainText()) { auto cursor=doc->source->textCursor();cursor.beginEditBlock();cursor.select(QTextCursor::Document);cursor.insertText(text);cursor.endEditBlock(); }
        const auto ending=configured.value("end_of_line").toString();if(ending=="lf")doc->lineEnding="\n";if(ending=="crlf")doc->lineEnding="\r\n";if(ending=="cr")doc->lineEnding="\r";
        const auto charset=configured.value("charset").toString();if(charset=="utf-8"||charset=="utf-8-bom"){doc->encodingName="UTF-8";doc->utf8Bom=charset.endsWith("bom");}else if(charset=="latin1")doc->encodingName="ISO-8859-1";else if(charset=="utf-16le")doc->encodingName="UTF-16LE";else if(charset=="utf-16be")doc->encodingName="UTF-16BE";
        if (doc->lineEnding != "\n") text.replace("\n", QString::fromLatin1(doc->lineEnding));
        const auto codec = doc->encodingName == "System" ? std::optional<QStringConverter::Encoding>(QStringConverter::System)
            : QStringConverter::encodingForName(doc->encodingName.toUtf8());
        if (!codec) { problem(tr("Unsupported output encoding.")); return false; }
        const bool writeBom = doc->utf8Bom && *codec != QStringConverter::Latin1 && *codec != QStringConverter::System;
        QStringEncoder encoder(*codec, writeBom ? QStringConverter::Flags(QStringConverter::Flag::WriteBom) : QStringConverter::Flags{});
        const QByteArray bytes = encoder(text);
        if (encoder.hasError()) { problem(tr("Some characters cannot be represented in this encoding. Choose UTF-8. Nothing was written.")); return false; }
        QString historyError;
        QFile previous(path); if (previous.open(QIODevice::ReadOnly) && previous.size() <= 8 * 1024 * 1024) RecoveryStore::remember(QFileInfo(path).absoluteFilePath(), previous.readAll(), historyError); previous.close();
        if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
            checkpoint(doc); QMessageBox failure(QMessageBox::Warning, tr("Save Failed"), file.errorString() + tr("\nA recovery snapshot was attempted. The original file was not replaced."), QMessageBox::NoButton, this); auto *retry = failure.addButton(tr("Retry"), QMessageBox::AcceptRole); auto *copy = failure.addButton(tr("Save a Copy"), QMessageBox::ActionRole); failure.addButton(QMessageBox::Cancel); failure.exec();
            if (failure.clickedButton() == retry) return save(doc, as); if (failure.clickedButton() == copy) return save(doc, true); return false;
        }
        RecoveryStore::remember(QFileInfo(path).absoluteFilePath(), bytes, historyError);
        if (!historyError.isEmpty()) statusBar()->showMessage(tr("Saved; local history could not be updated: %1").arg(historyError), 8000);
        doc->utf8Bom = writeBom;
        const auto previousPath = doc->path;
        doc->path = QFileInfo(path).canonicalFilePath();
        QSettings().setValue("files/encoding/" + QString::fromLatin1(doc->path.toUtf8().toHex()), doc->encodingName);
        if (QFileInfo(previousPath).suffix() != QFileInfo(doc->path).suffix()) {
            doc->setLanguage(Document::detect(doc->path));
            applyLanguageAppearance(doc);
            if (!doc->canPreview()) setMode(true, false);
        }
        updateEditorStatus();
        doc->preview->document()->setBaseUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath() + '/'));
        doc->diskFingerprint = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
        doc->markSaved();
        doc->record(tr("Saved %1").arg(doc->path));
        if (!doc->recoveryPath.isEmpty()) QFile::remove(doc->recoveryPath);
        label(doc);
        syncConsole();
        refreshOutline();
        if (doc == current()) scheduleLanguageServer();
        if (!indexRoot.isEmpty()) { indexRoot.clear(); indexWorkspace(); }
        return true;
    }

bool Window::confirm(Document *doc) {
        if (!doc->isDirty()) return true;
        for (;;) {
            if (!doc->isDirty()) return true;
            const auto reviewedText = doc->source->toPlainText();
            const auto reviewedEnding = doc->lineEnding;
            const bool reviewedBom = doc->utf8Bom;
            const auto reviewedEncoding = doc->encodingName;
            QMessageBox box(QMessageBox::Question, tr("Unsaved Changes"),
                tr("Save changes to %1?").arg(tabs.tabText(tabs.indexOf(doc))), QMessageBox::NoButton, this);
            auto *saveButton = doc->path.isEmpty() ? nullptr : box.addButton(QMessageBox::Save);
            auto *saveAs = box.addButton(tr("Save As…"), QMessageBox::AcceptRole);
            auto *review = box.addButton(tr("Review Changes…"), QMessageBox::ActionRole);
            auto *discard = box.addButton(QMessageBox::Discard);
            box.setDefaultButton(box.addButton(QMessageBox::Cancel));
            box.exec();
            auto *answer = box.clickedButton();
            if (answer == review) {
                showComparison(doc, doc->savedContent(), tr("Last Saved"), true);
                continue;
            }
            if ((answer == discard || answer == saveAs || (saveButton && answer == saveButton)) &&
                (doc->source->toPlainText() != reviewedText || doc->lineEnding != reviewedEnding ||
                 doc->utf8Bom != reviewedBom || doc->encodingName != reviewedEncoding)) continue;
            return answer == discard || (answer == saveAs && save(doc, true)) ||
                   (saveButton && answer == saveButton && save(doc));
        }
}

bool Window::confirmDocuments(const QList<Document *> &documents) {
    QList<Document *> dirty;
    for (auto *doc : documents) if (doc->isDirty()) dirty.append(doc);
    if (dirty.size() == 1) return confirm(dirty.first());
    if (dirty.isEmpty()) return true;
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Review Unsaved Documents"));
    dialog.resize(600, 360);
    auto *layout = new QVBoxLayout(&dialog);
    layout->addWidget(new QLabel(tr("Checked files will be saved. Changes in unchecked files will be discarded."), &dialog));
    auto *files = new QListWidget(&dialog);
    for (auto *doc : dirty) {
        auto *entry = new QListWidgetItem(doc->path.isEmpty() ? tabs.tabText(tabs.indexOf(doc)) : doc->path, files);
        entry->setCheckState(Qt::Checked);
    }
    layout->addWidget(files);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, &dialog);
    buttons->addButton(tr("Continue Closing"), QDialogButtonBox::AcceptRole);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted) return false;
    for (int i = 0; i < dirty.size(); ++i)
        if (files->item(i)->checkState() == Qt::Checked && dirty.at(i)->isDirty() && !save(dirty.at(i))) return false;
    return true;
}

void Window::closeTabs(bool keepCurrent) {
    QList<Document *> documents;
    for (int i = tabs.count() - 1; i >= 0; --i) {
        auto *doc = static_cast<Document *>(tabs.widget(i));
        if ((keepCurrent && doc == current()) || doc->property("myedPinnedTab").toBool()) continue;
        documents.append(doc);
    }
    if (!confirmDocuments(documents)) return;
    for (auto *doc : documents) closeTab(tabs.indexOf(doc), false);
}

void Window::closeTab(int index, bool confirmChanges) {
        auto *doc = static_cast<Document *>(tabs.widget(index));
        if (!doc || (confirmChanges && !confirm(doc))) return;
        if (!doc->path.isEmpty()) {
            if (closedTabs.size() == 30) closedTabs.removeFirst();
            closedTabs.append({doc->path, doc->source->textCursor().position()});
        }
        if (pinnedSplit == doc) pinnedSplit.clear();
        for (int i = 0; i < tabs.count(); ++i) {
            auto *panel = static_cast<Document *>(tabs.widget(i));
            if (panel == doc || panel->referencesDocument(doc)) panel->closeCodeSplit();
        }
        if (!doc->recoveryPath.isEmpty()) QFile::remove(doc->recoveryPath);
        rememberEditorState(static_cast<Document *>(tabs.widget(index)));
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
    hierarchyJobs.clear();
    propertiesTimer.stop();
    QObject::disconnect(&model,nullptr,this,nullptr);
    QObject::disconnect(&projectHierarchy,nullptr,this,nullptr);
    QObject::disconnect(&workspaceHierarchy,nullptr,this,nullptr);
    QObject::disconnect(&propertiesView,nullptr,this,nullptr);
    QObject::disconnect(&projectsView,nullptr,this,nullptr);
    QObject::disconnect(&workspaceView,nullptr,this,nullptr);
    QObject::disconnect(tree.selectionModel(),nullptr,this,nullptr);
    QObject::disconnect(&tabs,nullptr,this,nullptr);
    for(int i=0;i<tabs.count();++i){auto *doc=static_cast<Document*>(tabs.widget(i));QObject::disconnect(doc->source,nullptr,this,nullptr);QObject::disconnect(doc->source->document(),nullptr,this,nullptr);}
    stopExtensions();
    if (indexCancel) indexCancel->store(true);
    delete indexService;indexService=nullptr;
    for (int i = 0; i < tabs.count(); ++i)
        static_cast<Document *>(tabs.widget(i))->closeCodeSplit();
}

void Window::splitWithFile() {
    auto *first = current();
    if (!first) return;
    const auto path = QFileDialog::getOpenFileName(this, tr("Open File in Split"), activeRoot);
    if (path.isEmpty()) return;
    if (first->path.isEmpty() && first->source->document()->isEmpty() &&
        !first->isDirty() && tabs.count() == 1) {
        openFile(path);
        return;
    }
    openFile(path);
    auto *second = current();
    if (!second || second->path != QFileInfo(path).canonicalFilePath()) return;
    tabs.setCurrentWidget(first);
    first->splitCode(Qt::Horizontal, second);
}

void Window::runProjectTask(bool build, bool configure) {
    if (activeRoot.isEmpty() || !QFileInfo(activeRoot).isDir()) {
        statusBar()->showMessage(tr("Open a project or workspace folder first."), 4000);
        return;
    }
    QSettings settings;
    const auto key = QStringLiteral("projectTasks/%1/%2")
        .arg(QString::fromLatin1(activeRoot.toUtf8().toHex()), build ? "build" : "run");
    QString configError; const auto config = ProjectPreferences::effective(activeRoot, configError);
    if (!configError.isEmpty()) { problem(configError); return; }
    auto command = config.value("tasks").toObject().value(build ? "build" : "run").toString();
    if (configure || command.trimmed().isEmpty()) {
        bool ok = false;
        command = QInputDialog::getText(this, build ? tr("Build Command") : tr("Run Command"),
            tr("Command to run in %1").arg(activeRoot), QLineEdit::Normal, command, &ok);
        if (!ok) return;
        settings.setValue(key, command);
        if (configure || command.trimmed().isEmpty()) return;
    }
    runTaskCommand(command);
}

QString Window::namedTasksKey() const {
    return QStringLiteral("projectTasks/%1/named")
        .arg(QString::fromLatin1(activeRoot.toUtf8().toHex()));
}

void Window::refreshTaskExplorer() {
    taskView.clear();
    if (activeRoot.isEmpty()) return;
    QString error; const auto config = ProjectPreferences::effective(activeRoot, error);
    const auto tasks = config.value("tasks").toObject().value("named").toObject().toVariantMap();
    for (auto task = tasks.cbegin(); task != tasks.cend(); ++task) {
        auto *item = new QListWidgetItem(task.key(), &taskView);
        item->setData(Qt::UserRole, task.value());
        item->setToolTip(task.value().toString());
    }
}

void Window::addNamedTask() {
    if (activeRoot.isEmpty()) { problem(tr("Open a project or folder first.")); return; }
    bool accepted = false;
    const auto name = QInputDialog::getText(this, tr("Add Project Task"), tr("Task name"),
        QLineEdit::Normal, {}, &accepted).trimmed();
    if (!accepted || name.isEmpty()) return;
    QSettings settings;
    const auto key = namedTasksKey();
    auto tasks = settings.value(key).toMap();
    const auto command = QInputDialog::getText(this, tr("Task Command"),
        tr("Shell command to run in %1").arg(activeRoot), QLineEdit::Normal,
        tasks.value(name).toString(), &accepted).trimmed();
    if (!accepted || command.isEmpty()) return;
    tasks.insert(name, command);
    settings.setValue(key, tasks);
    refreshTaskExplorer();
}

void Window::runNamedTask(QListWidgetItem *item) {
    if (!item || activeRoot.isEmpty()) return;
    runTaskCommand(item->data(Qt::UserRole).toString());
}

void Window::runTaskCommand(const QString &command, const QByteArray &input) {
    if (command.trimmed().isEmpty()) return;
    if (auto *dock = findChild<QDockWidget *>("TaskConsole")) { dock->show(); dock->raise(); }
    console.directory = activeRoot; console.environment = ProjectPreferences::environment(activeRoot); configureTaskLogDirectory();
    if (!console.setInput(input) || !console.run(command)) statusBar()->showMessage(tr("A task is already running or the shell is unavailable."), 4000);
}
