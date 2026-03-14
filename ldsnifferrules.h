#ifndef LDSNIFFERRULES_H
#define LDSNIFFERRULES_H

#include <QString>
#include <QStringList>

class LdSnifferRules
{
public:
    QStringList customFileSuffixes;
    QStringList customHandledOutputOptions;
    QStringList customKnownInputOrSearchOptions;
    QStringList customHandledOutputPrefixes;

    static int schemaVersion();
    static QString rulesFilePath();

    static QStringList builtInFileSuffixes();
    static QStringList builtInHandledOutputOptions();
    static QStringList builtInKnownInputOrSearchOptions();
    static QStringList builtInHandledOutputPrefixes();

    QStringList effectiveFileSuffixes() const;
    QStringList effectiveHandledOutputOptions() const;
    QStringList effectiveKnownInputOrSearchOptions() const;
    QStringList effectiveHandledOutputPrefixes() const;
    QStringList rewritableHandledOutputOptions() const;

    void normalize();

    static LdSnifferRules load(QString *warning = nullptr, bool *createdFile = nullptr);
    bool save(QString *error = nullptr) const;
};

#endif // LDSNIFFERRULES_H
