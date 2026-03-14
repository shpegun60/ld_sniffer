#include "ldsnifferproxy.h"

#include "ldsnifferconfig.h"
#include "ldsnifferrules.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QProcess>
#include <QProcessEnvironment>
#include <QSet>
#include <QTemporaryDir>
#include <QTextStream>

#include <cstdio>

namespace
{
struct ProcessResult
{
    int exitCode = -1;
    QProcess::ExitStatus exitStatus = QProcess::CrashExit;
    QString stdOut;
    QString stdErr;
    QString errorString;
    bool started = false;
};

ProcessResult runProcess(const QString &program, const QStringList &arguments);

bool linkerSetHasAnyPath(const LdSnifferDetectedLinkers &linkers)
{
    return !linkers.armNoneEabiLdPath.trimmed().isEmpty()
        || !linkers.ldPath.trimmed().isEmpty()
        || !linkers.armNoneEabiLdBfdPath.trimmed().isEmpty()
        || !linkers.ldBfdPath.trimmed().isEmpty();
}

QString quoteArgument(const QString &argument)
{
    QString escaped = argument;
    escaped.replace(QLatin1Char('"'), QStringLiteral("\\\""));
    if (escaped.contains(QLatin1Char(' '))
        || escaped.contains(QLatin1Char('\t'))
        || escaped.contains(QLatin1Char('"'))
        || escaped.contains(QLatin1Char('&'))
        || escaped.contains(QLatin1Char('|'))
        || escaped.contains(QLatin1Char('<'))
        || escaped.contains(QLatin1Char('>'))
        || escaped.contains(QLatin1Char('^'))
        || escaped.contains(QLatin1Char('('))
        || escaped.contains(QLatin1Char(')'))) {
        return QStringLiteral("\"%1\"").arg(escaped);
    }

    return escaped;
}

QString joinCommandLine(const QString &program, const QStringList &arguments)
{
    QStringList parts;
    parts.reserve(arguments.size() + 1);
    parts.append(quoteArgument(program));
    for (const QString &argument : arguments)
        parts.append(quoteArgument(argument));
    return parts.join(QLatin1Char(' '));
}

QString displayPathOrPlaceholder(const QString &path)
{
    return path.isEmpty() ? QStringLiteral("<not found>") : path;
}

QStringList formatArgumentDump(const QString &title, const QStringList &arguments)
{
    QStringList lines;
    lines << QStringLiteral("%1 (%2):").arg(title).arg(arguments.size());
    for (int index = 0; index < arguments.size(); ++index)
        lines << QStringLiteral("  [%1] %2").arg(index, 3, 10, QLatin1Char('0')).arg(arguments.at(index));
    return lines;
}

QSet<QString> toSet(const QStringList &values)
{
    QSet<QString> result;
    for (const QString &value : values)
        result.insert(value);
    return result;
}

QString linkerDirectorySummary(const QString &linkerPath)
{
    if (linkerPath.trimmed().isEmpty())
        return QStringLiteral("<not configured>");

    const QFileInfo info(linkerPath);
    if (!info.exists())
        return QStringLiteral("<missing>");

    return QDir::toNativeSeparators(info.absolutePath());
}

QString snifferConsoleSummary(const QString &resolvedOriginalLinkerPath,
                              const QString &resolvedPatchedLinkerPath)
{
    QStringList lines;
    lines << QStringLiteral("[ld_sniffer] WARNING: this linker invocation is being intercepted by ld_sniffer.")
          << QStringLiteral("[ld_sniffer] version: %1").arg(QCoreApplication::applicationVersion())
          << QStringLiteral("[ld_sniffer] original linker directory: %1")
                 .arg(linkerDirectorySummary(resolvedOriginalLinkerPath))
          << QStringLiteral("[ld_sniffer] patched linker directory: %1")
                 .arg(linkerDirectorySummary(resolvedPatchedLinkerPath));
    return lines.join(QLatin1Char('\n')) + QLatin1Char('\n');
}

QString sanitizedRuleKey(const QString &value)
{
    QString sanitized = value;
    for (int index = 0; index < sanitized.size(); ++index) {
        const QChar ch = sanitized.at(index);
        if (!(ch.isLetterOrNumber() || ch == QLatin1Char('_')))
            sanitized[index] = QLatin1Char('_');
    }

    while (sanitized.startsWith(QLatin1Char('_')))
        sanitized.remove(0, 1);
    while (sanitized.endsWith(QLatin1Char('_')))
        sanitized.chop(1);

    return sanitized.isEmpty() ? QStringLiteral("rule") : sanitized;
}

QString defaultRuleFileName(const QString &baseName,
                            const QString &ruleKey,
                            const QString &originalPath,
                            const QString &fallbackExtension)
{
    const QFileInfo info(originalPath);
    if (!originalPath.isEmpty() && !info.fileName().isEmpty())
        return info.fileName();

    const QString suffix = fallbackExtension.isEmpty() ? QStringLiteral("out") : fallbackExtension;
    return QStringLiteral("%1_%2.%3")
        .arg(baseName, sanitizedRuleKey(ruleKey), suffix);
}

bool isProbablyPathLikeValue(const QString &value, const LdSnifferRules &rules)
{
    if (value.isEmpty())
        return false;
    if (value == QLatin1String("-"))
        return false;
    if (value.contains(QLatin1Char('/')) || value.contains(QLatin1Char('\\')))
        return true;
    if (value.size() >= 3 && value.at(1) == QLatin1Char(':')
        && ((value.at(0) >= QLatin1Char('A') && value.at(0) <= QLatin1Char('Z'))
            || (value.at(0) >= QLatin1Char('a') && value.at(0) <= QLatin1Char('z')))) {
        return true;
    }

    const QSet<QString> commonFileSuffixes = toSet(rules.effectiveFileSuffixes());
    const QString suffix = QFileInfo(value).suffix().toLower();
    return commonFileSuffixes.contains(suffix);
}

QStringList findUnhandledFileLikeLongOptions(const QStringList &arguments,
                                             const LdSnifferRules &rules)
{
    const QSet<QString> handledOutputOptions = toSet(rules.effectiveHandledOutputOptions());
    const QSet<QString> knownInputOrSearchOptions =
        toSet(rules.effectiveKnownInputOrSearchOptions());

    QStringList warnings;
    QSet<QString> seenWarnings;

    for (int index = 0; index < arguments.size(); ++index) {
        const QString argument = arguments.at(index);
        if (!argument.startsWith(QLatin1String("--")))
            continue;

        const int equalsIndex = argument.indexOf(QLatin1Char('='));
        if (equalsIndex < 0)
            continue;

        const QString optionName = argument.left(equalsIndex);
        const QString value = argument.mid(equalsIndex + 1);

        if (!isProbablyPathLikeValue(value, rules))
            continue;
        if (handledOutputOptions.contains(optionName) || knownInputOrSearchOptions.contains(optionName))
            continue;

        const QString warning = QStringLiteral("%1 -> %2").arg(optionName, value);
        if (!seenWarnings.contains(warning)) {
            seenWarnings.insert(warning);
            warnings.append(warning);
        }
    }

    return warnings;
}

void appendLogLines(const QStringList &lines)
{
    QFile file(LdSnifferConfig::logFilePath());
    if (!file.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text))
        return;

