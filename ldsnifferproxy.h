#ifndef LDSNIFFERPROXY_H
#define LDSNIFFERPROXY_H

#include <QStringList>

class LdSnifferProxy
{
public:
    static int runInvocation(const QStringList &arguments);
};

#endif // LDSNIFFERPROXY_H
