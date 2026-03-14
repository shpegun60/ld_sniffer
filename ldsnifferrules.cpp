#include "ldsnifferrules.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>

#include <algorithm>

namespace
{
QString runtimeDataDirPath()
{
    QString path = QCoreApplication::applicationDirPath();
    if (path.isEmpty())
        path = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (path.isEmpty())
        path = QDir::currentPath();

    QDir().mkpath(path);
    return path;
}

QStringList normalizeEntries(const QStringList &values, bool suffixMode)
{
    QStringList normalized;
    for (QString value : values) {
        value = value.trimmed();
        if (suffixMode && value.startsWith(QLatin1Char('.')))
            value.remove(0, 1);
        if (suffixMode)
            value = value.toLower();
        if (!value.isEmpty())
            normalized.append(value);
    }

    normalized.removeDuplicates();
    std::sort(normalized.begin(), normalized.end(), [](const QString &left, const QString &right) {
        return QString::compare(left, right, Qt::CaseInsensitive) < 0;
    });
    return normalized;
}

QStringList mergedEntries(const QStringList &defaults,
                          const QStringList &custom,
                          bool suffixMode)
{
    QStringList merged = normalizeEntries(defaults, suffixMode);
    const QStringList normalizedCustom = normalizeEntries(custom, suffixMode);
    for (const QString &value : normalizedCustom) {
        if (!merged.contains(value, suffixMode ? Qt::CaseInsensitive : Qt::CaseSensitive))
            merged.append(value);
    }

    std::sort(merged.begin(), merged.end(), [](const QString &left, const QString &right) {
        return QString::compare(left, right, Qt::CaseInsensitive) < 0;
    });
    return merged;
}

QStringList normalizedCustomOnly(const QStringList &custom,
                                 const QStringList &defaults,
                                 bool suffixMode)
{
    const QStringList normalizedDefaults = normalizeEntries(defaults, suffixMode);
    QStringList normalizedCustom = normalizeEntries(custom, suffixMode);
    normalizedCustom.erase(std::remove_if(normalizedCustom.begin(),
                                          normalizedCustom.end(),
                                          [&](const QString &value) {
                                              return normalizedDefaults.contains(
                                                  value,
                                                  suffixMode ? Qt::CaseInsensitive
                                                             : Qt::CaseSensitive);
                                          }),
                           normalizedCustom.end());
    return normalizedCustom;
}

QJsonArray toJsonArray(const QStringList &values)
{
    QJsonArray array;
    for (const QString &value : values)
        array.append(value);
    return array;
}

QStringList parseStringArray(const QJsonObject &object, const QString &key)
{
    const QJsonValue value = object.value(key);
    if (!value.isArray())
        return {};

    QStringList result;
    const QJsonArray array = value.toArray();
    for (const QJsonValue &entry : array) {
        if (entry.isString())
            result.append(entry.toString());
    }
    return result;
}

QJsonObject defaultsSnapshotObject()
{
    QJsonObject object;
    object.insert(QStringLiteral("commonFileSuffixes"),
                  toJsonArray(LdSnifferRules::builtInFileSuffixes()));
    object.insert(QStringLiteral("handledOutputOptions"),
                  toJsonArray(LdSnifferRules::builtInHandledOutputOptions()));
    object.insert(QStringLiteral("knownInputOrSearchOptions"),
                  toJsonArray(LdSnifferRules::builtInKnownInputOrSearchOptions()));
    object.insert(QStringLiteral("handledOutputPrefixes"),
                  toJsonArray(LdSnifferRules::builtInHandledOutputPrefixes()));
    return object;
}

QJsonObject customObjectForRules(const LdSnifferRules &rules)
{
    QJsonObject object;
    object.insert(QStringLiteral("commonFileSuffixes"),
                  toJsonArray(rules.customFileSuffixes));
    object.insert(QStringLiteral("handledOutputOptions"),
                  toJsonArray(rules.customHandledOutputOptions));
    object.insert(QStringLiteral("knownInputOrSearchOptions"),
                  toJsonArray(rules.customKnownInputOrSearchOptions));
    object.insert(QStringLiteral("handledOutputPrefixes"),
                  toJsonArray(rules.customHandledOutputPrefixes));
    return object;
}

LdSnifferRules rulesFromCustomObject(const QJsonObject &customObject)
{
    LdSnifferRules rules;
    rules.customFileSuffixes =
        parseStringArray(customObject, QStringLiteral("commonFileSuffixes"));
    rules.customHandledOutputOptions =
        parseStringArray(customObject, QStringLiteral("handledOutputOptions"));
    rules.customKnownInputOrSearchOptions =
        parseStringArray(customObject, QStringLiteral("knownInputOrSearchOptions"));
    rules.customHandledOutputPrefixes =
        parseStringArray(customObject, QStringLiteral("handledOutputPrefixes"));
    rules.normalize();
    return rules;
}

LdSnifferRules rulesFromLegacyMergedObject(const QJsonObject &object)
{
    LdSnifferRules rules;
    rules.customFileSuffixes = normalizedCustomOnly(
        parseStringArray(object, QStringLiteral("commonFileSuffixes")),
        LdSnifferRules::builtInFileSuffixes(),
        true);
    rules.customHandledOutputOptions = normalizedCustomOnly(
        parseStringArray(object, QStringLiteral("handledOutputOptions")),
        LdSnifferRules::builtInHandledOutputOptions(),
        false);
    rules.customKnownInputOrSearchOptions = normalizedCustomOnly(
        parseStringArray(object, QStringLiteral("knownInputOrSearchOptions")),
        LdSnifferRules::builtInKnownInputOrSearchOptions(),
        false);
    rules.customHandledOutputPrefixes = normalizedCustomOnly(
        parseStringArray(object, QStringLiteral("handledOutputPrefixes")),
        LdSnifferRules::builtInHandledOutputPrefixes(),
        false);
    rules.normalize();
    return rules;
}
} // namespace