    QTextStream stream(&file);
    for (const QString &line : lines)
        stream << line << '\n';
    file.close();
}

void writeToStandardHandle(FILE *handle, const QString &text)
{
    if (text.isEmpty())
        return;

    QTextStream stream(handle, QIODevice::WriteOnly);
    stream << text;
    stream.flush();
}

ProcessResult runProcess(const QString &program, const QStringList &arguments)
{
    ProcessResult result;

    QProcess process;
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    QStringList pathEntries = environment.value(QStringLiteral("PATH"))
                                  .split(QDir::listSeparator(), Qt::SkipEmptyParts);

    const QFileInfo programInfo(program);
    const QString programDir = programInfo.absolutePath();
    if (!programDir.isEmpty())
        pathEntries.prepend(programDir);

    QDir maybeToolDir(programDir);
    if (maybeToolDir.dirName().compare(QStringLiteral("bin"), Qt::CaseInsensitive) == 0) {
        const QDir binDir = maybeToolDir;
        if (maybeToolDir.cdUp()
            && maybeToolDir.dirName().compare(QStringLiteral("arm-none-eabi"),
                                              Qt::CaseInsensitive)
                   == 0
            && maybeToolDir.cdUp()) {
            pathEntries.prepend(binDir.absolutePath());
            pathEntries.prepend(maybeToolDir.filePath(QStringLiteral("bin")));
        }
    }

    pathEntries.removeDuplicates();
    environment.insert(QStringLiteral("PATH"), pathEntries.join(QDir::listSeparator()));
    process.setProcessEnvironment(environment);
    process.setProgram(program);
    process.setArguments(arguments);
    process.setProcessChannelMode(QProcess::SeparateChannels);
    process.start();
    result.started = process.waitForStarted();
    if (!result.started) {
        result.errorString = process.errorString();
        return result;
    }

    process.waitForFinished(-1);
    result.exitCode = process.exitCode();
    result.exitStatus = process.exitStatus();
    result.stdOut = QString::fromLocal8Bit(process.readAllStandardOutput());
    result.stdErr = QString::fromLocal8Bit(process.readAllStandardError());
    return result;
}

QString extractOutputPath(const QStringList &arguments)
{
    for (int index = 0; index < arguments.size(); ++index) {
        const QString argument = arguments.at(index);
        if (argument == QLatin1String("-o") && index + 1 < arguments.size())
            return arguments.at(index + 1);
        if (argument.startsWith(QLatin1String("-o")) && argument.size() > 2)
            return argument.mid(2);
    }

    return QString();
}

QString extractMapPath(const QStringList &arguments)
{
    for (int index = 0; index < arguments.size(); ++index) {
        const QString argument = arguments.at(index);
        if (argument == QLatin1String("-Map") && index + 1 < arguments.size())
            return arguments.at(index + 1);
        if (argument.startsWith(QLatin1String("-Map=")) && argument.size() > 5)
            return argument.mid(5);
    }

    return QString();
}

QString extractLongOptionPath(const QStringList &arguments, const QString &optionName)
{
    const QString optionWithEquals = optionName + QLatin1Char('=');

    for (int index = 0; index < arguments.size(); ++index) {
        const QString argument = arguments.at(index);
        if (argument == optionName && index + 1 < arguments.size())
            return arguments.at(index + 1);
        if (argument.startsWith(optionWithEquals) && argument.size() > optionWithEquals.size())
            return argument.mid(optionWithEquals.size());
    }

    return QString();
}

QString extractPluginResolutionPath(const QStringList &arguments)
{
    static const QString pluginOption = QStringLiteral("-plugin-opt");
    static const QString resolutionWithEquals = QStringLiteral("-fresolution=");
    static const QString pluginResolutionWithEquals =
        QStringLiteral("-plugin-opt=-fresolution=");

    for (int index = 0; index < arguments.size(); ++index) {
        const QString argument = arguments.at(index);
        if (argument.startsWith(pluginResolutionWithEquals)
            && argument.size() > pluginResolutionWithEquals.size()) {
            return argument.mid(pluginResolutionWithEquals.size());
        }
        if (argument == pluginOption && index + 1 < arguments.size()) {
            const QString nextArgument = arguments.at(index + 1);
            if (nextArgument.startsWith(resolutionWithEquals)
                && nextArgument.size() > resolutionWithEquals.size()) {
                return nextArgument.mid(resolutionWithEquals.size());
            }
        }
    }

    return QString();
}

