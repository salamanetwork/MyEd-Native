#include "window.hpp"

#include <QScrollArea>
#include <QStyleHints>
#include <functional>
#include <memory>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFontDialog>
#include <QFormLayout>
#include <QPushButton>
#include <QSpinBox>
#include <QStyleFactory>
#include <QFontDatabase>
#include <QSettings>
#include <QApplication>
#include <QMenu>
#include <QMenuBar>
#include <QStatusBar>
#include <QVBoxLayout>

void Window::applyAppearance() {
        QSettings settings;
        auto theme = settings.value("preferences/theme", "System").toString();
        if (theme == "System") {
            const auto scheme = qApp->styleHints()->colorScheme();
            theme = scheme == Qt::ColorScheme::Dark ||
                (scheme == Qt::ColorScheme::Unknown && defaultPalette.color(QPalette::Window).lightness() < 128)
                ? "Dark" : "Light";
        }
        QPalette palette = defaultPalette;
        if (theme == "Light") {
            palette.setColor(QPalette::Window, QColor("#f1f1f1"));
            palette.setColor(QPalette::Base, Qt::white);
            palette.setColor(QPalette::AlternateBase, QColor("#e9edf1"));
            palette.setColor(QPalette::Button, QColor("#e7e7e7"));
            for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText, QPalette::ToolTipText})
                palette.setColor(role, QColor("#202020"));
            palette.setColor(QPalette::Highlight, QColor("#295eaa"));
            palette.setColor(QPalette::HighlightedText, Qt::white);
            palette.setColor(QPalette::PlaceholderText, QColor("#596573"));
        }
        if (theme == "Dark") {
            palette.setColor(QPalette::Window, QColor("#232323"));
            palette.setColor(QPalette::Base, QColor("#191919"));
            palette.setColor(QPalette::AlternateBase, QColor("#282828"));
            palette.setColor(QPalette::Button, QColor("#303030"));
            for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText,
                              QPalette::ToolTipText, QPalette::HighlightedText})
                palette.setColor(role, QColor("#eeeeee"));
            palette.setColor(QPalette::Highlight, QColor("#365887"));
            palette.setColor(QPalette::PlaceholderText, QColor("#a0a0a0"));
        }
        if (settings.value("preferences/highContrast", false).toBool()) {
            const auto base = settings.value("preferences/contrastBase", QColor(Qt::black)).value<QColor>();
            const auto text = settings.value("preferences/contrastText", QColor(Qt::white)).value<QColor>();
            for (auto role : {QPalette::Window, QPalette::Base, QPalette::AlternateBase, QPalette::Button, QPalette::ToolTipBase}) palette.setColor(role, base);
            for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText, QPalette::ToolTipText, QPalette::PlaceholderText}) palette.setColor(role, text);
            palette.setColor(QPalette::Highlight, text); palette.setColor(QPalette::HighlightedText, base);
        }
        if(settings.value("ui/customPalette",false).toBool() && !settings.value("preferences/highContrast",false).toBool()){
            palette.setColor(QPalette::Window,settings.value("ui/windowColor",palette.color(QPalette::Window)).value<QColor>());
            palette.setColor(QPalette::Base,settings.value("ui/baseColor",palette.color(QPalette::Base)).value<QColor>());
            palette.setColor(QPalette::Button,settings.value("ui/buttonColor",palette.color(QPalette::Button)).value<QColor>());
            for(auto role:{QPalette::Text,QPalette::WindowText,QPalette::ButtonText})palette.setColor(role,settings.value("ui/textColor",palette.color(role)).value<QColor>());
            palette.setColor(QPalette::Highlight,settings.value("ui/accentColor",palette.color(QPalette::Highlight)).value<QColor>());
        }
        qApp->setCursorFlashTime(qBound(0, settings.value("editor/caretBlink", 1000).toInt(), 3000));
        palette.setColor(QPalette::ToolTipBase, palette.color(QPalette::Window));
        palette.setColor(QPalette::Disabled, QPalette::Text,
                         QColor(theme == "Dark" ? "#a0a0a0" : "#616161"));
        palette.setColor(QPalette::Disabled, QPalette::WindowText, palette.color(QPalette::Disabled, QPalette::Text));
        qApp->setPalette(palette);
        terminal.applyAppearance();
        qApp->setStyleSheet(QStringLiteral(
            "QMenuBar, QMenu { background: %1; color: %2; }"
            "QMenu { border: 1px solid %3; padding: 4px; }"
            "QMenu::item, QMenuBar::item { padding: 5px 13px; }"
            "QMenu::item:selected, QMenuBar::item:selected { background: %4; color: %5; }"
            "QMenu::item:disabled { color: %6; }"
            "QMenu::separator { height: 1px; background: %3; margin: 3px 7px; }")
            .arg(palette.color(QPalette::Window).name(), palette.color(QPalette::WindowText).name(),
                 palette.color(QPalette::Mid).name(), palette.color(QPalette::Highlight).name(),
                 palette.color(QPalette::HighlightedText).name(), palette.color(QPalette::Disabled, QPalette::Text).name()));
        auto uiFont = defaultFont;
        uiFont.setPointSize(qBound(7, defaultFont.pointSize() + settings.value("preferences/uiZoom", 0).toInt(), 30));
        qApp->setFont(uiFont);
        const auto statusColor = settings.value("preferences/statusColor").value<QColor>();
        statusBar()->setFont(settings.value("preferences/statusFont", uiFont).value<QFont>());
        editorStatus.setFont(statusBar()->font());
        editorStatus.setStyleSheet(statusColor.isValid() ? "color: " + statusColor.name() : QString());
        setLayoutDirection(settings.value("preferences/rtl", false).toBool() ? Qt::RightToLeft : Qt::LeftToRight);
        for (int tab = 0; tab < tabs.count(); ++tab) {
            auto *editor = static_cast<Document *>(tabs.widget(tab))->source;
            editor->applyFont(codeFont());
            editor->refreshSyntax();
            applyProjectEditorSettings(static_cast<Document *>(tabs.widget(tab)));
            static_cast<Document *>(tabs.widget(tab))->syncViewFonts();
            applyLanguageAppearance(static_cast<Document *>(tabs.widget(tab)));
        }
    }