int LdSnifferRules::schemaVersion()
{
    return 1;
}

QString LdSnifferRules::rulesFilePath()
{
    return QDir(runtimeDataDirPath()).filePath(QStringLiteral("ld_sniffer_rules.json"));
}

QStringList LdSnifferRules::builtInFileSuffixes()
{
    return normalizeEntries(
        {QStringLiteral("a"),   QStringLiteral("axf"), QStringLiteral("bin"),
         QStringLiteral("cmd"), QStringLiteral("d"),   QStringLiteral("def"),
         QStringLiteral("dep"), QStringLiteral("dll"), QStringLiteral("elf"),
         QStringLiteral("exe"), QStringLiteral("hex"), QStringLiteral("implib"),
         QStringLiteral("json"), QStringLiteral("ld"), QStringLiteral("lds"),
         QStringLiteral("lib"), QStringLiteral("list"), QStringLiteral("map"),
         QStringLiteral("o"),   QStringLiteral("obj"), QStringLiteral("out"),
         QStringLiteral("pdb"), QStringLiteral("res"), QStringLiteral("rsp"),
         QStringLiteral("so"),  QStringLiteral("txt")},
        true);
}

QStringList LdSnifferRules::builtInHandledOutputOptions()
{
    return normalizeEntries(
        {QStringLiteral("--dependency-file"),
         QStringLiteral("--dump-script-json"),
         QStringLiteral("--out-implib"),
         QStringLiteral("--output-def")},
        false);
}

QStringList LdSnifferRules::builtInKnownInputOrSearchOptions()
{
    return normalizeEntries(
        {QStringLiteral("--audit"),
         QStringLiteral("--auxiliary"),
         QStringLiteral("--default-script"),
         QStringLiteral("--depaudit"),
         QStringLiteral("--dynamic-linker"),
         QStringLiteral("--dynamic-list"),
         QStringLiteral("--export-dynamic-symbol-list"),
         QStringLiteral("--filter"),
         QStringLiteral("--in-implib"),
         QStringLiteral("--just-symbols"),
         QStringLiteral("--library-path"),
         QStringLiteral("--mri-script"),
         QStringLiteral("--oformat"),
         QStringLiteral("--plugin"),
         QStringLiteral("--retain-symbols-file"),
         QStringLiteral("--script"),
         QStringLiteral("--section-ordering-file"),
         QStringLiteral("--sysroot"),
         QStringLiteral("--version-script")},
        false);
}

