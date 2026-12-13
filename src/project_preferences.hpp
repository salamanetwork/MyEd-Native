#pragma once
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QFile>
#include <QDir>
#include <QSettings>
#include <QMap>
#include <QProcessEnvironment>
#include <QRegularExpression>

namespace ProjectPreferences {
inline QString key(const QString &root) { return "projectPreferences/" + QString::fromLatin1(root.toUtf8().toHex()); }
inline QString path(const QString &root) { return QDir(root).filePath(".myed/project.json"); }
inline bool validate(const QJsonObject &object, QString &error) {
    if (object.value("schemaVersion").toInt() != 1) { error = "Unsupported project settings schema."; return false; }
    const auto toolchain = object.value("toolchain").toObject();
    if ((!object.value("toolchain").isUndefined() && !object.value("toolchain").isObject()) ||
        (!toolchain.value("program").isUndefined() && !toolchain.value("program").isString())) { error = "Invalid toolchain."; return false; }
    const auto arguments = toolchain.value("arguments");
    if (!arguments.isUndefined() && !arguments.isArray()) { error = "Arguments must be an array of strings."; return false; }
    if (arguments.toArray().size() > 128 || toolchain.value("program").toString().size() > 4096) { error = "Toolchain settings exceed limits."; return false; }
    for (const auto &argument : arguments.toArray()) if (!argument.isString() || argument.toString().size() > 8192) { error = "Invalid toolchain argument."; return false; }
    const auto tasks = object.value("tasks").toObject();
    if (!object.value("tasks").isUndefined() && !object.value("tasks").isObject()) { error = "Invalid tasks object."; return false; }
    for (const auto &name : {"run", "build"}) if (!tasks.value(name).isUndefined() && (!tasks.value(name).isString() || tasks.value(name).toString().size() > 16384)) { error = "Invalid task command."; return false; }
    const auto named = tasks.value("named");
    if (!named.isUndefined() && !named.isObject()) { error = "Named tasks must be an object."; return false; }
    if (named.toObject().size() > 100) { error = "At most 100 named tasks are supported."; return false; }
    for (const auto &value : named.toObject()) if (!value.isString() || value.toString().size() > 16384) { error = "Invalid named task."; return false; }
    error.clear(); return true;
}
inline QJsonObject load(const QString &root, QString &error) {
    QFile input(path(root));
    if (!input.exists()) { error.clear(); return {{"schemaVersion", 1}}; }
    if (!input.open(QIODevice::ReadOnly) || input.size() > 1024 * 1024) { error = "Could not read project settings, or file exceeds 1 MiB."; return {}; }
    QJsonParseError parse;
    const auto doc = QJsonDocument::fromJson(input.readAll(), &parse);
    if (parse.error != QJsonParseError::NoError || !doc.isObject() || !validate(doc.object(), error)) {
        if (error.isEmpty()) error = parse.errorString(); return {};
    }
    return doc.object();
}
inline QJsonObject effective(const QString &root, QString &error) {
    auto object = load(root, error); if (!error.isEmpty()) return {};
    QSettings settings;
    const auto local = settings.value(key(root)).toMap();
    if (local.contains("program")) object.insert("toolchain", QJsonObject{{"program", local.value("program").toString()},
        {"arguments", QJsonArray::fromStringList(local.value("arguments").toStringList())}});
    auto tasks = object.value("tasks").toObject();
    const auto prefix = "projectTasks/" + QString::fromLatin1(root.toUtf8().toHex()) + '/';
    for (const auto &name : {"run", "build", "named"}) if (settings.contains(prefix + name)) tasks.insert(name, QJsonValue::fromVariant(settings.value(prefix + name)));
    object.insert("tasks", tasks); return object;
}
inline QString virtualEnvironment(const QString &root) { return QSettings().value(key(root) + "/venv").toString(); }
inline QProcessEnvironment environment(const QString &root) {
    auto result = QProcessEnvironment::systemEnvironment();
    if (root.isEmpty()) return result;
    const auto local = QSettings().value(key(root)).toMap();
    const auto wsl=QSettings().value("wsl/"+QString::fromUtf8(root.toUtf8().toHex())).toMap();if(wsl.value("enabled").toBool()){result.insert("MYED_WSL_ROOT",wsl.value("linuxRoot").toString());result.insert("MYED_WSL_DISTRO",wsl.value("distribution").toString());}
    const auto values = local.value("environment").toMap();
    for (auto i = values.cbegin(); i != values.cend(); ++i) result.insert(i.key(), i.value().toString());
    const auto venv = virtualEnvironment(root);
    if (!venv.isEmpty()) {
#ifdef Q_OS_WIN
        const auto bin = QDir(venv).filePath("Scripts");
#else
        const auto bin = QDir(venv).filePath("bin");
#endif
        result.insert("VIRTUAL_ENV", venv); result.insert("PATH", bin + QDir::listSeparator() + result.value("PATH"));
    }
    result.insert("MYED_PROJECT_DIR", root);
    QString ignored; const auto program = effective(root, ignored).value("toolchain").toObject().value("program").toString();
    if (!program.isEmpty()) result.insert("MYED_TOOLCHAIN", program);
    return result;
}
inline QMap<QString, QString> flattened(const QJsonValue &value, const QString &path = {}) {
    QMap<QString, QString> result;
    if (value.isObject()) {
        const auto object = value.toObject();
        for (auto i = object.begin(); i != object.end(); ++i) {
            auto key = i.key(); key.replace("~", "~0"); key.replace("/", "~1");
            result.insert(flattened(i.value(), path + '/' + key));
        }
        if (object.isEmpty()) result.insert(path, "{}");
    } else if (value.isArray()) {
        const auto array = value.toArray();
        for (int i = 0; i < array.size(); ++i) result.insert(flattened(array.at(i), path + '/' + QString::number(i)));
        if (array.isEmpty()) result.insert(path, "[]");
    } else {
        const auto json = QJsonDocument(QJsonArray{value}).toJson(QJsonDocument::Compact); result.insert(path, QString::fromUtf8(json.mid(1, json.size() - 2)));
    }
    return result;
}
inline bool parseEnvironment(const QString &text, QVariantMap &values, QString &error) {
    values.clear();
    if (text.size() > 32768) { error = "Local environment values exceed 32 KiB."; return false; }
    for (const auto &line : text.split('\n')) {
        if (line.trimmed().isEmpty()) continue;
        const int equals = line.indexOf('='); const auto name = line.left(equals).trimmed();
        if (equals < 1 || !QRegularExpression("^[A-Za-z_][A-Za-z0-9_]*$").match(name).hasMatch() || line.size() > 8192) {
            error = "Use NAME=value on each line, with valid environment variable names."; return false;
        }
        if (values.size() >= 128 && !values.contains(name)) { error = "At most 128 local environment overrides are supported."; return false; }
        values.insert(name, line.mid(equals + 1));
    }
    error.clear(); return true;
}
}
