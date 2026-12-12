#include "window.hpp"
#include "markdown_tools.hpp"
#include "print_tools.hpp"
#include <QMenu>
#include <QInputDialog>
#include <QLineEdit>
#include <QFontDialog>
#include <QRawFont>
#include <QFormLayout>
#include <QDialogButtonBox>
#include <QCheckBox>
#include <QSpinBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QSaveFile>
#include <QTableWidget>
#include <QPushButton>
#include <QMessageBox>
#include <QPrinter>
#include <QPrintDialog>
#include <QPdfWriter>
#include <QPageSize>
#include <QVBoxLayout>

void Window::addDocumentTools(QMenu *file, QMenu *view, QMenu *tools) {
    auto *fonts = view->addMenu(tr("Typography"));
    fonts->addAction(tr("Line Height and Letter Spacing…"), this, [this] {
        QDialog dialog(this); dialog.setWindowTitle(tr("Typography")); QFormLayout form(&dialog);
        QSpinBox height; height.setRange(100, 250); height.setSuffix("%"); height.setValue(QSettings().value("editor/lineHeight", 100).toInt());
        QDoubleSpinBox spacing; spacing.setRange(-1, 8); spacing.setSingleStep(.1); spacing.setSuffix(" px"); spacing.setValue(QSettings().value("editor/letterSpacing", 0).toDouble());
        form.addRow(tr("Line height"), &height); form.addRow(tr("Letter spacing"), &spacing);
        QDialogButtonBox buttons(QDialogButtonBox::Ok | QDialogButtonBox::Cancel); form.addRow(&buttons);
        connect(&buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept); connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        if (dialog.exec() != QDialog::Accepted) return;
        QSettings().setValue("editor/lineHeight", height.value()); QSettings().setValue("editor/letterSpacing", spacing.value()); applyAppearance();
    });
    fonts->addAction(tr("Arabic and Symbol Fallback Fonts…"), this, [this] {
        bool accepted = false;
        const auto arabic = QFontDialog::getFont(&accepted, QFont(QSettings().value("editor/arabicFont", "Noto Naskh Arabic").toString()), this, tr("Arabic Fallback Font"));
        if (!accepted) return;
        const auto symbols = QFontDialog::getFont(&accepted, QFont(QSettings().value("editor/symbolFont", "Segoe UI Symbol").toString()), this, tr("Symbol Fallback Font"));
        if (!accepted) return;
        QSettings().setValue("editor/arabicFont", arabic.family()); QSettings().setValue("editor/symbolFont", symbols.family()); applyAppearance();
    });
    fonts->addAction(tr("Check Font Glyph Coverage…"), this, [this] {
        bool ok = false; const auto font = QFontDialog::getFont(&ok, codeFont(), this, tr("Font to Check")); if (!ok) return;
        const auto sample = QInputDialog::getText(this, tr("Glyph Coverage"), tr("Sample text — the selected face is checked without fallback"), QLineEdit::Normal,
            QString::fromUtf8("ABC 123 \xd8\xb9\xd8\xb1\xd8\xa8\xd9\x8a \xe2\x86\x92 \xe2\x88\x91"), &ok);
        if (!ok) return;
        const auto raw = QRawFont::fromFont(font); QStringList missing; QSet<uint> seen;
        for (uint character : sample.toUcs4()) if (!seen.contains(character) && !raw.supportsCharacter(character)) {
            seen.insert(character); missing.append(QString("U+%1").arg(character, 4, 16, QChar('0')));
        }
        QMessageBox::information(this, tr("Glyph Coverage"), !raw.isValid() ? tr("Could not load that font face.") : missing.isEmpty()
            ? tr("The selected face contains all sample characters.") : tr("Missing glyphs: %1").arg(missing.join(", ")));
        if (raw.isValid() && QMessageBox::question(this, tr("Editor Font"), tr("Use this as the primary editor font?")) == QMessageBox::Yes) {
            QSettings().setValue("preferences/editorFont", font); applyAppearance();
        }
    });
    auto *markdown = tools->addMenu(tr("Markdown"));
    markdown->addAction(tr("Table of Contents…"), this, [this] { showMarkdownContents(); });
    markdown->addAction(tr("Edit Markdown Table…"), this, [this] { editMarkdownTable(); });
    auto *sync = markdown->addAction(tr("Synchronize Source and Preview Scrolling")); sync->setCheckable(true);
    sync->setChecked(QSettings().value("markdown/syncScroll", false).toBool());
    connect(sync, &QAction::toggled, this, [this](bool enabled) {
        QSettings().setValue("markdown/syncScroll", enabled);
        for (int i = 0; i < tabs.count(); ++i) static_cast<Document *>(tabs.widget(i))->setPreviewSynchronizedScrolling(enabled);
    });
    markdown->addAction(tr("Export Standalone HTML…"), this, [this] {
        if (!current() || current()->language != "Markdown") { problem(tr("Open a Markdown document first.")); return; }
        const QPointer<Document> doc = current();
        if (doc->source->toPlainText().size() > 1024 * 1024) { problem(tr("Standalone export is limited to 1 MiB of source text.")); return; }
        doc->refresh();
        QString error; const auto html = MarkdownTools::standaloneHtml(doc->preview->document(), error);
        if (!error.isEmpty()) { problem(error); return; }
        const auto path = QFileDialog::getSaveFileName(this, tr("Export Standalone HTML"), QFileInfo(doc->path).completeBaseName() + ".html", tr("HTML (*.html)"));
        if (path.isEmpty()) return;
        QSaveFile output(path); const auto bytes = html.toUtf8();
        if (!output.open(QIODevice::WriteOnly) || output.write(bytes) != bytes.size() || !output.commit()) problem(output.errorString());
    });
    auto *printing = file->addMenu(tr("Print and PDF"));
    printing->addAction(tr("Configure Print Template…"), this, [this] {
        QDialog dialog(this); dialog.setWindowTitle(tr("Print Template")); QFormLayout form(&dialog);
        QLineEdit header(QSettings().value("print/header", "${FILE_NAME} — ${DATE} — ${PAGE}/${PAGES}").toString());
        QCheckBox numbers(tr("Line numbers for source and selection")); numbers.setChecked(QSettings().value("print/lineNumbers", false).toBool());
        QSpinBox margin; margin.setRange(5, 40); margin.setSuffix(" mm"); margin.setValue(QSettings().value("print/margin", 15).toInt());
        form.addRow(tr("Header template (empty disables it)"), &header); form.addRow(&numbers); form.addRow(tr("Page margin"), &margin);
        QDialogButtonBox buttons(QDialogButtonBox::Ok | QDialogButtonBox::Cancel); form.addRow(&buttons);
        connect(&buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept); connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        if (dialog.exec() != QDialog::Accepted) return;
        QSettings().setValue("print/header", header.text()); QSettings().setValue("print/lineNumbers", numbers.isChecked()); QSettings().setValue("print/margin", margin.value());
    });
    printing->addAction(tr("Print Source…"), QKeySequence("Ctrl+Alt+Shift+P"), this, [this] { printDocument(false, false, false); });
    printing->addAction(tr("Print Selection…"), this, [this] { printDocument(false, true, false); });
    printing->addAction(tr("Print Preview Document…"), this, [this] { printDocument(true, false, false); });
    printing->addAction(tr("Export Preview to PDF…"), this, [this] { printDocument(true, false, true); });
    printing->addAction(tr("Export Source to PDF…"), this, [this] { printDocument(false, false, true); });
}