QString extractPrefixedPath(const QStringList &arguments, const QString &prefix)
{
    static const QString pluginResolutionPrefix = QStringLiteral("-plugin-opt=-fresolution=");

    if (prefix == pluginResolutionPrefix) {
        const QString pluginResolutionPath = extractPluginResolutionPath(arguments);
        if (!pluginResolutionPath.isEmpty())
            return pluginResolutionPath;
    }

    for (const QString &argument : arguments) {
        if (argument.startsWith(prefix) && argument.size() > prefix.size())
            return argument.mid(prefix.size());
    }

    return QString();
}

QStringList replaceOutputPath(const QStringList &arguments, const QString &newOutputPath)
{
    QStringList updated = arguments;

    for (int index = 0; index < updated.size(); ++index) {
        QString &argument = updated[index];
        if (argument == QLatin1String("-o") && index + 1 < updated.size()) {
            updated[index + 1] = newOutputPath;
            return updated;
        }
        if (argument.startsWith(QLatin1String("-o")) && argument.size() > 2) {
            argument = QStringLiteral("-o%1").arg(newOutputPath);
            return updated;
        }
    }

    updated.append(QStringLiteral("-o"));
    updated.append(newOutputPath);
    return updated;
}

QStringList replaceMapPath(const QStringList &arguments, const QString &newMapPath)
{
    QStringList updated = arguments;

    for (int index = 0; index < updated.size(); ++index) {
        QString &argument = updated[index];
        if (argument == QLatin1String("-Map") && index + 1 < updated.size()) {
            updated[index + 1] = newMapPath;
            return updated;
        }
        if (argument.startsWith(QLatin1String("-Map=")) && argument.size() > 5) {
            argument = QStringLiteral("-Map=%1").arg(newMapPath);
            return updated;
        }
    }

    return updated;
}

QStringList replaceLongOptionPath(const QStringList &arguments,
                                  const QString &optionName,
                                  const QString &newPath)
{
    QStringList updated = arguments;
    const QString optionWithEquals = optionName + QLatin1Char('=');

    for (int index = 0; index < updated.size(); ++index) {
        QString &argument = updated[index];
        if (argument == optionName && index + 1 < updated.size()) {
            updated[index + 1] = newPath;
            return updated;
        }
        if (argument.startsWith(optionWithEquals) && argument.size() > optionWithEquals.size()) {
            argument = optionWithEquals + newPath;
            return updated;
        }
    }

    return updated;
}

QStringList replacePluginResolutionPath(const QStringList &arguments, const QString &newPath)
{
    QStringList updated = arguments;
    static const QString pluginOption = QStringLiteral("-plugin-opt");
    static const QString resolutionWithEquals = QStringLiteral("-fresolution=");
    static const QString pluginResolutionWithEquals =
        QStringLiteral("-plugin-opt=-fresolution=");

    for (int index = 0; index < updated.size(); ++index) {
        QString &argument = updated[index];
        if (argument.startsWith(pluginResolutionWithEquals)
            && argument.size() > pluginResolutionWithEquals.size()) {
            argument = pluginResolutionWithEquals + newPath;
            return updated;
        }
        if (argument == pluginOption && index + 1 < updated.size()) {
            QString &nextArgument = updated[index + 1];
            if (nextArgument.startsWith(resolutionWithEquals)
                && nextArgument.size() > resolutionWithEquals.size()) {
                nextArgument = resolutionWithEquals + newPath;
                return updated;
            }
        }
    }

    return updated;
}

QStringList replacePrefixedPath(const QStringList &arguments,
                                const QString &prefix,
                                const QString &newPath)
{
    static const QString pluginResolutionPrefix = QStringLiteral("-plugin-opt=-fresolution=");
    if (prefix == pluginResolutionPrefix)
        return replacePluginResolutionPath(arguments, newPath);

    QStringList updated = arguments;
    for (QString &argument : updated) {
        if (argument.startsWith(prefix) && argument.size() > prefix.size()) {
            argument = prefix + newPath;
            return updated;
        }
    }

    return updated;
}

QString jsonPathForOutput(const QString &outputPath)
{
    if (outputPath.isEmpty())
        return QString();

    const QFileInfo info(outputPath);
    const QString directory = info.absolutePath().isEmpty() ? QDir::currentPath()
                                                            : info.absolutePath();
    return QDir(directory).filePath(QStringLiteral("%1.json").arg(info.completeBaseName()));
}

QString responseFilePathFromArgument(const QString &argument)
{
    if (!argument.startsWith(QLatin1Char('@')) || argument.size() < 2)
        return QString();

    const QString responsePath = argument.mid(1);
    return QFileInfo::exists(responsePath) ? responsePath : QString();
}

bool readTextFile(const QString &path, QString *outText)
{
    if (outText == nullptr)
        return false;

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return false;

    *outText = QString::fromLocal8Bit(file.readAll());
    return true;
}

QStringList tokenizeArgumentText(const QString &text)
{
    QStringList tokens;
    QString current;
    bool inQuotes = false;

    for (int index = 0; index < text.size(); ++index) {
        const QChar ch = text.at(index);
        if (ch == QLatin1Char('\\') && index + 1 < text.size()
            && text.at(index + 1) == QLatin1Char('"')) {
            current.append(QLatin1Char('"'));
            ++index;
            continue;
        }

        if (ch == QLatin1Char('"')) {
            inQuotes = !inQuotes;
            continue;
        }

        if (ch.isSpace() && !inQuotes) {
            if (!current.isEmpty()) {
                tokens.append(current);
                current.clear();
            }
            continue;
        }

        current.append(ch);
    }

    if (!current.isEmpty())
        tokens.append(current);

    return tokens;
}

QString defaultArtifactBaseName(const QString &outputPath)
{
    if (!outputPath.isEmpty()) {
        const QString baseName = QFileInfo(outputPath).completeBaseName();
        if (!baseName.isEmpty())
            return baseName;
    }

    return QStringLiteral("ld_sniffer");
}

