#pragma once
#include "Definitions.h"
#include <QMap>
#include <QStringList>
#include <memory>

namespace hefw {

enum class ResourceKind { Other, Extension, Mission, Actions, Computer, Faction, HackScript, Theme, Person };
enum class Role { Field, Entry, Goal, Next, Branch, Command, Condition, Action, Mail, Daemon, Trigger, Script };

struct ModEntry
{
    QString kind, name, type, dll, source;
    QStringList fields;
    QString table, tag, content, contentKind;
    QMap<QString,QString> fieldKinds;
    bool delayable = false;
    QString initial() const;
    bool operator==(const ModEntry &) const = default;
};

struct PfCatalog
{
    QMap<QString, QString> plugins;
    QList<ModEntry> entries;
    QMap<QString, int> lookup;
    QStringList warnings;
    struct Metadata { QByteArray digest, data; };
    QMap<QString,Metadata> metadata;
    int reused = 0;
    static PfCatalog scan(const QString &root, const PfCatalog *previous = nullptr);
    QStringList choices(const QString &table) const;
    const ModEntry *find(const QString &table, const QString &name) const;
};

struct GameElement
{
    QString tag;
    QString plugin, customTable, contentField;
    QStringList portSummary;
    bool delayableMod = false;
    QStringList customFields;
    QString text;
    QMap<QString, QString> attributes;
    int line = 1;
    int parent = -1;
    Role role = Role::Field;
    QMap<QString,QString> links;
    QString reference;
    QString target;
    ResourceKind expected = ResourceKind::Other;
    double delay = 0;
    QString uuid;
    int ordinal = 0;
    int begin = -1, openEnd = -1, closeBegin = -1, end = -1;
};

struct GameIssue
{
    int line;
    QString message;
};

struct GameResource
{
    ResourceKind kind = ResourceKind::Other;
    QList<GameElement> elements;
    QList<GameIssue> issues;
    bool malformed = false;
    QString source;
    bool editable = false;
    QString uuid;
};

struct ProjectSnapshot
{
    bool pathfinder = false;
    PfCatalog mods;
    Definitions definitions;
    QMap<QString, QString> names;
    QMap<QString, GameResource> parsed;
    int reused = 0;
};

struct GameIndex
{
    std::shared_ptr<const ProjectSnapshot> disk;
    QMap<QString, GameResource> files;
    QMultiMap<QString, QString> callers;
    QMap<QString, QString> computers, factions;
    struct Report { QString path; int line; QString message; bool error; };
    QList<Report> reports;
};

namespace Content {
GameResource script(const QString &path, const QString &source);
void resolve(GameIndex &index);
QStringList entries(const QString &table, bool pf);
QStringList templates();
QString templateText(const QString &type, const QString &id);
}

class PathfinderAdapter
{
public:
    static void resolve(GameIndex &index);
    static QStringList visibleNodes(const QString &text);
};

class VanillaAdapter
{
public:
    static GameResource parse(const QString &path, const QString &source, const PfCatalog *mods = nullptr);
    static GameIndex scan(const QString &root, const QMap<QString, QByteArray> &buffers,
                          std::shared_ptr<const ProjectSnapshot> disk = {}, bool pathfinder = false, bool refresh = false);
};
}
