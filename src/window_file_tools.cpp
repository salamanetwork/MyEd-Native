#include "window.hpp"
#include <QMenu>
#include <QDialog>
#include <QDialogButtonBox>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFileDialog>
#include <QInputDialog>
#include <QMessageBox>
#include <QListWidget>
#include <QPushButton>
#include <QStandardPaths>
#include <QProcess>
#include <QThreadPool>
#include <QStringConverter>
#include <QCryptographicHash>

static QStringList supportedEncodings() {
    return {"UTF-8", "UTF-16LE", "UTF-16BE", "UTF-32LE", "UTF-32BE", "ISO-8859-1", "System"};
}

void Window::addFileInspectionTools(QMenu *file, QMenu *tools) {
    auto *encoding = file->addMenu(tr("Text Encoding"));
    encoding->addAction(tr("Open File with Encoding…"), this, [this] {
        const auto path = QFileDialog::getOpenFileName(this, tr("Open File with Encoding"));
        if (path.isEmpty()) return;
        const auto canonical = QFileInfo(path).canonicalFilePath();
        for (int i = 0; i < tabs.count(); ++i) {
            if (static_cast<Document *>(tabs.widget(i))->path == canonical) {
                tabs.setCurrentIndex(i); problem(tr("Use Reopen Current File with Encoding for this open file.")); return;
            }
        }
        bool ok = false;
        const auto name = QInputDialog::getItem(this, tr("Open File with Encoding"), tr("Encoding"), supportedEncodings(), 0, false, &ok);
        if (!ok) return;
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly) || file.size() > 8 * 1024 * 1024) { problem(tr("Could not read file, or it exceeds 8 MiB.")); return; }
        const auto codec = name == "System" ? std::optional<QStringConverter::Encoding>(QStringConverter::System) : QStringConverter::encodingForName(name.toUtf8());
        if (!codec) { problem(tr("Unsupported encoding.")); return; }
        const auto bytes = file.readAll();
        QStringDecoder decode(*codec); const QString text = decode(bytes);
        if (decode.hasError() || text.contains(QChar::Null)) { problem(tr("Invalid text for this encoding.")); return; }
        addDocument(canonical, text);
        current()->encodingName = name;
        QSettings().setValue("files/encoding/" + QString::fromLatin1(canonical.toUtf8().toHex()), name);
        current()->utf8Bom = bytes.startsWith("\xef\xbb\xbf") || bytes.startsWith("\xff\xfe") || bytes.startsWith("\xfe\xff") || bytes.startsWith(QByteArray("\x00\x00\xfe\xff", 4));
        current()->lineEnding = text.contains("\r\n") ? QByteArray("\r\n") : text.contains('\r') ? QByteArray("\r") : QByteArray("\n");
        current()->markSaved(); current()->diskFingerprint = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256); label(current());
    });
    encoding->addAction(tr("Reopen Current File with Encoding…"), this, [this] {
        const QPointer<Document> doc = current();
        if (!doc || doc->path.isEmpty()) { problem(tr("Save the document first.")); return; }
        bool ok = false;
        const auto name = QInputDialog::getItem(this, tr("Reopen with Encoding"), tr("Encoding"), supportedEncodings(), 0, false, &ok);
        if (!ok || !doc) return;
        if (doc->isDirty() && QMessageBox::question(this, tr("Reopen File"),
            tr("Discard unsaved changes and reload from disk?"), QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes) return;
        QFile input(doc->path);
        if (!input.open(QIODevice::ReadOnly) || input.size() > 8 * 1024 * 1024) { problem(tr("Could not read file, or it exceeds 8 MiB.")); return; }
        const auto bytes = input.readAll();
        const auto codec = name == "System" ? std::optional<QStringConverter::Encoding>(QStringConverter::System) : QStringConverter::encodingForName(name.toUtf8());
        if (!codec) { problem(tr("This encoding is not available.")); return; }
        QStringDecoder decode(*codec); const QString text = decode(bytes);
        if (decode.hasError() || text.contains(QChar::Null)) { problem(tr("Invalid text for this encoding. Nothing was changed.")); return; }
        const int position = doc->source->textCursor().position();
        doc->source->setPlainText(text);
        doc->encodingName = name;
        QSettings().setValue("files/encoding/" + QString::fromLatin1(doc->path.toUtf8().toHex()), name);
        doc->utf8Bom = bytes.startsWith("\xef\xbb\xbf") || bytes.startsWith("\xff\xfe") || bytes.startsWith("\xfe\xff") || bytes.startsWith(QByteArray("\x00\x00\xfe\xff", 4));
        doc->lineEnding = bytes.contains("\r\n") ? QByteArray("\r\n") : QByteArray("\n");
        if (text.contains("\r\n")) doc->lineEnding = "\r\n";
        else if (text.contains('\r')) doc->lineEnding = "\r";
        doc->markSaved(); doc->diskFingerprint = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
        auto cursor = doc->source->textCursor(); cursor.setPosition(qMin(position, doc->source->document()->characterCount() - 1));
        doc->source->setTextCursor(cursor); doc->record(tr("Reopened as %1").arg(name)); label(doc);
    });
    encoding->addAction(tr("Save As with Encoding…"), this, [this] {
        const QPointer<Document> doc = current();
        if (!doc) return;
        bool ok = false;
        const auto name = QInputDialog::getItem(this, tr("Save As with Encoding"), tr("Encoding"), supportedEncodings(), 0, false, &ok);
        if (!ok || !doc) return;
        const auto old = doc->encodingName;
        doc->encodingName = name;
        if (!save(doc, true)) doc->encodingName = old;
        label(doc);
    });
    tools->addAction(tr("Open Binary as Hex (Read Only)…"), this, [this] {
        const auto path = QFileDialog::getOpenFileName(this, tr("Open Binary as Hex"));
        if (path.isEmpty()) return;
        QFile input(path);
        if (!input.open(QIODevice::ReadOnly)) { problem(input.errorString()); return; }
        const auto data = input.read(1024 * 1024);
        const bool truncated = input.size() > data.size();
        auto *dialog = new QDialog(this); dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->setWindowTitle(tr("Hex: %1 — Read Only").arg(QFileInfo(path).fileName())); dialog->resize(900, 600);
        auto *layout = new QVBoxLayout(dialog); auto *view = new QPlainTextEdit(dialog);
        view->setReadOnly(true); view->setFont(codeFont()); view->setLineWrapMode(QPlainTextEdit::NoWrap);
        view->setPlainText(tr("Preparing Hex preview in background…")); layout->addWidget(view); dialog->show();
        const QPointer<QDialog> owner(dialog);
        QThreadPool::globalInstance()->start([data, truncated, owner, view] {
            QString output;
            output.reserve(data.size() * 5);
            if (truncated) output = "Preview limited to the first 1 MiB.\n";
            for (int offset = 0; offset < data.size(); offset += 16) {
                output += QString::number(offset, 16).rightJustified(8, '0') + "  ";
                QString ascii;
                for (int i = 0; i < 16; ++i) {
                    if (offset + i < data.size()) {
                        const auto byte = static_cast<unsigned char>(data.at(offset + i));
                        output += QString::number(byte, 16).rightJustified(2, '0') + ' ';
                        ascii += byte >= 32 && byte < 127 ? QChar(byte) : QChar('.');
                    } else output += "   ";
                }
                output += " |" + ascii + "|\n";
            }
            QMetaObject::invokeMethod(qApp, [owner, view, output] {
                if (owner) view->setPlainText(output);
            }, Qt::QueuedConnection);
        });
    });
    tools->addAction(tr("Browse Archive (Read Only)…"), this, [this] { inspectArchive(); });
}

