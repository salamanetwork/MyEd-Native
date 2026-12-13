#include "completion_policy.hpp"
#include "window.hpp"
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>

void Window::completionPreferences() {
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Completion Settings by Language"));
    QFormLayout layout(&dialog);
    QComboBox language;
    QStringList names = languageServerPresets().keys();
    for (const auto &syntax : additionalBuiltInSyntax())
        names.append(syntax.name);
    if (current())
        names.append(current()->language);
    names.removeDuplicates();
    names.sort();
    language.addItems(names);
    if (current())
        language.setCurrentText(current()->language);
    layout.addRow(tr("Language"), &language);
    QSpinBox delay, limit;
    delay.setRange(0, 1000);
    delay.setSuffix(" ms");
    limit.setRange(20, 500);
    layout.addRow(tr("Delay before server request"), &delay);
    layout.addRow(tr("Maximum suggestions"), &limit);
    QMap<QString, QCheckBox *> checks;
    for (const auto &entry : QList<QPair<QString, QString>>{{"server", tr("Language server")},
                                                            {"snippets", tr("Snippets")},
                                                            {"keywords", tr("Language keywords")},
                                                            {"document", tr("Nearby document words")},
                                                            {"workspace", tr("Workspace index")},
                                                            {"showSources", tr("Show suggestion sources")}}) {
        auto *check = new QCheckBox(entry.second, &dialog);
        checks.insert(entry.first, check);
        layout.addRow(check);
    }
    auto *note = new QLabel(tr("These overrides apply only to the selected language. Global defaults are in "
                               "Settings Center. Existing editor feature switches still apply."));
    note->setWordWrap(true);
    layout.addRow(note);
    bool inherit = false;
    const auto load = [&] {
        inherit = false;
        const auto name = language.currentText();
        delay.setValue(completionDelay(name));
        limit.setValue(completionLimit(name));
        for (auto i = checks.cbegin(); i != checks.cend(); ++i)
            i.value()->setChecked(completionOption(i.key(), name, i.key() != "showSources").toBool());
    };
    QDialogButtonBox buttons(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    auto *reset = buttons.addButton(tr("Use Global Defaults"), QDialogButtonBox::ActionRole);
    layout.addRow(&buttons);
    connect(reset, &QPushButton::clicked, &dialog, [&] {
        QSettings s;
        delay.setValue(s.value("completion/delayMs", 20).toInt());
        limit.setValue(s.value("completion/resultLimit", 100).toInt());
        for (auto i = checks.cbegin(); i != checks.cend(); ++i)
            i.value()->setChecked(s.value("completion/" + i.key(), i.key() != "showSources").toBool());
        inherit = true;
    });
    const auto edited = [&] {
        inherit = false;
    };
    connect(&delay, &QSpinBox::valueChanged, &dialog, edited);
    connect(&limit, &QSpinBox::valueChanged, &dialog, edited);
    for (auto *check : checks)
        connect(check, &QCheckBox::clicked, &dialog, edited);
    connect(&language, &QComboBox::currentTextChanged, &dialog, load);
    connect(&buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    load();
    if (dialog.exec() != QDialog::Accepted)
        return;
    QSettings s;
    const auto prefix = "completion/languages/" + language.currentText() + "/";
    if (inherit) {
        s.remove(prefix.left(prefix.size() - 1));
        return;
    }
    s.setValue(prefix + "delayMs", delay.value());
    s.setValue(prefix + "resultLimit", limit.value());
    for (auto i = checks.cbegin(); i != checks.cend(); ++i)
        s.setValue(prefix + i.key(), i.value()->isChecked());
}
