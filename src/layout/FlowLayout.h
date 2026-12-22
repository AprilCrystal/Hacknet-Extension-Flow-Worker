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
    QString viewId, legacyKey;
};

struct FlowEdge
{
    int from, to;
    bool loop = false;
    bool branch = false;
    int targetNode = 0;
    bool merge = false;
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
    QPointF offset;
    int lane = 0;
    bool upward = false;
    bool floating() const { return nodes.first().kind == FlowKind::Floating; }
};

struct FlowLayout
{
    QList<FlowSection> sections;
    QList<FlowEdge> routes;
    QSet<QString> stale;
    static FlowLayout resource(const GameIndex &index, const QString &path, const QJsonObject &layout);
    static FlowLayout build(const GameIndex &index, const QJsonObject &layout = {});
};
}