void Window::inspectArchive() {
    const auto path = QFileDialog::getOpenFileName(this, tr("Browse Archive"), {}, tr("Archives (*.zip *.tar *.tgz *.tar.gz *.tar.bz2 *.tar.xz);;All files (*)"));
    if (path.isEmpty()) return;
    const auto program = QStandardPaths::findExecutable("tar");
    if (program.isEmpty()) { problem(tr("Archive browsing requires tar/libarchive in PATH. No files were extracted.")); return; }
    auto *dialog = new QDialog(this); dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("Archive: %1 — Read Only").arg(QFileInfo(path).fileName())); dialog->resize(950, 650);
    auto *layout = new QHBoxLayout(dialog);
    auto *entries = new QListWidget(dialog); auto *view = new QPlainTextEdit(dialog);
    view->setReadOnly(true); view->setFont(codeFont()); layout->addWidget(entries, 1); layout->addWidget(view, 2);
    auto *process = new QProcess(dialog);
    auto buffer = std::make_shared<QByteArray>();
    auto mode = std::make_shared<bool>(true);
    auto errors = std::make_shared<QByteArray>();
    auto limited = std::make_shared<bool>(false);
    auto *timeout = new QTimer(dialog); timeout->setSingleShot(true); timeout->setInterval(15000);
    connect(timeout, &QTimer::timeout, process, [=] { *limited = true; process->kill(); });
    connect(process, &QProcess::readyReadStandardOutput, dialog, [=] {
        *buffer += process->readAllStandardOutput();
        if (buffer->size() > 8 * 1024 * 1024) { *limited = true; process->kill(); }
    });
    connect(process, &QProcess::readyReadStandardError, dialog, [=] {
        const auto bytes = process->readAllStandardError();
        if (errors->size() < 8000) errors->append(bytes.left(8000 - errors->size()));
    });
    connect(process, &QProcess::errorOccurred, dialog, [=](QProcess::ProcessError) {
        view->setPlainText(process->errorString()); entries->setEnabled(true); timeout->stop();
    });
    connect(process, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), dialog, [=](int exit, QProcess::ExitStatus state) {
        timeout->stop(); entries->setEnabled(true);
        *buffer += process->readAllStandardOutput();
        if (*limited) { view->setPlainText(tr("Archive preview exceeded the 8 MiB or 15-second limit.")); return; }
        if (exit || state != QProcess::NormalExit) {
            view->setPlainText(QString::fromUtf8(*errors + process->readAllStandardError()).left(8000)); return;
        }
        if (*mode) {
            auto names = QString::fromUtf8(*buffer).split('\n', Qt::SkipEmptyParts);
            if (names.size() > 20000) { view->setPlainText(tr("Archive contains more than 20,000 entries.")); return; }
            for (auto name : names) { if (name.endsWith('\r')) name.chop(1); entries->addItem(name); }
            view->setPlainText(tr("Select an entry to read it. Nothing is extracted to disk."));
        } else {
            QStringDecoder decoder(QStringDecoder::Utf8); const QString text = decoder(*buffer);
            view->setPlainText(decoder.hasError() || text.contains(QChar::Null) ? tr("Binary entry. Use the Hex viewer on an extracted copy.") : text);
        }
    });
    connect(entries, &QListWidget::itemClicked, dialog, [=](QListWidgetItem *item) {
        if (process->state() != QProcess::NotRunning || item->text().endsWith('/')) return;
        *mode = false; *limited = false; buffer->clear(); errors->clear(); entries->setEnabled(false);
        view->setPlainText(tr("Reading entry…")); process->start(program, {"-xOf", path, "--", item->text()}); timeout->start();
    });
    dialog->show(); entries->setEnabled(false); view->setPlainText(tr("Listing archive…"));
    process->start(program, {"-tf", path}); timeout->start();
}

