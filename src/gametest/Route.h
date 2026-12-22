#pragma once
#include "preview/Simulation.h"
#include <QJsonObject>
#include <atomic>

namespace hefw {

// 从扩展开头走到指定任务的路线，由模拟推算，交给真实游戏逐步执行。
struct Route
{
    // 与 GameTestPlugin.cs 的 Perform 对应。mission 为执行前应当所在的任务，空表示没有任务。
    struct Step
    {
        QString kind, mission;
        // 节点、分支任务、合约任务、Flag，或延迟动作应当到达的任务。
        QString node, branch, contract, flag, until;
        bool admin = false;
        // 推进延迟动作的途中，当前任务会自行完成。
        bool ends = false;
    };
    // 模拟连续推进延迟动作的上限，与插件中的 DelayRounds 一致。
    static constexpr int delayRounds = 600;

    QString start, target;
    // 实际停留的任务。target 是分支任务时，为提供该分支的任务。
    QString arrive;
    // 途中依次完成的任务。
    QStringList missions;
    QList<Step> steps;
    // 剧情中走不到时为 false，此时直接载入目标任务。
    bool found = false;
    // 目标需要、但模拟中找不到来源的 Flag，由插件直接补上。
    QStringList assumed;
    // 目标没有任何目标条目且自动检查，游戏会立刻完成它。
    bool passing = false;

    // target 为空时从扩展开头开始。clears 见 GameTest::clearsBranches。
    static Route find(const GameIndex &index, const QString &target, const std::atomic_bool *stop = nullptr, bool clears = false);
    // 是否需要跳过前面的内容。
    bool jump() const { return !steps.isEmpty(); }
    QJsonObject plan(const QString &id, const QString &root, const QString &state) const;
};
}
