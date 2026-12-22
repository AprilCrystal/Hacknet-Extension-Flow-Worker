#pragma once

#include "game/VanillaAdapter.h"
#include <QRectF>
#include <QSet>
#include <QJsonObject>

namespace hefw {

enum class FlowKind { Start, Mission, Branch, Event, File, Condition, Action, Mounted, Trigger, Missing, Floating, Resource, Script };

struct FlowNode
{
    FlowKind kind;
    QString title, detail, path;
    int line = 1;
    double seconds = 0;
    QRectF box;
    QString tooltip;
    int ordinal = 0;
    QString key;
    int group = -1;
    bool mod = false;
    // viewId 由触发链上的对象标识推出，插入或交换其他引用时保持不变。
    // priorId 和 legacyKey 只用于识别旧版布局。
    QString viewId, priorId, legacyKey;
    // 源码对象标识加节点种类。
    QString object;
    // 同一条件内有多个动作时的 XML 顺序，从 1 开始。
    int order = 0;
    // 末尾任务的终点。
    bool finish = false;
    // 用户调整过的竖直距离。横向表示时刻，不可调整。
    double shift = 0;
    // 源码注释。同一条目连续展示多个节点时只记在第一个。
    QString note;
    // 条件写在箭头上的文字和附加要求。其他节点为空。
    QString phrase, clause;
    // 组内编辑使用：条目的主要内容、所在的 XML 父元素、延迟和分组起点的时刻。
    QString summary;
    int owner = -1;
    double delay = 0, base = 0;
    // 文件内容已在此节点下展开。跳转到任务或阵营的文件节点不展开。
    bool expanded = false;
    // 从 ShowChapterTitle 推断，仅用于导航，不写入 Phase。
    QString chapter;
};

// 触发条件的一句话描述。extra 返回附加要求。
QString conditionText(const GameElement &e, QString *extra = nullptr);
// 条目的主要内容，用于时间轴上的方块。
QString entrySummary(const GameElement &e);

struct FlowEdge
{
    int from, to;
    bool loop = false;
    bool branch = false;
    int targetNode = 0;
    bool merge = false;
};

// 用户手动指定的跨任务触发，只存在于布局数据。
struct FlowLink
{
    QString id;
    int fromSection, fromNode, toSection, toNode;
};

struct FlowSection
{
    QString path;
    QList<FlowNode> nodes;
    QList<FlowEdge> edges;
    QList<QRectF> groups;
    double height = 0;
    bool truncated = false;
    QString phase, phaseName, owner;
    QStringList groupNames, groupKeys;
    // 游离轴相对所属时间轴的位置，或用户对任务时间轴的位置调整。
    QPointF offset;
    int lane = 0;
    bool upward = false;
    QList<int> parents() const;
    int find(const QString &key) const;
    QStringList chain(int node) const;
    // 标题与全部分组占用的范围，相对标题左上角。
    QRectF extent(bool folded = false) const;
    bool floating() const { return nodes.first().kind == FlowKind::Floating; }
};

// 上次生成的时间轴。内容和所引用的文件都未变化时直接沿用。
struct FlowCache
{
    struct Entry
    {
        // raw 为展开结果，ready 为分组和排列后的结果。
        FlowSection raw, ready;
        QHash<QString, GameResource> uses;
        bool finish = false;
    };
    QHash<QString, Entry> entries;
    QJsonObject groups, shifts;
};

struct FlowLayout
{
    QList<FlowSection> sections;
    QList<FlowEdge> routes;
    QList<FlowLink> links;
    QStringList lostLinks;
    QSet<QString> stale;
    static FlowLayout resource(const GameIndex &index, const QString &path, const QJsonObject &layout);
    static FlowLayout build(const GameIndex &index, const QJsonObject &layout = {}, FlowCache *cache = nullptr);
    // 将布局锚点升级到稳定标识，并按记录的触发链找回被移动的节点。
    // 只在匹配唯一时改动。moved 表示有锚点换了位置。
    QJsonObject anchor(QJsonObject layout, bool *moved = nullptr) const;
};
}
