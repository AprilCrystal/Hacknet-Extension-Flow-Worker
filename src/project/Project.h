#pragma once

#include <QString>

namespace hefw {

struct Project
{
    QString file;
    QString error;
    bool pathfinder = false;
    static QString changeTarget(const QString &file, bool pathfinder);

    static Project create(const QString &directory, bool pathfinder = false);
    static Project importExtension(const QString &directory, bool pathfinder = false);
    static Project open(const QString &file);
};

}
