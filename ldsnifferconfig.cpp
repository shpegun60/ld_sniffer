#include "ldsnifferconfig.h"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>

#include <algorithm>
#include <memory>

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

QString bestExistingPath(const QStringList &paths)
{
    for (const QString &path : paths) {
        if (QFileInfo::exists(path))
            return QDir::cleanPath(path);
    }

    return QString();
}

QStringList sortedMatchesForFile(const QString &searchRoot,
                                 const QString &fileName,
                                 const QString &pathNeedle)
{
    if (searchRoot.isEmpty())
        return {};

    QStringList matches;
    const QString pluginNeedle =
        QStringLiteral("com.st.stm32cube.ide.mcu.externaltools.gnu-tools-for-stm32.");

    QDirIterator it(searchRoot,
                    QStringList() << fileName,
                    QDir::Files,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString candidate = QDir::cleanPath(it.next());
        if (candidate.contains(pluginNeedle, Qt::CaseInsensitive)
            && candidate.contains(pathNeedle, Qt::CaseInsensitive)) {
            matches.append(candidate);
        }
    }

    std::sort(matches.begin(), matches.end(), std::greater<QString>());
    return matches;
}

LdSnifferDetectedLinkers detectLinkersInDirectory(const QString &directoryPath)
{
    const QString cleanedDirectory = QDir::cleanPath(directoryPath);
    LdSnifferDetectedLinkers detected;
    if (cleanedDirectory.isEmpty() || !QFileInfo::exists(cleanedDirectory)
        || !QFileInfo(cleanedDirectory).isDir()) {
        return detected;
    }

    const QDir dir(cleanedDirectory);
    const auto resolveIfExists = [&](const QString &fileName) {
        const QString candidate = dir.filePath(fileName);
        return QFileInfo::exists(candidate) ? QDir::cleanPath(candidate) : QString();
    };

    detected.armNoneEabiLdPath = resolveIfExists(QStringLiteral("arm-none-eabi-ld.exe"));
    detected.armNoneEabiLdBfdPath =
        resolveIfExists(QStringLiteral("arm-none-eabi-ld.bfd.exe"));
    detected.ldPath = resolveIfExists(QStringLiteral("ld.exe"));
    detected.ldBfdPath = resolveIfExists(QStringLiteral("ld.bfd.exe"));
    return detected;
}

QString normalizedDirectoryLikePath(const QString &path)
{
    const QString cleaned = QDir::cleanPath(path.trimmed());
    if (cleaned.isEmpty())
        return QString();

    const QFileInfo info(cleaned);
    if (info.exists() && info.isFile())
        return QDir::cleanPath(info.absolutePath());

    return cleaned;
}

QString normalizedCubeIdeSearchRoot(const QString &cubeIdePath)
{
    const QString cleaned = QDir::cleanPath(cubeIdePath.trimmed());
    if (cleaned.isEmpty())
        return QString();

    QFileInfo info(cleaned);
    if (!info.exists())
        return QString();

    if (info.isFile())
        info = QFileInfo(info.absolutePath());

    QDir dir(info.absoluteFilePath());
    if (dir.dirName().compare(QStringLiteral("STM32CubeIDE"), Qt::CaseInsensitive) == 0)
        return dir.absolutePath();

    const QString nestedCubeIde = dir.filePath(QStringLiteral("STM32CubeIDE"));
    if (QFileInfo::exists(nestedCubeIde) && QFileInfo(nestedCubeIde).isDir())
        return QDir(nestedCubeIde).absolutePath();

    return dir.absolutePath();
}

QString detectNewestStLinker(const QString &cubeIdePath)
{
    const QString searchRoot = normalizedCubeIdeSearchRoot(cubeIdePath);
    if (searchRoot.isEmpty())
        return QString();

    QStringList matches =
        sortedMatchesForFile(searchRoot,
                             QStringLiteral("arm-none-eabi-ld.exe"),
                             QStringLiteral("/tools/bin/"));
    matches.append(sortedMatchesForFile(searchRoot,
                                        QStringLiteral("arm-none-eabi-ld.bfd.exe"),
                                        QStringLiteral("/tools/bin/")));
    matches.append(sortedMatchesForFile(searchRoot,
                                        QStringLiteral("ld.exe"),
                                        QStringLiteral("/tools/arm-none-eabi/bin/")));
    matches.append(sortedMatchesForFile(searchRoot,
                                        QStringLiteral("ld.bfd.exe"),
                                        QStringLiteral("/tools/arm-none-eabi/bin/")));
    return matches.isEmpty() ? QString() : matches.first();
}

