#pragma once
#include "Simulation.h"
#include <QDateTime>
#include <QElapsedTimer>
#include <QObject>
#include <QTimer>
#include <functional>

namespace hefw {
class FileTabs;

// 模拟面板和游戏预览共用的一份运行状态。修改文件后按原先的操作重放，保留预览进度。
class SimulationHost final : public QObject
{
    Q_OBJECT
public:
    explicit SimulationHost(FileTabs *tabs);
    Simulation sim;
    // 执行一次操作并记录，用于文件修改后的重放。
    void act(std::function<void(Simulation &)> action);
    void fire(int position);
    void step();
    void command(const QString &line);
    void reset(bool skipStartingActions = false);
    void play(bool on);
    bool playing() const { return m_timer.isActive(); }
    void setSpeed(double speed) { m_speed = speed; }
    double speed() const { return m_speed; }
    // 预览开始的时刻，用于显示消息时间。
    QDateTime began() const { return m_began; }

signals:
    // 状态变化。
    void changed();
    // 仅时间推进。
    void ticked();
    void playingChanged(bool on);
    // 项目内容更新，模拟已重放。
    void reloaded();

private:
    struct Step { double at; std::function<void(Simulation &)> run; };
    void reload();
    FileTabs *m_tabs;
    QList<Step> m_steps;
    QTimer m_timer;
    QElapsedTimer m_clock;
    QDateTime m_began = QDateTime::currentDateTime();
    double m_speed = 1;
    bool m_skip = false, m_autoPause = false;
};
}
