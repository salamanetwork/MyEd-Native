#include "settings_registry.hpp"
#include "window.hpp"
#include "stability.hpp"
#include <QCheckBox>
#include <QColorDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFontDialog>
#include <QFormLayout>
#include <QInputDialog>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QSaveFile>
#include <QSpinBox>
#include <QStatusBar>
#include <QVBoxLayout>

void Window::settingsCenter() {
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Settings Center"));
    dialog.resize(1000, 650);
    QVBoxLayout layout(&dialog);
    QLineEdit search;
    search.setPlaceholderText(tr("Search setting name, value, section or description"));
    layout.addWidget(&search);
    QCheckBox changed(tr("Show modified settings only"));
    layout.addWidget(&changed);
    QTreeWidget rows;
    rows.setHeaderLabels({tr("Setting"), tr("Value"), tr("Default"), tr("Description")});
    rows.setColumnWidth(0, 300);
    layout.addWidget(&rows);
    QSettings settings;
    const auto specs = settingSpecs();
    QVariantMap draft;
    for (const auto &s : specs)
        draft.insert(s.key, settings.value(s.key, s.fallback));
    const auto text = [](const QVariant &v) {
        return v.metaType().id() == QMetaType::QColor ? v.value<QColor>().name(QColor::HexArgb)
                                                      : v.toString();
    };
    const auto refresh = [&] {
        rows.clear();
        for (const auto &s : specs) {
            const auto v = draft.value(s.key);
            if (changed.isChecked() && v == s.fallback)
                continue;
            const auto all = s.key + " " + text(v) + " " + s.note;
            if (!all.contains(search.text(), Qt::CaseInsensitive))
                continue;
            auto *row = new QTreeWidgetItem(&rows, {s.key, text(v), text(s.fallback), s.note});
            row->setData(0, Qt::UserRole, s.key);
        }
    };
    connect(&search, &QLineEdit::textChanged, &dialog, refresh);
    connect(&changed, &QCheckBox::toggled, &dialog, refresh);
    connect(&rows, &QTreeWidget::itemActivated, &dialog, [&](QTreeWidgetItem *row) {
        const auto key = row->data(0, Qt::UserRole).toString();
        auto value = draft.value(key);
        bool ok = false;
        if (value.metaType().id() == QMetaType::Bool)
            value = !value.toBool();
        else if (value.metaType().id() == QMetaType::Int) {
            int n = QInputDialog::getInt(&dialog, tr("Setting"), key, value.toInt(), -10000, 100000, 1, &ok);
            if (!ok)
                return;
            value = n;
        } else if (value.metaType().id() == QMetaType::QColor) {
            auto c = QColorDialog::getColor(value.value<QColor>(), &dialog);
            if (!c.isValid())
                return;
            value = c;
        } else {
            auto v =
                QInputDialog::getText(&dialog, tr("Setting"), key, QLineEdit::Normal, value.toString(), &ok);
            if (!ok)
                return;
            value = v;
        }
        draft[key] = value;
        refresh();
    });
    QHBoxLayout actions;
    layout.addLayout(&actions);
    const auto button = [&](const QString &title, auto fn) {
        auto *b = new QPushButton(title, &dialog);
        actions.addWidget(b);
        connect(b, &QPushButton::clicked, &dialog, fn);
    };
    button(tr("Reset Setting"), [&] {
        if (auto *row = rows.currentItem())
            for (const auto &s : specs)
                if (s.key == row->data(0, Qt::UserRole).toString())
                    draft[s.key] = s.fallback;
        refresh();
    });
    button(tr("Reset Section"), [&] {
        if (auto *row = rows.currentItem()) {
            const auto section = row->data(0, Qt::UserRole).toString().section('/', 0, 0) + "/";
            if (QMessageBox::question(&dialog, tr("Reset Section"), section) != QMessageBox::Yes)
                return;
            for (const auto &s : specs)
                if (s.key.startsWith(section))
                    draft[s.key] = s.fallback;
            refresh();
        }
    });
    const auto snapshot = [&] {
        QJsonObject values;
        for (const auto &s : specs) {
            auto v = draft.value(s.key);
            values.insert(s.key, s.fallback.metaType().id() == QMetaType::QColor
                                     ? QJsonValue(v.value<QColor>().isValid()
                                                      ? v.value<QColor>().name(QColor::HexArgb)
                                                      : QString())
                                     : QJsonValue::fromVariant(v));
        }
        return QJsonObject{{"schemaVersion", 1}, {"values", values}};
    };
    const auto applyImport = [&](const QJsonObject &object) {
        QVariantMap incoming;
        QString error;
        if (!parseSettings(object, incoming, error)) {
            problem(error);
            return;
        }
        QDialog review(&dialog);
        review.setWindowTitle(tr("Preview Settings Changes"));
        review.resize(900, 500);
        QVBoxLayout l(&review);
        QTreeWidget t;
        t.setHeaderLabels({"Setting", "Current", "Imported"});
        l.addWidget(&t);
        for (auto i = incoming.begin(); i != incoming.end(); ++i)
            if (draft.value(i.key()) != i.value())
                new QTreeWidgetItem(&t, {i.key(), text(draft.value(i.key())), text(i.value())});
        QDialogButtonBox b(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        l.addWidget(&b);
        connect(&b, &QDialogButtonBox::accepted, &review, &QDialog::accept);
        connect(&b, &QDialogButtonBox::rejected, &review, &QDialog::reject);
        if (review.exec() == QDialog::Accepted) {
            for (auto i = incoming.begin(); i != incoming.end(); ++i)
                draft[i.key()] = i.value();
            refresh();
        }
    };
    button(tr("Export…"), [&] {
        const auto path = QFileDialog::getSaveFileName(&dialog, tr("Export Settings"), "MyEd-settings.json",
                                                       "JSON (*.json)");
        if (path.isEmpty())
            return;
        QSaveFile f(path);
        const auto bytes = QJsonDocument(snapshot()).toJson();
        if (!f.open(QIODevice::WriteOnly) || f.write(bytes) != bytes.size() || !f.commit())
            problem(f.errorString());
    });
    button(tr("Import…"), [&] {
        const auto path = QFileDialog::getOpenFileName(&dialog, tr("Import Settings"), {}, "JSON (*.json)");
        if (path.isEmpty())
            return;
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly) || f.size() > 512 * 1024) {
            problem(tr("Cannot read bounded settings file"));
            return;
        }
        applyImport(QJsonDocument::fromJson(f.readAll()).object());
    });
    button(tr("Save Profile…"), [&] {
        bool ok;
        const auto name =
            QInputDialog::getText(&dialog, tr("Settings Profile"), tr("Name"), QLineEdit::Normal, {}, &ok);
        if (!ok || name.trimmed().isEmpty() || name.size() > 80)
            return;
        auto profiles = settings.value("settings/profiles").toMap();
        profiles.insert(name, QJsonDocument(snapshot()).toJson(QJsonDocument::Compact));
        settings.setValue("settings/profiles", profiles);
    });
    button(tr("Load Profile…"), [&] {
        const auto profiles = settings.value("settings/profiles").toMap();
        bool ok;
        const auto name = QInputDialog::getItem(&dialog, tr("Settings Profile"), tr("Profile"),
                                                profiles.keys(), 0, false, &ok);
        if (ok)
            applyImport(QJsonDocument::fromJson(profiles.value(name).toByteArray()).object());
    });
    QDialogButtonBox buttons(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    layout.addWidget(&buttons);
    connect(&buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    refresh();
    if (dialog.exec() != QDialog::Accepted)
        return;
    QVariantMap checked;
    QString validation;
    if (!parseSettings(snapshot(), checked, validation)) {
        problem(validation);
        return;
    }
    QString backupError;if(Stability::backupSettings(&backupError).isEmpty()){problem(backupError);return;}
    for (const auto &s : specs) {
        if (draft.value(s.key) == s.fallback)
            settings.remove(s.key);
        else
            settings.setValue(s.key, draft.value(s.key));
    }
    settings.sync();
    indexRoot.clear();indexWorkspace();
    applyAppearance();
    tree.setColumnHidden(1, !settings.value("explorer/showSize", true).toBool());
    tree.sortByColumn(qBound(0, settings.value("explorer/sortColumn", 0).toInt(), 3),
                      settings.value("explorer/sortDescending", false).toBool() ? Qt::DescendingOrder
                                                                                : Qt::AscendingOrder);
}
void Window::themeEditor() {
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Live Theme and Syntax Colors"));
    QFormLayout form(&dialog);
    QSettings s;
    QVariantMap previous;
    QStringList keys{"ui/customPalette", "ui/windowColor",  "ui/baseColor", "ui/textColor",
                     "ui/buttonColor",   "ui/accentColor",  "syntax/key",   "syntax/value",
                     "syntax/comment",   "syntax/function", "syntax/number"};
    QSet<QString> existed;
    for (const auto &key : keys) {
        if (s.contains(key))
            existed.insert(key);
        previous[key] = s.value(key);
    }
    for (const auto &spec : settingSpecs()) {
        if (!keys.contains(spec.key) || spec.key == "ui/customPalette")
            continue;
        auto *button = new QPushButton(spec.note, &dialog);
        form.addRow(spec.key, button);
        connect(button, &QPushButton::clicked, &dialog, [&, spec] {
            const auto color =
                QColorDialog::getColor(s.value(spec.key, spec.fallback).value<QColor>(), &dialog);
            if (!color.isValid())
                return;
            s.setValue(spec.key, color);
            if (spec.key.startsWith("ui/"))
                s.setValue("ui/customPalette", true);
            applyAppearance();
        });
    }
    QDialogButtonBox buttons(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    form.addRow(&buttons);
    connect(&buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted) {
        for (const auto &key : keys) {
            if (existed.contains(key))
                s.setValue(key, previous.value(key));
            else
                s.remove(key);
        }
        applyAppearance();
    }
}
void Window::languageAppearance() {
    const auto language = current() ? current()->language : QString("Text");
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Appearance for %1").arg(language));
    QFormLayout form(&dialog);
    const auto key = "languageAppearance/" + language;
    const auto old = QSettings().value(key).toMap();
    QCheckBox enabled(tr("Override global appearance"));
    enabled.setChecked(old.value("enabled", false).toBool());
    form.addRow(&enabled);
    QFont font = old.value("font", codeFont()).value<QFont>();
    QPushButton pick(tr("Choose Font…"));
    form.addRow(&pick);
    connect(&pick, &QPushButton::clicked, &dialog, [&] {
        bool ok;
        const auto f = QFontDialog::getFont(&ok, font, &dialog);
        if (ok)
            font = f;
    });
    QSpinBox line, lineSpacing;
    line.setRange(100, 250);
    line.setValue(old.value("height", 100).toInt());
    lineSpacing.setRange(-2, 10);
    lineSpacing.setValue(old.value("spacing", 0).toInt());
    form.addRow(tr("Line height %"), &line);
    form.addRow(tr("Letter spacing px"), &lineSpacing);
    QCheckBox wrap(tr("Wrap long lines"));
    wrap.setChecked(old.value("wrap", false).toBool());
    form.addRow(&wrap);
    QDialogButtonBox buttons(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    form.addRow(&buttons);
    connect(&buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted)
        return;
    QSettings().setValue(key, QVariantMap{{"enabled", enabled.isChecked()},
                                          {"font", font},
                                          {"height", line.value()},
                                          {"spacing", lineSpacing.value()},
                                          {"wrap", wrap.isChecked()}});
    applyAppearance();
}
void Window::applyLanguageAppearance(Document *doc) {
    if (!doc)
        return;
    doc->source->applyFont(codeFont());
    applyProjectEditorSettings(doc);
    const auto map = QSettings().value("languageAppearance/" + doc->language).toMap();
    if (!map.value("enabled").toBool()) {
        if (doc->property("myedLanguageOverrideApplied").toBool()) {
            doc->source->setLineWrapMode(QSettings().value("editor/readingMode", false).toBool()
                                             ? QPlainTextEdit::WidgetWidth
                                             : QPlainTextEdit::NoWrap);
            doc->setProperty("myedLanguageOverrideApplied", false);
        }
        return;
    }
    doc->setProperty("myedLanguageOverrideApplied", true);
    QFont font = map.value("font", codeFont()).value<QFont>();
    font.setLetterSpacing(QFont::AbsoluteSpacing, map.value("spacing", 0).toDouble());
    doc->source->applyFont(font);
    applyProjectEditorSettings(doc);
    doc->source->setLineWrapMode(map.value("wrap").toBool() ? QPlainTextEdit::WidgetWidth
                                                            : QPlainTextEdit::NoWrap);
    static_cast<SpacedPlainLayout *>(doc->source->document()->documentLayout())
        ->setHeightPercent(qBound(100, map.value("height", 100).toInt(), 250));
    doc->syncViewFonts();
}