QStringList candidateRepoRoots()
{
    QStringList roots;

    const QString currentPath = QDir::cleanPath(QDir::currentPath());
    if (!currentPath.isEmpty())
        roots.append(currentPath);

    QDir dir(QCoreApplication::applicationDirPath());
    for (int depth = 0; depth < 8 && dir.exists(); ++depth) {
        const QString candidate = QDir::cleanPath(dir.absolutePath());
        if (!candidate.isEmpty())
            roots.append(candidate);

        if (!dir.cdUp())
            break;
    }

    roots.removeDuplicates();
    return roots;
}

QString settingsFilePath()
{
    return QDir(runtimeDataDirPath()).filePath(QStringLiteral("ld_sniffer.ini"));
}

std::unique_ptr<QSettings> createSettings()
{
    return std::make_unique<QSettings>(settingsFilePath(), QSettings::IniFormat);
}

bool linkerSetHasAnyPath(const LdSnifferDetectedLinkers &linkers)
{
    return !linkers.armNoneEabiLdPath.trimmed().isEmpty()
        || !linkers.ldPath.trimmed().isEmpty()
        || !linkers.armNoneEabiLdBfdPath.trimmed().isEmpty()
        || !linkers.ldBfdPath.trimmed().isEmpty();
}
} // namespace

LdSnifferConfig LdSnifferConfig::load()
{
    const auto settings = createSettings();

    auto loadLinkerSet = [&](const QString &armNoneEabiLdKey,
                             const QString &armNoneEabiLdBfdKey,
                             const QString &ldKey,
                             const QString &ldBfdKey) {
        LdSnifferDetectedLinkers linkers;
        linkers.armNoneEabiLdPath = settings->value(armNoneEabiLdKey).toString();
        linkers.armNoneEabiLdBfdPath = settings->value(armNoneEabiLdBfdKey).toString();
        linkers.ldPath = settings->value(ldKey).toString();
        linkers.ldBfdPath = settings->value(ldBfdKey).toString();
        return linkers;
    };

    auto maybeAdoptLegacySinglePath = [](LdSnifferDetectedLinkers *linkers, const QString &path) {
        if (linkers == nullptr || path.trimmed().isEmpty())
            return;

        const QString cleaned = QDir::cleanPath(path.trimmed());
        const QString fileName = QFileInfo(cleaned).fileName().toLower();
        if (fileName == QLatin1String("arm-none-eabi-ld.exe")
            && linkers->armNoneEabiLdPath.isEmpty()) {
            linkers->armNoneEabiLdPath = cleaned;
        } else if (fileName == QLatin1String("arm-none-eabi-ld.bfd.exe")
                   && linkers->armNoneEabiLdBfdPath.isEmpty()) {
            linkers->armNoneEabiLdBfdPath = cleaned;
        } else if (fileName == QLatin1String("ld.bfd.exe") && linkers->ldBfdPath.isEmpty()) {
            linkers->ldBfdPath = cleaned;
        } else if (fileName == QLatin1String("ld.exe") && linkers->ldPath.isEmpty()) {
            linkers->ldPath = cleaned;
        }
    };

    LdSnifferConfig config;
    config.cubeIdePath = settings->value(settingsKeyCubeIdePath()).toString();
    config.patchedLinkerSearchPath =
        normalizedDirectoryLikePath(settings->value(settingsKeyPatchedLinkerSearchPath()).toString());
    config.originalLinkers = loadLinkerSet(settingsKeyOriginalArmNoneEabiLdPath(),
                                           settingsKeyOriginalArmNoneEabiLdBfdPath(),
                                           settingsKeyOriginalLdPath(),
                                           settingsKeyOriginalLdBfdPath());
    config.patchedLinkers = loadLinkerSet(settingsKeyPatchedArmNoneEabiLdPath(),
                                          settingsKeyPatchedArmNoneEabiLdBfdPath(),
                                          settingsKeyPatchedLdPath(),
                                          settingsKeyPatchedLdBfdPath());
    config.mode = static_cast<Mode>(
        settings->value(settingsKeyMode(), static_cast<int>(Mode::OriginalOnly)).toInt());
    config.installLdBfdAlias = settings->value(settingsKeyInstallLdBfdAlias(), true).toBool();

    maybeAdoptLegacySinglePath(&config.originalLinkers,
                               settings->value(QStringLiteral("linkers/originalPath")).toString());
    maybeAdoptLegacySinglePath(&config.patchedLinkers,
                               settings->value(QStringLiteral("linkers/patchedPath")).toString());

    if (linkerSetIsCompleteAndExisting(config.originalLinkers, config.installLdBfdAlias)
        || linkerSetHasAnyPath(config.originalLinkers)) {
        config.originalLinkerSourceState = OriginalLinkerSource::CachedOrExplicitPaths;
    } else {
        config.originalLinkerSourceState = OriginalLinkerSource::Unresolved;
    }

    config.patchedLinkersAutoDetected = false;

    return config;
}