QStringList LdSnifferRules::builtInHandledOutputPrefixes()
{
    return normalizeEntries({QStringLiteral("-plugin-opt=-fresolution=")}, false);
}

QStringList LdSnifferRules::effectiveFileSuffixes() const
{
    return mergedEntries(builtInFileSuffixes(), customFileSuffixes, true);
}

QStringList LdSnifferRules::effectiveHandledOutputOptions() const
{
    return mergedEntries(builtInHandledOutputOptions(), customHandledOutputOptions, false);
}

QStringList LdSnifferRules::effectiveKnownInputOrSearchOptions() const
{
    return mergedEntries(builtInKnownInputOrSearchOptions(),
                         customKnownInputOrSearchOptions,
                         false);
}

QStringList LdSnifferRules::effectiveHandledOutputPrefixes() const
{
    return mergedEntries(builtInHandledOutputPrefixes(), customHandledOutputPrefixes, false);
}

QStringList LdSnifferRules::rewritableHandledOutputOptions() const
{
    QStringList options = effectiveHandledOutputOptions();
    options.removeAll(QStringLiteral("--dump-script-json"));
    return options;
}

void LdSnifferRules::normalize()
{
    customFileSuffixes = normalizedCustomOnly(customFileSuffixes, builtInFileSuffixes(), true);
    customHandledOutputOptions =
        normalizedCustomOnly(customHandledOutputOptions, builtInHandledOutputOptions(), false);
    customKnownInputOrSearchOptions = normalizedCustomOnly(customKnownInputOrSearchOptions,
                                                           builtInKnownInputOrSearchOptions(),
                                                           false);
    customHandledOutputPrefixes =
        normalizedCustomOnly(customHandledOutputPrefixes, builtInHandledOutputPrefixes(), false);
}

LdSnifferRules LdSnifferRules::load(QString *warning, bool *createdFile)
{
    if (warning != nullptr)
        warning->clear();
    if (createdFile != nullptr)
        *createdFile = false;

    QFile file(rulesFilePath());
    if (!file.exists()) {
        LdSnifferRules rules;
        rules.normalize();
        QString saveError;
        if (!rules.save(&saveError)) {
            if (warning != nullptr)
                *warning = saveError;
        } else if (createdFile != nullptr) {
            *createdFile = true;
        }
        return rules;
    }

    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        if (warning != nullptr) {
            *warning = QObject::tr("Cannot read rules file '%1': %2.")
                           .arg(rulesFilePath(), file.errorString());
        }
        return {};
    }

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);
    file.close();
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        if (warning != nullptr) {
            *warning = QObject::tr("Rules file '%1' is invalid JSON: %2.")
                           .arg(rulesFilePath(), parseError.errorString());
        }
        return {};
    }

    const QJsonObject root = document.object();
    if (root.contains(QStringLiteral("custom")) && root.value(QStringLiteral("custom")).isObject())
        return rulesFromCustomObject(root.value(QStringLiteral("custom")).toObject());

    return rulesFromLegacyMergedObject(root);
}

bool LdSnifferRules::save(QString *error) const
{
    if (error != nullptr)
        error->clear();

    LdSnifferRules normalized = *this;
    normalized.normalize();

    QJsonObject root;
    root.insert(QStringLiteral("version"), schemaVersion());
    root.insert(QStringLiteral("defaults"), defaultsSnapshotObject());
    root.insert(QStringLiteral("custom"), customObjectForRules(normalized));

    QSaveFile file(rulesFilePath());
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        if (error != nullptr) {
            *error = QObject::tr("Cannot write rules file '%1': %2.")
                         .arg(rulesFilePath(), file.errorString());
        }
        return false;
    }

    const QJsonDocument document(root);
    file.write(document.toJson(QJsonDocument::Indented));
    if (!file.commit()) {
        if (error != nullptr) {
            *error = QObject::tr("Cannot finalize rules file '%1': %2.")
                         .arg(rulesFilePath(), file.errorString());
        }
        return false;
    }

    return true;
}