QString tempArtifactPath(const QString &originalPath,
                         const QString &tempDirectoryPath,
                         const QString &defaultFileName,
                         bool treatDashAsStdout = false)
{
    if (originalPath.isEmpty())
        return QString();
    if (treatDashAsStdout && originalPath == QLatin1String("-"))
        return QString();

    QString fileName = QFileInfo(originalPath).fileName();
    if (fileName.isEmpty() || fileName == QLatin1String(".") || fileName == QLatin1String("..")
        || fileName == QLatin1String("%")) {
        fileName = defaultFileName;
    }

    return QDir(tempDirectoryPath).filePath(fileName);
}

QString rewriteStatus(bool requested, bool rewritten, const QString &fallbackText = QString())
{
    if (!requested)
        return QStringLiteral("not requested");
    if (rewritten)
        return QStringLiteral("yes");
    if (!fallbackText.isEmpty())
        return fallbackText;
    return QStringLiteral("no");
}

struct RewriteState
{
    bool anyReplaced = false;
    bool outputReplaced = false;
    bool mapReplaced = false;
    QSet<QString> rewrittenLongOptions;
    QSet<QString> rewrittenPrefixes;
};

QStringList expandArgumentsForLookup(const QStringList &arguments, int depth = 0)
{
    if (depth > 4)
        return arguments;

    QStringList expanded;
    for (const QString &argument : arguments) {
        const QString responsePath = responseFilePathFromArgument(argument);
        if (responsePath.isEmpty()) {
            expanded.append(argument);
            continue;
        }

        QString responseText;
        if (!readTextFile(responsePath, &responseText)) {
            expanded.append(argument);
            continue;
        }

        expanded.append(expandArgumentsForLookup(tokenizeArgumentText(responseText), depth + 1));
    }

    return expanded;
}

bool writeResponseFile(const QString &path, const QStringList &arguments)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text))
        return false;

    QTextStream stream(&file);
    for (const QString &argument : arguments)
        stream << quoteArgument(argument) << '\n';
    return true;
}

QStringList rewritePathsRecursive(const QStringList &arguments,
                                  const QString &newOutputPath,
                                  const QString &newMapPath,
                                  const QHash<QString, QString> &longOptionRewrites,
                                  const QHash<QString, QString> &prefixRewrites,
                                  const QString &tempDirectoryPath,
                                  int *responseFileCounter,
                                  RewriteState *state,
                                  int depth = 0)
{
    if (state == nullptr || responseFileCounter == nullptr)
        return arguments;

    QStringList updated = arguments;
    bool localReplaced = false;

    for (int index = 0; index < updated.size(); ++index) {
        QString &argument = updated[index];
        if (!newOutputPath.isEmpty() && argument == QLatin1String("-o")
            && index + 1 < updated.size()) {
            updated[index + 1] = newOutputPath;
            state->outputReplaced = true;
            localReplaced = true;
            continue;
        }
        if (!newOutputPath.isEmpty() && argument.startsWith(QLatin1String("-o"))
            && argument.size() > 2) {
            argument = QStringLiteral("-o%1").arg(newOutputPath);
            state->outputReplaced = true;
            localReplaced = true;
            continue;
        }

        if (!newMapPath.isEmpty() && argument == QLatin1String("-Map")
            && index + 1 < updated.size()) {
            updated[index + 1] = newMapPath;
            state->mapReplaced = true;
            localReplaced = true;
            continue;
        }
        if (!newMapPath.isEmpty() && argument.startsWith(QLatin1String("-Map="))
            && argument.size() > 5) {
            argument = QStringLiteral("-Map=%1").arg(newMapPath);
            state->mapReplaced = true;
            localReplaced = true;
            continue;
        }

        bool handled = false;
        for (auto it = longOptionRewrites.cbegin(); it != longOptionRewrites.cend(); ++it) {
            const QString &optionName = it.key();
            const QString &replacementPath = it.value();
            if (replacementPath.isEmpty())
                continue;

            const QString optionWithEquals = optionName + QLatin1Char('=');
            if (argument == optionName && index + 1 < updated.size()) {
                updated[index + 1] = replacementPath;
                state->rewrittenLongOptions.insert(optionName);
                localReplaced = true;
                handled = true;
                break;
            }
            if (argument.startsWith(optionWithEquals) && argument.size() > optionWithEquals.size()) {
                argument = optionWithEquals + replacementPath;
                state->rewrittenLongOptions.insert(optionName);
                localReplaced = true;
                handled = true;
                break;
            }
        }
        if (handled)
            continue;

        for (auto it = prefixRewrites.cbegin(); it != prefixRewrites.cend(); ++it) {
            const QString &prefix = it.key();
            const QString &replacementPath = it.value();
            if (replacementPath.isEmpty())
                continue;

            if (argument.startsWith(prefix) && argument.size() > prefix.size()) {
                argument = prefix + replacementPath;
                state->rewrittenPrefixes.insert(prefix);
                localReplaced = true;
                handled = true;
                break;
            }

            if (prefix == QLatin1String("-plugin-opt=-fresolution=")
                && argument == QLatin1String("-plugin-opt")
                && index + 1 < updated.size()) {
                QString &nextArgument = updated[index + 1];
                if (nextArgument.startsWith(QLatin1String("-fresolution="))
                    && nextArgument.size() > 13) {
                    nextArgument = QStringLiteral("-fresolution=%1").arg(replacementPath);
                    state->rewrittenPrefixes.insert(prefix);
                    localReplaced = true;
                    handled = true;
                    ++index;
                    break;
                }
            }
        }
        if (handled)
            continue;
    }

    if (depth > 4) {
        state->anyReplaced = state->anyReplaced || localReplaced;
        return updated;
    }

    for (int index = 0; index < updated.size(); ++index) {
        const QString responsePath = responseFilePathFromArgument(updated.at(index));
        if (responsePath.isEmpty())
            continue;

        QString responseText;
        if (!readTextFile(responsePath, &responseText))
            continue;

        RewriteState nestedState;
        const QStringList responseArguments = tokenizeArgumentText(responseText);
        const QStringList patchedResponseArguments = rewritePathsRecursive(responseArguments,
                                                                          newOutputPath,
                                                                          newMapPath,
                                                                          longOptionRewrites,
                                                                          prefixRewrites,
                                                                          tempDirectoryPath,
                                                                          responseFileCounter,
                                                                          &nestedState,
                                                                          depth + 1);
        if (!nestedState.anyReplaced)
            continue;

        const QString patchedResponsePath =
            QDir(tempDirectoryPath)
                .filePath(QStringLiteral("patched_%1.rsp").arg((*responseFileCounter)++));
        if (!writeResponseFile(patchedResponsePath, patchedResponseArguments))
            return updated;

        updated[index] = QStringLiteral("@%1").arg(QDir::toNativeSeparators(patchedResponsePath));
        localReplaced = true;
        state->outputReplaced = state->outputReplaced || nestedState.outputReplaced;
        state->mapReplaced = state->mapReplaced || nestedState.mapReplaced;
        state->rewrittenLongOptions.unite(nestedState.rewrittenLongOptions);
        state->rewrittenPrefixes.unite(nestedState.rewrittenPrefixes);
    }

    state->anyReplaced = state->anyReplaced || localReplaced;
    return updated;
}
} // namespace

