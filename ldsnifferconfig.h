#ifndef LDSNIFFERCONFIG_H
#define LDSNIFFERCONFIG_H

#include <QString>

struct LdSnifferDetectedLinkers
{
    QString armNoneEabiLdPath;
    QString armNoneEabiLdBfdPath;
    QString ldPath;
    QString ldBfdPath;
};

struct LdSnifferConfig
{
    enum class Mode
    {
        OriginalOnly = 0,
        MirrorToPatched = 1
    };

    enum class OriginalLinkerSource
    {
        Unresolved = 0,
        CachedOrExplicitPaths = 1,
        AutoDetectedFromCubeIde = 2
    };

    QString cubeIdePath;
    QString patchedLinkerSearchPath;
    LdSnifferDetectedLinkers originalLinkers;
    LdSnifferDetectedLinkers patchedLinkers;
    Mode mode = Mode::OriginalOnly;
    bool installLdBfdAlias = true;
    OriginalLinkerSource originalLinkerSourceState = OriginalLinkerSource::Unresolved;
    bool patchedLinkersAutoDetected = false;

    static LdSnifferConfig load();
    void save() const;

    QString resolvedOriginalLinkerPath(const QString &requestedToolName = QString()) const;
    QString resolvedPatchedLinkerPath(const QString &requestedToolName = QString()) const;
    OriginalLinkerSource originalLinkerSource() const;
    bool patchedLinkersWereAutoDetected() const;

    static LdSnifferDetectedLinkers detectCubeIdeLinkers(const QString &cubeIdePath,
                                                         bool includeBfd = true);
    static LdSnifferDetectedLinkers detectSiblingLinkers(const QString &linkerPath,
                                                         bool includeBfd = true);
    static bool linkerSetIsCompleteAndExisting(const LdSnifferDetectedLinkers &linkers,
                                               bool requireBfd = true);
    static QString modeDisplayName(Mode mode);
    static QString originalLinkerSourceDisplayName(OriginalLinkerSource source);
    static QString settingsKeyCubeIdePath();
    static QString settingsKeyPatchedLinkerSearchPath();
    static QString settingsKeyOriginalArmNoneEabiLdPath();
    static QString settingsKeyOriginalArmNoneEabiLdBfdPath();
    static QString settingsKeyOriginalLdPath();
    static QString settingsKeyOriginalLdBfdPath();
    static QString settingsKeyPatchedArmNoneEabiLdPath();
    static QString settingsKeyPatchedArmNoneEabiLdBfdPath();
    static QString settingsKeyPatchedLdPath();
    static QString settingsKeyPatchedLdBfdPath();
    static QString settingsKeyMode();
    static QString settingsKeyInstallLdBfdAlias();
    static QString logFilePath();
    static QString detectDefaultCubeIdePath();
    static QString detectOriginalLinkerPathFromCubeIde(const QString &cubeIdePath);
    static QString detectDefaultPatchedLinkerPath();
};

#endif // LDSNIFFERCONFIG_H
