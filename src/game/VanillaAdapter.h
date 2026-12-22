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
    // note 是紧贴此元素的注释。groupNote 是元素内部不属于任何条目的注释。
    QString note, groupNote;
};

// 归属于 pos 处条目的注释的起点，没有时返回 pos。
int commentStart(const QString &source, int pos);

// 诊断级别只由稳定编号决定，显示文案可以随意调整或翻译。
bool isError(const QString &code);

struct GameIssue
{
    int line;
    QString code;
    QString message;
};

struct GameReport
{
    QString path;
    int line;
    QString code, message;
    bool error() const { return isError(code); }
    bool operator==(const GameReport &) const = default;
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
    // 源码的 SHA-256，用于对应稳定标识。
    QString digest;
    // 以下为引用分析的结果。内容和所依赖的文件都未变化时直接沿用。
    // edges 为引用的目标文件，gaps 和 notes 为检查结果，instant 为立即载入的条件文件。
    QStringList edges, instant;
    QList<GameReport> gaps, notes;
};
QString digest(const QString &source);

struct ProjectSnapshot
{
    bool pathfinder = false;
    PfCatalog mods;
    Definitions definitions;
    QMap<QString, QString> names;
    QMap<QString, GameResource> parsed;
    // 应当检查却未能检查的 XML 与 TXT，值为原因。
    QMap<QString, QString> unread;
    int reused = 0;
};

struct GameIndex
{
    std::shared_ptr<const ProjectSnapshot> disk;
    QMap<QString, GameResource> files;
    // 目标文件到引用它的文件，同一目标的引用按路径排序。
    QMultiMap<QString, QString> callers;
    QMap<QString, QString> computers, factions;
    using Report = GameReport;
    QList<Report> reports;
    // 编辑器问题列表与发布检查共用的完整结果。
    QList<Report> findings() const;
};

namespace Content {
GameResource script(const QString &path, const QString &source);
// 登记计算机和阵营的 ID。
void catalog(GameIndex &index);
void resolve(const GameIndex &index, GameResource &doc);
QStringList entries(const QString &table, bool pf);
QStringList templates();
QString templateText(const QString &type, const QString &id);
}

class PathfinderAdapter
{
public:
    static void resolve(const GameIndex &index, GameResource &doc);
    static QStringList visibleNodes(const QString &text);
};

class VanillaAdapter
{
public:
    static GameResource parse(const QString &path, const QString &source, const PfCatalog *mods = nullptr);
    static GameIndex scan(const QString &root, const QMap<QString, QByteArray> &buffers,
                          std::shared_ptr<const ProjectSnapshot> disk = {}, bool pathfinder = false, bool refresh = false,
                          const QString &definitionRoot = {}, const GameIndex *previous = nullptr);
};
}
