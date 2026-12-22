#pragma once
#include "game/VanillaAdapter.h"
#include <QPointF>
#include <QSet>

namespace hefw {
struct NetNode
{
    QString id, path, name, ip, icon;
    // 地图上的比例坐标，范围 0 至 1。
    QPointF location;
    QStringList links;
};

// 按游戏的载入顺序和规则推算节点在地图上的位置。随机位置由 ID 决定，每次打开保持一致。
struct NetLayout
{
    QMap<QString, NetNode> nodes;
    // 载入顺序，首个为玩家的计算机，末尾可能是自动创建的邮件服务器。
    QStringList order;
    static NetLayout build(const GameIndex &index);
    // 指定排列方式下的比例坐标。visible 按发现先后排列。
    QPointF position(const QString &id, const QString &sorting, const QStringList &visible, int frame = 0) const;
};
}
