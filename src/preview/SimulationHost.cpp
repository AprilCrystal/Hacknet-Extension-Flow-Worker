#include "SimulationHost.h"
#include "ui/FileTabs.h"

namespace hefw {
SimulationHost::SimulationHost(FileTabs *tabs) : QObject(tabs), m_tabs(tabs)
{
    m_timer.setInterval(50);
    connect(&m_timer, &QTimer::timeout, this, [this] {
        const int before = sim.revision;
        // 系统休眠或界面卡顿后不一次补上全部时间。
        double next = sim.now + qMin(1000LL, m_clock.restart()) / 1000. * m_speed;
        if (m_autoPause) next = qMin(next,sim.nextTime());
        sim.advanceTo(next);
        if (sim.stopped || (m_autoPause && sim.processes.isEmpty())) play(false);
        if (sim.revision != before) emit changed();
        else emit ticked();
    });
    connect(tabs, &FileTabs::rootChanged, this, [this] {
        play(false);
        m_steps.clear();
        m_skip = false;
        m_began = QDateTime::currentDateTime();
        sim.reset({});
        emit reloaded();
        emit changed();
    });
    connect(tabs, &FileTabs::indexChanged, this, &SimulationHost::reload);
}

void SimulationHost::reload()
{
    const auto &index = m_tabs->index();
    bool same = index.disk == sim.index.disk && index.files.size() == sim.index.files.size();
    if (same)
        for (const auto &[path, doc] : index.files.asKeyValueRange()) {
            const auto old = sim.index.files.constFind(path);
            if (old == sim.index.files.cend() || old->source != doc.source || old->malformed != doc.malformed) { same = false; break; }
        }
    if (same) return;
    const double at = sim.now;
    sim.reset(index, m_skip);
    for (const auto &step : std::as_const(m_steps)) {
        sim.advanceTo(step.at);
        step.run(sim);
    }
    sim.advanceTo(at);
    emit reloaded();
    emit changed();
}

void SimulationHost::act(std::function<void(Simulation &)> action)
{
    // 操作很多时只保留状态，不再支持重放更早的部分。
    if (m_steps.size() < 2000) m_steps.append({sim.now, action});
    action(sim);
    emit changed();
}

void SimulationHost::fire(int position)
{
    const auto ref = sim.waiting.value(position, ElementRef{{}, -1});
    const auto *e = sim.element(ref);
    if (!e) return;
    // 条件的位置会随编辑变化，重放时按身份查找。
    act([path = ref.path, uuid = e->uuid](Simulation &s) {
        for (int i = 0; i < s.waiting.size(); ++i)
            if (const auto *other = s.element(s.waiting.at(i)); other && s.waiting.at(i).path == path && other->uuid == uuid) return s.fire(i);
    });
}

void SimulationHost::command(const QString &line)
{
    const auto before = sim.processes.size();
    act([line](Simulation &s) { s.command(line); });
    // 暂停中启动程序时只播放到最后一个程序结束，不让场景继续空跑。
    if (!playing() && sim.processes.size() > before) {
        play(true);
        m_autoPause = true;
    } else if (m_autoPause && sim.processes.isEmpty()) play(false);
}

void SimulationHost::step()
{
    sim.advance();
    emit changed();
}

void SimulationHost::reset(bool skipStartingActions)
{
    if (m_autoPause) play(false);
    m_steps.clear();
    m_skip = skipStartingActions;
    m_began = QDateTime::currentDateTime();
    sim.reset(m_tabs->index(), skipStartingActions);
    m_clock.restart();
    emit reloaded();
    emit changed();
}

void SimulationHost::play(bool on)
{
    if (on == playing()) return;
    m_autoPause = false;
    if (on && !sim.stopped) {
        m_clock.start();
        m_timer.start();
    } else m_timer.stop();
    emit playingChanged(playing());
}
}