void Window::openCsv() {
    const auto path = QFileDialog::getOpenFileName(this, tr("Open CSV"), {}, tr("CSV / TSV (*.csv *.tsv);;All files (*)"));
    if (path.isEmpty()) return;
    const auto canonical = QFileInfo(path).canonicalFilePath();
    for (int i = 0; i < tabs.count(); ++i) {
        if (static_cast<Document *>(tabs.widget(i))->path == canonical) { tabs.setCurrentIndex(i); previewCsv(); return; }
    }
    bool ok = false;
    const auto name = QInputDialog::getItem(this, tr("CSV Encoding"), tr("Encoding"), supportedEncodings(), 0, false, &ok);
    if (!ok) return;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 8 * 1024 * 1024) { problem(tr("Could not read CSV, or it exceeds 8 MiB.")); return; }
    const auto codec = name == "System" ? std::optional<QStringConverter::Encoding>(QStringConverter::System) : QStringConverter::encodingForName(name.toUtf8());
    if (!codec) { problem(tr("Unsupported encoding.")); return; }
    const auto bytes = file.readAll();
    QStringDecoder decode(*codec); const QString text = decode(bytes);
    if (decode.hasError() || text.contains(QChar::Null)) { problem(tr("Invalid text for this encoding.")); return; }
    addDocument(canonical, text); current()->encodingName = name;
        QSettings().setValue("files/encoding/" + QString::fromLatin1(canonical.toUtf8().toHex()), name);
    current()->utf8Bom = bytes.startsWith("\xef\xbb\xbf") || bytes.startsWith("\xff\xfe") || bytes.startsWith("\xfe\xff") || bytes.startsWith(QByteArray("\x00\x00\xfe\xff", 4));
    current()->lineEnding = text.contains("\r\n") ? QByteArray("\r\n") : text.contains('\r') ? QByteArray("\r") : QByteArray("\n");
    current()->markSaved(); current()->diskFingerprint = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256); label(current()); previewCsv();
}