void LdSnifferConfig::save() const
{
    const auto settings = createSettings();
    settings->setValue(settingsKeyCubeIdePath(), cubeIdePath);
    settings->setValue(settingsKeyPatchedLinkerSearchPath(),
                       normalizedDirectoryLikePath(patchedLinkerSearchPath));
    settings->setValue(settingsKeyOriginalArmNoneEabiLdPath(), originalLinkers.armNoneEabiLdPath);
    settings->setValue(settingsKeyOriginalArmNoneEabiLdBfdPath(),
                       originalLinkers.armNoneEabiLdBfdPath);
    settings->setValue(settingsKeyOriginalLdPath(), originalLinkers.ldPath);
    settings->setValue(settingsKeyOriginalLdBfdPath(), originalLinkers.ldBfdPath);
    settings->setValue(settingsKeyPatchedArmNoneEabiLdPath(), patchedLinkers.armNoneEabiLdPath);
    settings->setValue(settingsKeyPatchedArmNoneEabiLdBfdPath(),
                       patchedLinkers.armNoneEabiLdBfdPath);
    settings->setValue(settingsKeyPatchedLdPath(), patchedLinkers.ldPath);
    settings->setValue(settingsKeyPatchedLdBfdPath(), patchedLinkers.ldBfdPath);
    settings->setValue(settingsKeyMode(), static_cast<int>(mode));
    settings->setValue(settingsKeyInstallLdBfdAlias(), installLdBfdAlias);
    settings->sync();
}

QString LdSnifferConfig::resolvedOriginalLinkerPath(const QString &requestedToolName) const
{
    const QString toolName = QFileInfo(requestedToolName).fileName().toLower();

    auto firstExisting = [](const QStringList &candidates) {
        return bestExistingPath(candidates);
    };

    if (!installLdBfdAlias
        && (toolName == QLatin1String("ld.bfd.exe")
            || toolName == QLatin1String("arm-none-eabi-ld.bfd.exe"))) {
        return QString();
    }

    if (toolName == QLatin1String("ld.bfd.exe")) {
        return firstExisting(
            {originalLinkers.ldBfdPath, originalLinkers.armNoneEabiLdBfdPath,
             originalLinkers.ldPath, originalLinkers.armNoneEabiLdPath});
    }
    if (toolName == QLatin1String("arm-none-eabi-ld.bfd.exe")) {
        return firstExisting(
            {originalLinkers.armNoneEabiLdBfdPath, originalLinkers.ldBfdPath,
             originalLinkers.armNoneEabiLdPath, originalLinkers.ldPath});
    }
    if (toolName == QLatin1String("ld.exe")) {
        return firstExisting(
            {originalLinkers.ldPath, originalLinkers.armNoneEabiLdPath,
             originalLinkers.ldBfdPath, originalLinkers.armNoneEabiLdBfdPath});
    }
    if (toolName == QLatin1String("arm-none-eabi-ld.exe")) {
        return firstExisting(
            {originalLinkers.armNoneEabiLdPath, originalLinkers.ldPath,
             originalLinkers.armNoneEabiLdBfdPath, originalLinkers.ldBfdPath});
    }

    return firstExisting(
        {originalLinkers.armNoneEabiLdPath, originalLinkers.ldPath,
         originalLinkers.armNoneEabiLdBfdPath, originalLinkers.ldBfdPath});
}