void Window::showMarkdownContents() {
    if (!current() || current()->language != "Markdown") { problem(tr("Open Markdown first.")); return; }
    if (!markdownContents) {
        markdownContents = new QTreeWidget(this); markdownContents->setHeaderLabels({tr("Heading"), tr("Line")});
        markdownContentsDock = dock(tr("Markdown Contents"), markdownContents, Qt::RightDockWidgetArea); markdownContentsDock->setObjectName("MarkdownContents");
        connect(markdownContents, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *item) {
            if (!current()) return;
            const int line = item->data(0, Qt::UserRole).toInt(); navigatePosition(line, 0);
            current()->preview->scrollToAnchor(QString("myed-heading-%1").arg(line));
        });
    }
    markdownContentsDock->show(); markdownContentsDock->raise(); refreshMarkdownContents();
}
void Window::refreshMarkdownContents() {
    if (!markdownContents || !markdownContentsDock->isVisible()) return;
    markdownContents->clear();
    if (!current() || current()->language != "Markdown") return;
    QList<QTreeWidgetItem *> parents;
    for (const auto &heading : MarkdownTools::headings(current()->source->toPlainText())) {
        while (parents.size() >= heading.level) parents.removeLast();
        QTextDocument label; label.setMarkdown(heading.title);
        auto *item = new QTreeWidgetItem({label.toPlainText(), QString::number(heading.line + 1)});
        item->setData(0, Qt::UserRole, heading.line);
        if (parents.isEmpty()) markdownContents->addTopLevelItem(item); else parents.last()->addChild(item);
        parents.append(item);
    }
    markdownContents->expandToDepth(1);
}
void Window::editMarkdownTable() {
    const QPointer<Document> doc = current(); if (!doc || doc->language != "Markdown" || doc->source->isReadOnly()) return;
    const auto snapshot = doc->source->toPlainText(); const auto tables = MarkdownTools::tables(snapshot);
    if (tables.isEmpty()) { problem(tr("No supported pipe table found. Use a header and a --- separator row.")); return; }
    QStringList names; for (const auto &table : tables) names.append(tr("Line %1: %2").arg(table.first + 1).arg(table.rows.first().join(" | ")));
    bool ok = false; const auto choice = QInputDialog::getItem(this, tr("Markdown Table"), tr("Table"), names, 0, false, &ok); if (!ok) return;
    const auto original = tables.at(names.indexOf(choice));
    const int columns = original.separators.size();
    if (original.truncated) { problem(tr("This table exceeds the 1,000-row editing limit.")); return; }
    if (std::any_of(original.rows.cbegin(), original.rows.cend(), [columns](const QStringList &row) { return row.size() > columns; })) { problem(tr("A row has more cells than the header separator. Fix the source first to avoid losing cells.")); return; }
    if (qint64(original.rows.size()) * columns > 5000) { problem(tr("Table editing is limited to 5,000 cells.")); return; }
    QDialog dialog(this); dialog.setWindowTitle(tr("Edit Markdown Table — First Row Is Header")); dialog.resize(850, 550); QVBoxLayout layout(&dialog);
    QTableWidget grid(original.rows.size(), columns); layout.addWidget(&grid);
    for (int row = 0; row < original.rows.size(); ++row) for (int col = 0; col < columns; ++col) grid.setItem(row, col, new QTableWidgetItem(original.rows.at(row).value(col)));
    QDialogButtonBox buttons(QDialogButtonBox::Apply | QDialogButtonBox::Cancel); layout.addWidget(&buttons);
    auto *add = buttons.addButton(tr("Add Row"), QDialogButtonBox::ActionRole); auto *remove = buttons.addButton(tr("Remove Row"), QDialogButtonBox::ActionRole);
    connect(add, &QPushButton::clicked, &dialog, [&] { if ((grid.rowCount() + 1) * columns <= 5000) grid.insertRow(grid.rowCount()); });
    connect(remove, &QPushButton::clicked, &dialog, [&] { if (grid.currentRow() > 0) grid.removeRow(grid.currentRow()); });
    connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(buttons.button(QDialogButtonBox::Apply), &QPushButton::clicked, &dialog, [&] {
        if (!doc || doc->source->isReadOnly() || doc->source->toPlainText() != snapshot) { problem(tr("The source changed. Reopen the table editor.")); return; }
        QList<QStringList> rows;
        for (int row = 0; row < grid.rowCount(); ++row) { QStringList cells; for (int col = 0; col < columns; ++col) cells.append(grid.item(row, col) ? grid.item(row, col)->text() : QString()); rows.append(cells); }
        auto first = doc->source->document()->findBlockByNumber(original.first), last = doc->source->document()->findBlockByNumber(original.last);
        QTextCursor cursor(first); cursor.setPosition(last.position() + last.length() - 1, QTextCursor::KeepAnchor);
        cursor.insertText(MarkdownTools::serializeTable(rows, original.separators)); doc->source->setTextCursor(cursor); dialog.accept();
    });
    dialog.exec();
}
void Window::printDocument(bool preview, bool selection, bool pdf) {
    const QPointer<Document> doc = current(); if (!doc) return;
    std::unique_ptr<QTextDocument> printable;
    if (preview) {
        if (!doc->canPreview()) { problem(tr("This document has no printable preview.")); return; }
        if (doc->source->toPlainText().size() > 1024 * 1024) { problem(tr("Preview printing is limited to 1 MiB of source text.")); return; }
        doc->refresh(); printable.reset(doc->preview->document()->clone());
    } else {
        auto *editor = doc->focusedEditor(); auto cursor = editor->textCursor();
        if (selection && !cursor.hasSelection()) { problem(tr("Select text first.")); return; }
        auto text = selection ? cursor.selectedText() : editor->toPlainText(); text.replace(QChar::ParagraphSeparator, '\n');
        if (QSettings().value("print/lineNumbers", false).toBool()) text = PrintTools::numbered(text, selection ? editor->document()->findBlock(cursor.selectionStart()).blockNumber() + 1 : 1);
        printable = std::make_unique<QTextDocument>(); printable->setDefaultFont(codeFont()); printable->setPlainText(text);
    }
    const auto header = QSettings().value("print/header", "${FILE_NAME} — ${DATE} — ${PAGE}/${PAGES}").toString();
    const auto name = doc->path.isEmpty() ? tr("Untitled") : QFileInfo(doc->path).fileName();
    const int margin = qBound(5, QSettings().value("print/margin", 15).toInt(), 40);
    QString error;
    if (pdf) {
        const auto path = QFileDialog::getSaveFileName(this, tr("Export PDF"), name + ".pdf", tr("PDF (*.pdf)")); if (path.isEmpty()) return;
        QSaveFile output(path); if (!output.open(QIODevice::WriteOnly)) { problem(output.errorString()); return; }
        bool done = false;
        { QPdfWriter writer(&output); writer.setResolution(96); writer.setPageSize(QPageSize(QPageSize::A4)); writer.setPageMargins(QMarginsF(margin, margin, margin, margin)); done = PrintTools::render(printable.get(), &writer, name, header, error); }
        if (!done || !output.commit()) problem(error.isEmpty() ? output.errorString() : error);
    } else {
        QPrinter printer(QPrinter::HighResolution); printer.setPageSize(QPageSize(QPageSize::A4)); printer.setPageMargins(QMarginsF(margin, margin, margin, margin));
        QPrintDialog dialog(&printer, this); if (dialog.exec() != QDialog::Accepted) return;
        if (!PrintTools::render(printable.get(), &printer, name, header, error)) problem(error);
    }
}