int LdSnifferProxy::runInvocation(const QStringList &arguments)
{
    const LdSnifferConfig config = LdSnifferConfig::load();
    QString rulesWarning;
    bool createdRulesFile = false;
    const LdSnifferRules rules = LdSnifferRules::load(&rulesWarning, &createdRulesFile);
    QString requestedToolName = QFileInfo(QCoreApplication::applicationFilePath()).fileName();
    if (requestedToolName.isEmpty() && !arguments.isEmpty())
        requestedToolName = QFileInfo(arguments.first()).fileName();

    const QString resolvedOriginalLinkerPath =
        config.resolvedOriginalLinkerPath(requestedToolName);
    const QString resolvedPatchedLinkerPath =
        config.resolvedPatchedLinkerPath(requestedToolName);
    const QStringList linkerArguments = arguments.mid(1);
    const QString currentDirectory = QDir::currentPath();
    const QString timestamp =
        QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz"));
    const QStringList expandedOriginalArguments = expandArgumentsForLookup(linkerArguments);
    const QStringList rewritableLongOptions = rules.rewritableHandledOutputOptions();
    const QStringList rewritablePrefixes = rules.effectiveHandledOutputPrefixes();
    const QString originalOutputPath = extractOutputPath(expandedOriginalArguments);
    const QString originalMapPath = extractMapPath(expandedOriginalArguments);
    QHash<QString, QString> originalLongOptionPaths;
    for (const QString &optionName : rewritableLongOptions)
        originalLongOptionPaths.insert(optionName,
                                       extractLongOptionPath(expandedOriginalArguments, optionName));
    QHash<QString, QString> originalPrefixPaths;
    for (const QString &prefix : rewritablePrefixes)
        originalPrefixPaths.insert(prefix, extractPrefixedPath(expandedOriginalArguments, prefix));
    const QString originalDependencyFilePath =
        originalLongOptionPaths.value(QStringLiteral("--dependency-file"));
    const QString originalOutImplibPath =
        originalLongOptionPaths.value(QStringLiteral("--out-implib"));
    const QString originalOutputDefPath =
        originalLongOptionPaths.value(QStringLiteral("--output-def"));
    const QString originalPluginResolutionPath =
        originalPrefixPaths.value(QStringLiteral("-plugin-opt=-fresolution="));
    const QStringList unhandledFileLikeOptions =
        findUnhandledFileLikeLongOptions(expandedOriginalArguments, rules);
    const QString derivedJsonPath = jsonPathForOutput(originalOutputPath);
    const QString consoleJsonOutputPath =
        config.mode == LdSnifferConfig::Mode::MirrorToPatched
        ? (derivedJsonPath.isEmpty() ? QStringLiteral("<not derived>")
                                     : QDir::toNativeSeparators(derivedJsonPath))
        : QStringLiteral("<not used in current mode>");
    const QString consoleSummary =
        snifferConsoleSummary(resolvedOriginalLinkerPath, resolvedPatchedLinkerPath);
    const QString consoleJsonLine =
        QStringLiteral("[ld_sniffer] json output: %1\n").arg(consoleJsonOutputPath);
    const auto emitConsoleSummary = [&]() {
        appendLogLines({QStringLiteral("Console summary:\n%1").arg(consoleSummary.trimmed()),
                        consoleJsonLine.trimmed()});
        writeToStandardHandle(stderr, consoleSummary);
        writeToStandardHandle(stderr, consoleJsonLine);
    };

    QStringList headerLines;
    headerLines << QStringLiteral("============================================================")
                << QStringLiteral("[%1] ld_sniffer invocation").arg(timestamp)
                << QStringLiteral("Working directory: %1").arg(currentDirectory)
                << QStringLiteral("Mode: %1").arg(LdSnifferConfig::modeDisplayName(config.mode))
                << QStringLiteral("Requested tool name: %1").arg(requestedToolName)
                << QStringLiteral("Arguments: %1")
                       .arg(joinCommandLine(QStringLiteral("ld_sniffer"), linkerArguments))
                << QStringLiteral("CubeIDE path: %1").arg(config.cubeIdePath)
                << QStringLiteral("Patched linker search path: %1")
                       .arg(config.patchedLinkerSearchPath)
                << QStringLiteral("Rules file: %1").arg(LdSnifferRules::rulesFilePath())
                << QStringLiteral("Original linker source: %1")
                       .arg(LdSnifferConfig::originalLinkerSourceDisplayName(
                           config.originalLinkerSource()))
                << QStringLiteral("Original linker: %1").arg(resolvedOriginalLinkerPath)
                << QStringLiteral("Patched linker: %1").arg(resolvedPatchedLinkerPath)
                << QStringLiteral("Derived original output path: %1")
                       .arg(displayPathOrPlaceholder(originalOutputPath))
                << QStringLiteral("Derived original map path: %1")
                       .arg(displayPathOrPlaceholder(originalMapPath))
                << QStringLiteral("Derived dependency file path: %1")
                       .arg(displayPathOrPlaceholder(originalDependencyFilePath))
                << QStringLiteral("Derived out-implib path: %1")
                       .arg(displayPathOrPlaceholder(originalOutImplibPath))
                << QStringLiteral("Derived output-def path: %1")
                       .arg(displayPathOrPlaceholder(originalOutputDefPath))
                << QStringLiteral("Derived plugin resolution path: %1")
                       .arg(displayPathOrPlaceholder(originalPluginResolutionPath))
                << QStringLiteral("Derived JSON path: %1")
                       .arg(displayPathOrPlaceholder(derivedJsonPath));
    if (createdRulesFile) {
        headerLines << QStringLiteral(
            "INFO: Rules JSON was missing and has been created with built-in defaults.");
    }
    if (!rulesWarning.isEmpty()) {
        headerLines << QStringLiteral("WARNING: Rules loading issue: %1").arg(rulesWarning);
        headerLines << QStringLiteral(
            "WARNING: ld_sniffer continues with built-in defaults plus any successfully parsed custom additions.");
    }
    headerLines << QStringLiteral("Effective handled output options: %1")
                       .arg(rules.effectiveHandledOutputOptions().join(QStringLiteral(", ")))
                << QStringLiteral("Effective handled output prefixes: %1")
                       .arg(rules.effectiveHandledOutputPrefixes().join(QStringLiteral(", ")))
                << QStringLiteral("Effective known input/search options: %1")
                       .arg(rules.effectiveKnownInputOrSearchOptions().join(QStringLiteral(", ")));
    headerLines.append(formatArgumentDump(QStringLiteral("Expanded original linker arguments"),
                                          expandedOriginalArguments));
    if (!unhandledFileLikeOptions.isEmpty()) {
        headerLines << QStringLiteral("WARNING: Unhandled file-like long options detected.");
        headerLines << QStringLiteral(
            "WARNING: These options are not currently rewritten by ld_sniffer for the patched run and may cause file conflicts on non-STM32 toolchains.");
        for (const QString &warning : unhandledFileLikeOptions)
            headerLines << QStringLiteral("  %1").arg(warning);
    }
    appendLogLines(headerLines);

    const bool configLooksEmpty = config.cubeIdePath.trimmed().isEmpty()
        && config.patchedLinkerSearchPath.trimmed().isEmpty()
        && !linkerSetHasAnyPath(config.originalLinkers)
        && !linkerSetHasAnyPath(config.patchedLinkers);
    if (configLooksEmpty) {
        appendLogLines({QStringLiteral(
            "INFO: Configuration is empty. No automatic path detection is performed. Use the GUI buttons Update Paths and Save Settings.")});
    }

    if (resolvedOriginalLinkerPath.isEmpty() || !QFileInfo::exists(resolvedOriginalLinkerPath)) {
        const QString message =
            QStringLiteral("Original linker path is not configured or does not exist. No automatic path detection is performed in wrapper mode.");
        appendLogLines({QStringLiteral("ERROR: %1").arg(message)});
        writeToStandardHandle(stderr, QStringLiteral("[ld_sniffer] %1\n").arg(message));
        emitConsoleSummary();
        return 2;
    }

    if (config.mode == LdSnifferConfig::Mode::MirrorToPatched
        && (resolvedPatchedLinkerPath.isEmpty() || !QFileInfo::exists(resolvedPatchedLinkerPath))) {
        const QString message =
            QStringLiteral("Patched linker path is not configured or does not exist for mirror mode. No automatic path detection is performed in wrapper mode.");
        appendLogLines({QStringLiteral("ERROR: %1").arg(message)});
        writeToStandardHandle(stderr, QStringLiteral("[ld_sniffer] %1\n").arg(message));
        emitConsoleSummary();
        return 3;
    }

    const ProcessResult originalResult = runProcess(resolvedOriginalLinkerPath, linkerArguments);
    QStringList originalLog;
    originalLog << QStringLiteral("Original command: %1")
                       .arg(joinCommandLine(resolvedOriginalLinkerPath, linkerArguments))
                << QStringLiteral("Original exit code: %1").arg(originalResult.exitCode);
    if (!originalResult.started)
        originalLog << QStringLiteral("Original start error: %1").arg(originalResult.errorString);
    if (!originalResult.stdOut.isEmpty())
        originalLog << QStringLiteral("Original stdout:\n%1").arg(originalResult.stdOut.trimmed());
    if (!originalResult.stdErr.isEmpty())
        originalLog << QStringLiteral("Original stderr:\n%1").arg(originalResult.stdErr.trimmed());
    appendLogLines(originalLog);

    writeToStandardHandle(stdout, originalResult.stdOut);
    writeToStandardHandle(stderr, originalResult.stdErr);

    if (!originalResult.started) {
        emitConsoleSummary();
        return 2;
    }

    if (config.mode == LdSnifferConfig::Mode::MirrorToPatched && originalResult.exitCode == 0) {
        const QString jsonPath = derivedJsonPath;
        if (jsonPath.isEmpty()) {
            const QString message =
                QStringLiteral("Cannot derive JSON output path because linker output path was not found. Skipping patched run.");
            appendLogLines({QStringLiteral("WARNING: %1").arg(message)});
            writeToStandardHandle(stderr, QStringLiteral("[ld_sniffer] %1\n").arg(message));
            emitConsoleSummary();
            return originalResult.exitCode;
        }

        QTemporaryDir tempDir;
        if (!tempDir.isValid()) {
            const QString message =
                QStringLiteral("Cannot create temporary directory for patched linker output. Skipping patched run.");
            appendLogLines({QStringLiteral("WARNING: %1").arg(message)});
            writeToStandardHandle(stderr, QStringLiteral("[ld_sniffer] %1\n").arg(message));
            emitConsoleSummary();
            return originalResult.exitCode;
        }

        const QString baseName = defaultArtifactBaseName(originalOutputPath);
        const QString tempOutputPath =
            QDir(tempDir.path()).filePath(QFileInfo(originalOutputPath).fileName());
        const QString tempMapPath =
            tempArtifactPath(originalMapPath,
                             tempDir.path(),
                             QStringLiteral("%1.map").arg(baseName),
                             true);
        const QString tempDependencyFilePath =
            tempArtifactPath(originalDependencyFilePath,
                             tempDir.path(),
                             QStringLiteral("%1.d").arg(baseName));
        const QString tempOutImplibPath =
            tempArtifactPath(originalOutImplibPath,
                             tempDir.path(),
                             QStringLiteral("%1.implib").arg(baseName));
        const QString tempOutputDefPath =
            tempArtifactPath(originalOutputDefPath,
                             tempDir.path(),
                             QStringLiteral("%1.def").arg(baseName));
        const QString tempPluginResolutionPath =
            tempArtifactPath(originalPluginResolutionPath,
                             tempDir.path(),
                             QStringLiteral("%1.res").arg(baseName));
        QHash<QString, QString> tempLongOptionPaths;
        for (const QString &optionName : rewritableLongOptions) {
            const QString originalPath = originalLongOptionPaths.value(optionName);
            QString fallbackExtension = QStringLiteral("out");
            if (optionName == QLatin1String("--dependency-file"))
                fallbackExtension = QStringLiteral("d");
            else if (optionName == QLatin1String("--out-implib"))
                fallbackExtension = QStringLiteral("implib");
            else if (optionName == QLatin1String("--output-def"))
                fallbackExtension = QStringLiteral("def");

            tempLongOptionPaths.insert(
                optionName,
                tempArtifactPath(originalPath,
                                 tempDir.path(),
                                 defaultRuleFileName(baseName,
                                                     optionName,
                                                     originalPath,
                                                     fallbackExtension)));
        }
        QHash<QString, QString> tempPrefixPaths;
        for (const QString &prefix : rewritablePrefixes) {
            const QString originalPath = originalPrefixPaths.value(prefix);
            QString fallbackExtension = QStringLiteral("out");
            if (prefix == QLatin1String("-plugin-opt=-fresolution="))
                fallbackExtension = QStringLiteral("res");

            tempPrefixPaths.insert(
                prefix,
                tempArtifactPath(originalPath,
                                 tempDir.path(),
                                 defaultRuleFileName(baseName,
                                                     prefix,
                                                     originalPath,
                                                     fallbackExtension)));
        }
        int responseFileCounter = 0;
        RewriteState rewriteState;
        QStringList patchedArguments = rewritePathsRecursive(linkerArguments,
                                                            tempOutputPath,
                                                            tempMapPath,
                                                            tempLongOptionPaths,
                                                            tempPrefixPaths,
                                                            tempDir.path(),
                                                            &responseFileCounter,
                                                            &rewriteState);
        const bool recursivelyReplacedOutputPath = rewriteState.outputReplaced;
        const bool recursivelyReplacedMapPath = rewriteState.mapReplaced;
        const QSet<QString> recursivelyRewrittenLongOptions = rewriteState.rewrittenLongOptions;
        const QSet<QString> recursivelyRewrittenPrefixes = rewriteState.rewrittenPrefixes;
        if (!rewriteState.outputReplaced)
            patchedArguments = replaceOutputPath(patchedArguments, tempOutputPath);
        if (!tempMapPath.isEmpty() && !rewriteState.mapReplaced)
            patchedArguments = replaceMapPath(patchedArguments, tempMapPath);
        for (const QString &optionName : rewritableLongOptions) {
            const QString replacementPath = tempLongOptionPaths.value(optionName);
            if (replacementPath.isEmpty() || rewriteState.rewrittenLongOptions.contains(optionName))
                continue;

            const QStringList replacedArguments =
                replaceLongOptionPath(patchedArguments, optionName, replacementPath);
            if (replacedArguments != patchedArguments) {
                patchedArguments = replacedArguments;
                rewriteState.rewrittenLongOptions.insert(optionName);
            }
        }
        for (const QString &prefix : rewritablePrefixes) {
            const QString replacementPath = tempPrefixPaths.value(prefix);
            if (replacementPath.isEmpty() || rewriteState.rewrittenPrefixes.contains(prefix))
                continue;

            const QStringList replacedArguments =
                replacePrefixedPath(patchedArguments, prefix, replacementPath);
            if (replacedArguments != patchedArguments) {
                patchedArguments = replacedArguments;
                rewriteState.rewrittenPrefixes.insert(prefix);
            }
        }
        patchedArguments.append(QStringLiteral("--dump-script-json"));
        patchedArguments.append(jsonPath);
        const QStringList expandedPatchedArguments = expandArgumentsForLookup(patchedArguments);

        const bool replacedDependencyFilePath =
            recursivelyRewrittenLongOptions.contains(QStringLiteral("--dependency-file"));
        const bool replacedOutImplibPath =
            recursivelyRewrittenLongOptions.contains(QStringLiteral("--out-implib"));
        const bool replacedOutputDefPath =
            recursivelyRewrittenLongOptions.contains(QStringLiteral("--output-def"));
        const bool replacedPluginResolutionPath =
            recursivelyRewrittenPrefixes.contains(QStringLiteral("-plugin-opt=-fresolution="));

        const ProcessResult patchedResult = runProcess(resolvedPatchedLinkerPath, patchedArguments);
        QStringList patchedLog;
        patchedLog << QStringLiteral("Patched command: %1")
                          .arg(joinCommandLine(resolvedPatchedLinkerPath, patchedArguments))
                   << QStringLiteral("Patched temporary output: %1").arg(tempOutputPath)
                   << QStringLiteral("Patched temporary map: %1")
                          .arg(tempMapPath.isEmpty() ? QStringLiteral("<unchanged>") : tempMapPath)
                   << QStringLiteral("Patched temporary dependency file: %1")
                          .arg(tempDependencyFilePath.isEmpty() ? QStringLiteral("<unchanged>")
                                                                : tempDependencyFilePath)
                   << QStringLiteral("Patched temporary out-implib: %1")
                          .arg(tempOutImplibPath.isEmpty() ? QStringLiteral("<unchanged>")
                                                           : tempOutImplibPath)
                   << QStringLiteral("Patched temporary output-def: %1")
                          .arg(tempOutputDefPath.isEmpty() ? QStringLiteral("<unchanged>")
                                                           : tempOutputDefPath)
                   << QStringLiteral("Patched temporary plugin resolution: %1")
                          .arg(tempPluginResolutionPath.isEmpty() ? QStringLiteral("<unchanged>")
                                                                  : tempPluginResolutionPath)
                   << QStringLiteral("Patched JSON output: %1").arg(jsonPath)
                   << QStringLiteral("Patched response files created: %1").arg(responseFileCounter)
                   << QStringLiteral("Output path rewritten: %1")
                          .arg(rewriteStatus(true,
                                             recursivelyReplacedOutputPath,
                                             QStringLiteral("fallback append/replace")))
                   << QStringLiteral("Map path rewritten: %1")
                          .arg(rewriteStatus(!tempMapPath.isEmpty(),
                                             recursivelyReplacedMapPath,
                                             QStringLiteral("fallback replace")))
                   << QStringLiteral("Dependency file path rewritten: %1")
                          .arg(rewriteStatus(!tempDependencyFilePath.isEmpty(),
                                             replacedDependencyFilePath,
                                             QStringLiteral("fallback replace")))
                   << QStringLiteral("Out-implib path rewritten: %1")
                          .arg(rewriteStatus(!tempOutImplibPath.isEmpty(),
                                             replacedOutImplibPath,
                                             QStringLiteral("fallback replace")))
                   << QStringLiteral("Output-def path rewritten: %1")
                          .arg(rewriteStatus(!tempOutputDefPath.isEmpty(),
                                             replacedOutputDefPath,
                                             QStringLiteral("fallback replace")))
                   << QStringLiteral("Plugin resolution path rewritten: %1")
                          .arg(rewriteStatus(!tempPluginResolutionPath.isEmpty(),
                                             replacedPluginResolutionPath,
                                             QStringLiteral("fallback replace")))
                   << QStringLiteral("Patched exit code: %1").arg(patchedResult.exitCode);
        if (!rewritableLongOptions.isEmpty()) {
            patchedLog << QStringLiteral("Long output option rewrite statuses:");
            for (const QString &optionName : rewritableLongOptions) {
                const QString tempPath = tempLongOptionPaths.value(optionName);
                patchedLog << QStringLiteral("  %1 => temp: %2 | rewritten: %3")
                                  .arg(optionName,
                                       tempPath.isEmpty() ? QStringLiteral("<unchanged>") : tempPath,
                                       rewriteStatus(!tempPath.isEmpty(),
                                                     recursivelyRewrittenLongOptions.contains(optionName),
                                                     rewriteState.rewrittenLongOptions.contains(optionName)
                                                         ? QStringLiteral("fallback replace")
                                                         : QString()));
            }
        }
        if (!rewritablePrefixes.isEmpty()) {
            patchedLog << QStringLiteral("Output prefix rewrite statuses:");
            for (const QString &prefix : rewritablePrefixes) {
                const QString tempPath = tempPrefixPaths.value(prefix);
                patchedLog << QStringLiteral("  %1 => temp: %2 | rewritten: %3")
                                  .arg(prefix,
                                       tempPath.isEmpty() ? QStringLiteral("<unchanged>") : tempPath,
                                       rewriteStatus(!tempPath.isEmpty(),
                                                     recursivelyRewrittenPrefixes.contains(prefix),
                                                     rewriteState.rewrittenPrefixes.contains(prefix)
                                                         ? QStringLiteral("fallback replace")
                                                         : QString()));
            }
        }
        patchedLog.append(formatArgumentDump(QStringLiteral("Expanded patched linker arguments"),
                                             expandedPatchedArguments));
        if (!patchedResult.started)
            patchedLog << QStringLiteral("Patched start error: %1").arg(patchedResult.errorString);
        if (!patchedResult.stdOut.isEmpty())
            patchedLog << QStringLiteral("Patched stdout:\n%1").arg(patchedResult.stdOut.trimmed());
        if (!patchedResult.stdErr.isEmpty())
            patchedLog << QStringLiteral("Patched stderr:\n%1").arg(patchedResult.stdErr.trimmed());
        appendLogLines(patchedLog);

        if (!patchedResult.started || patchedResult.exitCode != 0) {
            const QString message = QStringLiteral(
                "Patched linker failed, but the original linker succeeded. Build result is preserved.");
            appendLogLines({QStringLiteral("WARNING: %1").arg(message)});
            writeToStandardHandle(stderr, QStringLiteral("[ld_sniffer] %1\n").arg(message));
            if (!patchedResult.stdErr.isEmpty()) {
                writeToStandardHandle(
                    stderr,
                    QStringLiteral("[ld_sniffer] patched stderr:\n%1\n").arg(patchedResult.stdErr));
            }
        }
    }

    emitConsoleSummary();
    return originalResult.exitCode;
}