QString LdSnifferConfig::resolvedPatchedLinkerPath(const QString &requestedToolName) const
{
    const QString toolName = QFileInfo(requestedToolName).fileName().toLower();

    auto firstExisting = [](const QStringList &candidates) {
        return bestExistingPath(candidates);
    };

    if (!installLdBfdAlias
        && (toolName == QLatin1String("ld.bfd.exe")
            || toolName == QLatin1String("arm-none-eabi-ld.bfd.exe"))) {
        return QString();
    }

    if (toolName == QLatin1String("ld.bfd.exe")) {
        return firstExisting(
            {patchedLinkers.ldBfdPath, patchedLinkers.armNoneEabiLdBfdPath,
             patchedLinkers.ldPath, patchedLinkers.armNoneEabiLdPath});
    }
    if (toolName == QLatin1String("arm-none-eabi-ld.bfd.exe")) {
        return firstExisting(
            {patchedLinkers.armNoneEabiLdBfdPath, patchedLinkers.ldBfdPath,
             patchedLinkers.armNoneEabiLdPath, patchedLinkers.ldPath});
    }
    if (toolName == QLatin1String("ld.exe")) {
        return firstExisting(
            {patchedLinkers.ldPath, patchedLinkers.armNoneEabiLdPath,
             patchedLinkers.ldBfdPath, patchedLinkers.armNoneEabiLdBfdPath});
    }
    if (toolName == QLatin1String("arm-none-eabi-ld.exe")) {
        return firstExisting(
            {patchedLinkers.armNoneEabiLdPath, patchedLinkers.ldPath,
             patchedLinkers.armNoneEabiLdBfdPath, patchedLinkers.ldBfdPath});
    }

    return firstExisting(
        {patchedLinkers.armNoneEabiLdPath, patchedLinkers.ldPath,
         patchedLinkers.armNoneEabiLdBfdPath, patchedLinkers.ldBfdPath});
}

LdSnifferConfig::OriginalLinkerSource LdSnifferConfig::originalLinkerSource() const
{
    return originalLinkerSourceState;
}

bool LdSnifferConfig::patchedLinkersWereAutoDetected() const
{
    return patchedLinkersAutoDetected;
}

LdSnifferDetectedLinkers LdSnifferConfig::detectCubeIdeLinkers(const QString &cubeIdePath,
                                                              bool includeBfd)
{
    const QString searchRoot = normalizedCubeIdeSearchRoot(cubeIdePath);
    LdSnifferDetectedLinkers detected;
    if (searchRoot.isEmpty())
        return detected;

    detected.armNoneEabiLdPath =
        bestExistingPath(sortedMatchesForFile(searchRoot,
                                             QStringLiteral("arm-none-eabi-ld.exe"),
                                             QStringLiteral("/tools/bin/")));
    detected.ldPath =
        bestExistingPath(sortedMatchesForFile(searchRoot,
                                             QStringLiteral("ld.exe"),
                                             QStringLiteral("/tools/arm-none-eabi/bin/")));
    if (includeBfd) {
        detected.armNoneEabiLdBfdPath =
            bestExistingPath(sortedMatchesForFile(searchRoot,
                                                 QStringLiteral("arm-none-eabi-ld.bfd.exe"),
                                                 QStringLiteral("/tools/bin/")));
        detected.ldBfdPath =
            bestExistingPath(sortedMatchesForFile(searchRoot,
                                                 QStringLiteral("ld.bfd.exe"),
                                                 QStringLiteral("/tools/arm-none-eabi/bin/")));
    }
    return detected;
}

LdSnifferDetectedLinkers LdSnifferConfig::detectSiblingLinkers(const QString &linkerPath,
                                                              bool includeBfd)
{
    const QString cleaned = normalizedDirectoryLikePath(linkerPath);
    if (cleaned.isEmpty())
        return {};

    const QFileInfo info(cleaned);
    if (!info.exists())
        return {};

    LdSnifferDetectedLinkers detected =
        info.isDir() ? detectLinkersInDirectory(info.absoluteFilePath())
                     : detectLinkersInDirectory(info.absolutePath());
    if (!includeBfd) {
        detected.armNoneEabiLdBfdPath.clear();
        detected.ldBfdPath.clear();
    }
    return detected;
}