QFont Window::codeFont() const {
        QFont fallback("Fira Code", 14);
        if (!QFontDatabase::families().contains("Fira Code")) {
            fallback = QFontDatabase::systemFont(QFontDatabase::FixedFont);
            fallback.setPointSize(14);
        }
        auto font = QSettings().value("preferences/editorFont", fallback).value<QFont>();
        auto families = font.families();
        for (const auto &key : {"editor/arabicFont", "editor/symbolFont"}) {
            const auto name = QSettings().value(key).toString(); if (!name.isEmpty() && !families.contains(name)) families.append(name);
        }
        font.setFamilies(families);
        font.setLetterSpacing(QFont::AbsoluteSpacing, qBound(-1.0, QSettings().value("editor/letterSpacing", 0).toDouble(), 8.0));
        return font;
    }

void Window::zoomUi(int step) {
        QSettings settings;
        const auto previous = settings.value("preferences/uiZoom", 0).toInt();
        settings.setValue("preferences/uiZoom", step ? qBound(-5, previous + step, 12) : 0);
        applyAppearance();
    }

void Window::preferences() {
        QSettings settings;
        QDialog dialog(this);
        dialog.setWindowTitle(tr("MyEd Preferences"));
        dialog.resize(650, 640);
        auto *layout = new QVBoxLayout(&dialog);
        auto *advanced = new QPushButton(tr("Search All Registered Settings / Profiles…"),&dialog);layout->addWidget(advanced);connect(advanced,&QPushButton::clicked,&dialog,[this]{settingsCenter();});
        auto *categories = new QTabWidget(&dialog);
        layout->addWidget(categories);
        const auto makePage = [categories](const QString &name) {
            auto *scroll = new QScrollArea(categories);
            scroll->setWidgetResizable(true);
            auto *page = new QWidget;
            auto *form = new QFormLayout(page);
            scroll->setWidget(page);
            categories->addTab(scroll, name);
            return form;
        };
        auto *appearance = makePage(tr("Appearance"));
        auto *editorPage = makePage(tr("Editor"));
        auto *completionPage = makePage(tr("Completion"));
        auto *terminalPage = makePage(tr("Terminal"));
        auto *form = appearance;
        auto *theme = new QComboBox(&dialog);
        theme->addItem(tr("Follow system (default)"), "System");
        theme->addItem(tr("Light"), "Light");
        theme->addItem(tr("Dark"), "Dark");
        theme->setCurrentIndex(qMax(0, theme->findData(settings.value("preferences/theme", "System"))));
        form->addRow(tr("Theme"), theme);
        auto *style = new QComboBox(&dialog);
        style->addItem(tr("Automatic (Fusion)"), "");
        for (const auto &name : QStyleFactory::keys()) style->addItem(name, name);
        style->setCurrentIndex(qMax(0, style->findData(settings.value("preferences/style", ""))));
        form->addRow(tr("Widget style"), style);
        auto *rtl = new QCheckBox(tr("Mirror interface right to left"), &dialog);
        rtl->setChecked(settings.value("preferences/rtl", false).toBool());
        form->addRow(rtl);
        auto *uiSize = new QSpinBox(&dialog);
        uiSize->setRange(-5, 12);
        uiSize->setValue(settings.value("preferences/uiZoom", 0).toInt());
        form->addRow(tr("Interface font adjustment"), uiSize);
        form = editorPage;
        auto *historyLimit = new QSpinBox(&dialog);
        historyLimit->setRange(1, 10000);
        historyLimit->setValue(settings.value("editor/historyLimit", 20).toInt());
        form->addRow(tr("Undo / Redo history limit"), historyLimit);
        auto *indentSize = new QSpinBox(&dialog);
        indentSize->setRange(1, 8);
        indentSize->setValue(settings.value("editor/indentWidth", 4).toInt());
        form->addRow(tr("Indent width"), indentSize);
        auto *indentSpaces = new QCheckBox(tr("Insert spaces instead of tabs"), &dialog);
        indentSpaces->setChecked(settings.value("editor/indentSpaces", true).toBool());
        form->addRow(indentSpaces);
        auto *indentAuto = new QCheckBox(tr("Auto-indent on Enter"), &dialog);
        indentAuto->setChecked(settings.value("editor/autoIndent", true).toBool());
        form->addRow(indentAuto);
        auto option = [&](const QString &label, const QString &key, bool defaultValue) {
            auto *box = new QCheckBox(label, &dialog);
            box->setChecked(settings.value(key, defaultValue).toBool());
            form->addRow(box);
            return box;
        };
        auto *snippetSuggestions = option(tr("Suggest snippets for the current language and cursor context"), "editor/snippetSuggestions", true);
        auto *closeMarkup = option(tr("Close HTML/XML tags automatically"), "editor/closeMarkupTags", false);
        auto *colorPreview = option(tr("Show CSS hex color swatches in the gutter"), "editor/cssColorPreview", true);
        auto *pairParens = option(tr("Close parentheses () automatically"), "editor/pairParens", false);
        auto *pairSquares = option(tr("Close square brackets [] automatically"), "editor/pairSquares", false);
        auto *pairBraces = option(tr("Close braces {} automatically"), "editor/pairBraces", false);
        auto *braceIndent = option(tr("Indent inside brace blocks and dedent on closing brace"), "editor/braceIndent", true);
        form = appearance;
        auto *restoreBeforeShow = option(tr("Restore layout before showing the window"), "startup/layoutBeforeShow", true);
        auto *restoreEditors = option(tr("Restore last session on startup"), "startup/restoreEditors", true);
        form = editorPage;
        auto *braceStyle = new QComboBox(&dialog);
        braceStyle->addItem(tr("Same line (K&R / Java)"), "asTyped");
        braceStyle->addItem(tr("New line for block headers (Allman)"), "allman");
        braceStyle->setCurrentIndex(qMax(0, braceStyle->findData(settings.value("editor/braceStyle", "asTyped"))));
        form->addRow(tr("Opening brace placement"), braceStyle);
        auto *indentDedent = new QCheckBox(tr("Python: dedent on Enter from an indented blank line"), &dialog);
        indentDedent->setChecked(settings.value("editor/pythonBlankDedent", true).toBool());
        form->addRow(indentDedent);
        form = completionPage;
        auto *autoCompletion = new QCheckBox(tr("Show suggestions while typing"), &dialog);
        autoCompletion->setChecked(settings.value("editor/automaticCompletion", true).toBool());
        form->addRow(autoCompletion);
        auto completionOption = [&](const QString &label, const QString &key) {
            auto *box = new QCheckBox(label, &dialog);
            box->setChecked(settings.value(key, true).toBool());
            form->addRow(box);
            return box;
        };
        auto *completionDocs = completionOption(tr("Documentation beside suggestions"), "editor/completionDocs");
        auto *symbolHover = completionOption(tr("Show information when hovering over symbols"), "editor/symbolHover");
        auto *selectFirst = completionOption(tr("Select first suggestion automatically"), "editor/selectFirstCompletion");
        auto *keywordCompletion = completionOption(tr("Suggest language keywords"), "editor/keywordCompletion");
        auto *wordCompletion = completionOption(tr("Suggest words from the current document"), "editor/wordCompletion");
        auto *completionChars = new QSpinBox(&dialog);
        completionChars->setRange(1, 3);
        completionChars->setValue(settings.value("editor/completionChars", 2).toInt());
        form->addRow(tr("Minimum characters for suggestions"), completionChars);
        QFont editor = codeFont();
        QFont terminalFont = TerminalPanel::configuredFont();
        QColor terminalText = settings.value("terminal/text").value<QColor>();
        QColor terminalBackground = settings.value("terminal/background").value<QColor>();
        form = terminalPage;
        auto *loadProfile = new QCheckBox(tr("Load PowerShell profile in new sessions"), &dialog);
        loadProfile->setChecked(settings.value("terminal/loadPowerShellProfile", false).toBool());
        form->addRow(loadProfile);
        QFont status = statusBar()->font();
        QColor color = settings.value("preferences/statusColor").value<QColor>();
        auto fontPicker = [&](const QString &label, QFont &font) {
            auto *button = new QPushButton(QString("%1 · %2 pt").arg(font.family()).arg(font.pointSize()), &dialog);
            auto *value = &font;
            connect(button, &QPushButton::clicked, &dialog, [&, button, value] {
                bool accepted;
                const auto chosen = QFontDialog::getFont(&accepted, *value, &dialog);
                if (!accepted) return;
                *value = chosen;
                button->setText(QString("%1 · %2 pt").arg(chosen.family()).arg(chosen.pointSize()));
            });
            form->addRow(label, button);
        };
        form = editorPage;
        fontPicker(tr("Editor font"), editor);
        form = terminalPage;
        fontPicker(tr("Terminal font"), terminalFont);
        auto pickTerminalColor = [&](const QString &label, QColor &value, QPalette::ColorRole role) {
            auto *button = new QPushButton(value.isValid() ? value.name() : tr("Follow theme"), &dialog);
            auto *target = &value;
            connect(button, &QPushButton::clicked, &dialog, [&, button, target, role] {
                const auto chosen = QColorDialog::getColor(
                    target->isValid() ? *target : qApp->palette().color(role), &dialog);
                if (!chosen.isValid()) return;
                *target = chosen;
                button->setText(chosen.name());
            });
            form->addRow(label, button);
            return button;
        };
        auto *terminalTextButton = pickTerminalColor(tr("Terminal text color"), terminalText, QPalette::Text);
        auto *terminalBackgroundButton = pickTerminalColor(tr("Terminal background"), terminalBackground, QPalette::Base);
        auto *resetTerminal = new QPushButton(tr("Reset terminal colors"), &dialog);
        connect(resetTerminal, &QPushButton::clicked, &dialog, [&] {
            terminalText = QColor();
            terminalBackground = QColor();
            terminalTextButton->setText(tr("Follow theme"));
            terminalBackgroundButton->setText(tr("Follow theme"));
        });
        form->addRow(resetTerminal);
        form = appearance;
        fontPicker(tr("Status bar font"), status);
        auto *colorButton = new QPushButton(color.isValid() ? color.name() : tr("Default"), &dialog);
        connect(colorButton, &QPushButton::clicked, &dialog, [&] {
            const auto chosen = QColorDialog::getColor(color.isValid() ? color : palette().color(QPalette::WindowText), &dialog);
            if (chosen.isValid()) { color = chosen; colorButton->setText(color.name()); }
        });
        form->addRow(tr("Status bar text color"), colorButton);
        auto *resetColor = new QPushButton(tr("Reset status color"), &dialog);
        connect(resetColor, &QPushButton::clicked, &dialog, [&] { color = QColor(); colorButton->setText(tr("Default")); });
        form->addRow(resetColor);
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
        layout->addWidget(buttons);
        connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        if (dialog.exec() != QDialog::Accepted) return;
        settings.setValue("preferences/theme", theme->currentData());
        settings.setValue("preferences/style", style->currentData());
        settings.setValue("preferences/rtl", rtl->isChecked());
        settings.setValue("preferences/uiZoom", uiSize->value());
        settings.setValue("preferences/editorFont", editor);
        settings.setValue("editor/automaticCompletion", autoCompletion->isChecked());
        settings.setValue("editor/completionDocs", completionDocs->isChecked());
        settings.setValue("editor/symbolHover", symbolHover->isChecked());
        settings.setValue("editor/selectFirstCompletion", selectFirst->isChecked());
        settings.setValue("editor/keywordCompletion", keywordCompletion->isChecked());
        settings.setValue("editor/wordCompletion", wordCompletion->isChecked());
        settings.setValue("editor/completionChars", completionChars->value());
        settings.setValue("editor/historyLimit", historyLimit->value());
        settings.setValue("editor/indentWidth", indentSize->value());
        settings.setValue("editor/indentSpaces", indentSpaces->isChecked());
        settings.setValue("editor/snippetSuggestions", snippetSuggestions->isChecked());
        settings.setValue("editor/closeMarkupTags", closeMarkup->isChecked());
        settings.setValue("editor/cssColorPreview", colorPreview->isChecked());
        settings.setValue("editor/pairParens", pairParens->isChecked());
        settings.setValue("editor/pairSquares", pairSquares->isChecked());
        settings.setValue("editor/pairBraces", pairBraces->isChecked());
        settings.setValue("editor/braceIndent", braceIndent->isChecked());
        settings.setValue("editor/braceStyle", braceStyle->currentData());
        settings.setValue("startup/layoutBeforeShow", restoreBeforeShow->isChecked());
        settings.setValue("startup/restoreEditors", restoreEditors->isChecked());
        settings.setValue("editor/autoIndent", indentAuto->isChecked());
        settings.setValue("editor/pythonBlankDedent", indentDedent->isChecked());
        settings.setValue("terminal/font", terminalFont);
        settings.setValue("terminal/text", terminalText);
        settings.setValue("terminal/background", terminalBackground);
        settings.setValue("terminal/loadPowerShellProfile", loadProfile->isChecked());
        settings.setValue("preferences/statusFont", status);
        settings.setValue("preferences/statusColor", color);
        applyStyle();
        applyAppearance();
    }

void Window::applyStyle() {
        auto style = QSettings().value("preferences/style").toString();
        if (!style.isEmpty()) QApplication::setStyle(style);
        else QApplication::setStyle("Fusion");
        defaultPalette = qApp->style()->standardPalette();
    }