bool LdSnifferConfig::linkerSetIsCompleteAndExisting(const LdSnifferDetectedLinkers &linkers,
                                                     bool requireBfd)
{
    QStringList requiredPaths = {linkers.armNoneEabiLdPath, linkers.ldPath};
    if (requireBfd) {
        requiredPaths.append(linkers.armNoneEabiLdBfdPath);
        requiredPaths.append(linkers.ldBfdPath);
    }
    for (const QString &path : requiredPaths) {
        if (path.trimmed().isEmpty() || !QFileInfo::exists(path))
            return false;
    }
    return true;
}

QString LdSnifferConfig::modeDisplayName(Mode mode)
{
    switch (mode) {
    case Mode::OriginalOnly:
        return QStringLiteral("Log only + original linker");
    case Mode::MirrorToPatched:
        return QStringLiteral("Log + original linker + patched linker");
    }

    return QStringLiteral("Unknown");
}

QString LdSnifferConfig::originalLinkerSourceDisplayName(OriginalLinkerSource source)
{
    switch (source) {
    case OriginalLinkerSource::Unresolved:
        return QStringLiteral("Not resolved");
    case OriginalLinkerSource::CachedOrExplicitPaths:
        return QStringLiteral("Cached or explicit paths");
    case OriginalLinkerSource::AutoDetectedFromCubeIde:
        return QStringLiteral("Auto-detected from CubeIDE path");
    }

    return QStringLiteral("Unknown");
}

QString LdSnifferConfig::settingsKeyCubeIdePath()
{
    return QStringLiteral("cubeide/path");
}

QString LdSnifferConfig::settingsKeyPatchedLinkerSearchPath()
{
    return QStringLiteral("patched/searchPath");
}

QString LdSnifferConfig::settingsKeyOriginalArmNoneEabiLdPath()
{
    return QStringLiteral("original/armNoneEabiLdPath");
}

QString LdSnifferConfig::settingsKeyOriginalArmNoneEabiLdBfdPath()
{
    return QStringLiteral("original/armNoneEabiLdBfdPath");
}

QString LdSnifferConfig::settingsKeyOriginalLdPath()
{
    return QStringLiteral("original/ldPath");
}

QString LdSnifferConfig::settingsKeyOriginalLdBfdPath()
{
    return QStringLiteral("original/ldBfdPath");
}

QString LdSnifferConfig::settingsKeyPatchedArmNoneEabiLdPath()
{
    return QStringLiteral("patched/armNoneEabiLdPath");
}

QString LdSnifferConfig::settingsKeyPatchedArmNoneEabiLdBfdPath()
{
    return QStringLiteral("patched/armNoneEabiLdBfdPath");
}

QString LdSnifferConfig::settingsKeyPatchedLdPath()
{
    return QStringLiteral("patched/ldPath");
}

QString LdSnifferConfig::settingsKeyPatchedLdBfdPath()
{
    return QStringLiteral("patched/ldBfdPath");
}

QString LdSnifferConfig::settingsKeyMode()
{
    return QStringLiteral("linkers/mode");
}

QString LdSnifferConfig::settingsKeyInstallLdBfdAlias()
{
    return QStringLiteral("wrapper/installLdBfdAlias");
}

QString LdSnifferConfig::logFilePath()
{
    return QDir(runtimeDataDirPath()).filePath(QStringLiteral("ld_sniffer.log"));
}

QString LdSnifferConfig::detectDefaultCubeIdePath()
{
    return QString();
}

QString LdSnifferConfig::detectOriginalLinkerPathFromCubeIde(const QString &cubeIdePath)
{
    return detectNewestStLinker(cubeIdePath);
}

QString LdSnifferConfig::detectDefaultPatchedLinkerPath()
{
    QStringList candidates;
    for (const QString &root : candidateRepoRoots()) {
        candidates.append(QDir(root).filePath(
            QStringLiteral("build_03/_cubeide-arm-linker-st-13.3.rel1.20250523-0900-jsonpatch")));
    }

    return normalizedDirectoryLikePath(bestExistingPath(candidates));
}
