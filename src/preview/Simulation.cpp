#include "Simulation.h"
#include <QFileInfo>
#include <cmath>

namespace hefw {
namespace {
QStringList splitFlags(QString text)
{
    QStringList result;
    for (const auto &part : text.split(',', Qt::SkipEmptyParts))
        if (!part.trimmed().isEmpty()) result << part.trimmed();
    return result;
}
}

const GameElement *Simulation::element(const ElementRef &ref) const
{
    auto it = index.files.constFind(ref.path);
    return it == index.files.cend() || ref.id < 0 || ref.id >= it->elements.size()
        ? nullptr : &it->elements.at(ref.id);
}

void Simulation::record(ElementRef ref, QString text)
{
    if (history.size() >= 500) history.removeFirst();
    history.append({ref,text.left(512),now});
}

void Simulation::reset(const GameIndex &source, bool skipStartingActions)
{
    *this = Simulation{};
    index = source;
    QString start, actions;
    ElementRef startup;
    const bool pf = index.disk && index.disk->pathfinder;
    for (auto [path,doc] : std::as_const(index.files).asKeyValueRange()) {
        if (doc.elements.isEmpty()) continue;
        const auto &root = doc.elements.first();
        if (doc.kind == ResourceKind::Faction)
            ranks[path] = root.attributes.value("playerVal").toInt();
        if (doc.kind == ResourceKind::Extension) {
            for (const auto &e : doc.elements) {
                if (e.parent != 0) continue;
                if (e.tag == "StartingMission") start = e.target;
                if (e.tag == "StartingActions") { actions = e.target; startup = {path,e.ordinal}; }
                if (pf && e.tag == "StartingVisibleNodes")
                    for (const auto &id : PathfinderAdapter::visibleNodes(e.text)) shown.insert(id.toCaseFolded());
                if (e.tag == "StartingTheme") theme = e.text;
            }
        }
    }
    if (!start.isEmpty()) enter(start);
    if (pf && !actions.isEmpty()) {
        drain();
        record(startup,skipStartingActions ? "PF · 跳过读档时的 StartingActions" : "PF · 节点加载后运行 StartingActions");
    }
    if (!actions.isEmpty() && !(pf && skipStartingActions)) load(actions);
    drain();
}

void Simulation::enqueue(ElementRef ref)
{
    const auto *e = element(ref);
    if (!e || stopped) return;
    if (pending.size() >= 4096 || serial >= 50000) {
        stopped = true;
        record(ref,"已暂停 · 事件数量超出上限，请检查循环");
        return;
    }
    const double delay = e->role == Role::Action && std::isfinite(e->delay) ? qMax(0.,e->delay) : 0;
    pending.insert({now + delay,++serial},ref);
}

void Simulation::children(ElementRef ref)
{
    auto doc = index.files.constFind(ref.path);
    if (doc == index.files.cend()) return;
    for (int n = ref.id+1; n < doc->elements.size(); ++n) {
        const auto &e = doc->elements.at(n);
        if (e.parent < ref.id) break;
        if (e.parent == ref.id && e.role == Role::Action) enqueue({ref.path,n});
    }
}

void Simulation::load(QString path)
{
    auto doc = index.files.constFind(path);
    if (doc == index.files.cend() || doc->kind != ResourceKind::Actions || doc->malformed) return;
    for (const auto &e : doc->elements) {
        if (e.role != Role::Condition) continue;
        if (waiting.size() >= 4096) {
            stopped = true;
            record({path,0},"已暂停 · 待触发条件过多");
            break;
        }
        waiting.append({path,e.ordinal});
    }
}

void Simulation::enter(QString path)
{
    auto doc = index.files.constFind(path);
    if (doc == index.files.cend() || doc->kind != ResourceKind::Mission || doc->malformed) return;
    mission = path;
    completed = false;
    record({path,0},"进入 " + QFileInfo(path).fileName());
    for (const auto &e : doc->elements)
        if (e.tag == "missionStart") enqueue({path,e.ordinal});
}

void Simulation::complete()
{
    if (stopped || mission.isEmpty()) return;
    QString next;
    const auto previous = mission;
    auto doc = index.files.constFind(previous);
    if (doc == index.files.cend()) return;
    completed = true;
    for (const auto &e : doc->elements) {
        if (e.tag == "missionEnd") enqueue({previous,e.ordinal});
        if (e.role == Role::Next) next = e.target;
    }
    record({previous,0},"完成 " + QFileInfo(previous).fileName());
    drain();
    if (mission == previous && !stopped) {
        mission.clear();
        if (!next.isEmpty()) enter(next);
        drain();
    }
}

void Simulation::check()
{
    auto match = [&](QString names, bool positive) {
        for (const auto &name : splitFlags(names))
            if (flags.contains(name) != positive) return false;
        return true;
    };
    QList<ElementRef> remaining;
    for (const auto &ref : std::as_const(waiting)) {
        const auto *e = element(ref);
        if (!e) continue;
        const auto &a = e->attributes;
        const bool permitted = completed || a.value("needsMissionComplete").compare("true",Qt::CaseInsensitive) != 0;
        bool ready = permitted && e->plugin.isEmpty() && (e->tag == "Instantly" ||
            (e->tag == "HasFlags" && match(a.value("requiredFlags"),true)) ||
            (e->tag == "DoesNotHaveFlags" && index.disk && index.disk->pathfinder && match(a.value("Flags"),false)));
        if (ready) children(ref);
        else remaining.append(ref);
    }
    waiting = remaining;
}

void Simulation::changeRank(QString id, int delta)
{
    if (stopped || !ranks.contains(id)) return;
    ranks[id] += delta;
    if (delta) record({id,0},QString("Rank %1%2 → %3").arg(delta > 0 ? "+" : "").arg(delta).arg(ranks[id]));
    auto doc = index.files.constFind(id);
    for (const auto &e : doc->elements) {
        if (e.role != Role::Trigger) continue;
        const auto key = id + "|" + QString::number(e.ordinal);
        bool ok;
        int threshold = e.attributes.value("ValueRequired").toInt(&ok);
        if (!ok || fired.contains(key) || ranks[id] < threshold) continue;
        const auto required = splitFlags(e.attributes.value("Flags"));
        if (!std::all_of(required.begin(),required.end(),[&](const auto &v){return flags.contains(v);})) continue;
        fired.insert(key);
        record({id,e.ordinal},"阵营触发 · Rank ≥ " + QString::number(threshold));
        children({id,e.ordinal});
    }
    if (!running) drain();
}

void Simulation::changeFlags(QString values, bool add)
{
    if (stopped) return;
    for (const auto &v : splitFlags(values)) {
        if (add) flags.insert(v);
        else flags.remove(v);
    }
    if (!faction.isEmpty()) changeRank(faction,0);
    if (!running) drain();
}

void Simulation::fire(int position)
{
    if (stopped || position < 0 || position >= waiting.size()) return;
    const auto ref = waiting.takeAt(position);
    record(ref,"手动满足 · " + element(ref)->tag);
    children(ref);
    drain();
}

void Simulation::simulate(ElementRef ref)
{
    const auto *e = element(ref);
    if (stopped || !e) return;
    if (e->role == Role::Trigger || e->role == Role::Condition) {
        waiting.removeOne(ref);
        record(ref,"手动触发 · " + e->tag);
        children(ref);
    } else if (ref.id == 0) {
        switch (index.files.value(ref.path).kind) {
        case ResourceKind::Actions: load(ref.path); break;
        case ResourceKind::Mission: enter(ref.path); break;
        case ResourceKind::Faction: faction = ref.path; break;
        default: record(ref,"仅预览 · " + e->tag); break;
        }
    } else enqueue(ref);
    drain();
}

void Simulation::advance()
{
    if (stopped || pending.isEmpty()) return;
    now = pending.firstKey().first;
    drain();
}

void Simulation::drain()
{
    running = true;
    check();
    int steps = 0;
    while (!stopped && !pending.isEmpty() && pending.firstKey().first <= now) {
        const bool effect = pending.firstKey() == screenEnd;
        auto ref = pending.first();
        pending.erase(pending.begin());
        if (++steps > 1024) {
            stopped = true;
            record(ref,"已暂停 · 同刻事件超过 1024，请检查循环");
            break;
        }
        if (effect) {
            screenEnd = {-1,-1};
            record(ref,"计时结束 · " + element(ref)->target);
            load(element(ref)->target);
        } else dispatch(ref);
        check();
    }
    running = false;
}
void Simulation::dispatch(ElementRef ref)
{
    const auto &e = *element(ref);
    const auto &a = e.attributes;
    const auto target = a.value("TargetComp",a.value("Target")).toCaseFolded();
    if (!e.plugin.isEmpty()) {
        record(ref,"Mod · " + e.tag + " · 效果未知 · " + e.plugin);
        return;
    }
    if (e.role != Role::Action && e.role != Role::Command) {
        record(ref,"仅预览 · " + e.tag);
        return;
    }
    QString label = e.tag;
    if (e.role == Role::Command || e.tag == "RunFunction") {
        const bool cmd = e.role == Role::Command;
        const auto function = cmd ? e.text : a.value("FunctionName");
        const int value = cmd ? a.value("val","1").toInt() : a.value("FunctionValue").toInt();
        const auto name = function.section(':',0,0), param = function.section(':',1);
        label = function;
        if (name == "addFlags" || name == "removeFlags") changeFlags(param,name == "addFlags");
        else if (name == "setFaction") {
            faction = index.factions.value(param.toCaseFolded());
            if (faction.isEmpty()) label += " · 未解析阵营";
        } else if (name == "addRank" || name == "addRankSilent" || name == "addRankFaction") {
            const auto path = name == "addRankFaction" ? index.factions.value(param.toCaseFolded()) : faction;
            if (path.isEmpty()) label += " · 未指定阵营";
            else changeRank(path,value);
        } else if (name == "loadConditionalActions") load(e.target);
        else if (name == "playCustomSong" || name == "playCustomSongImmediatley") music = e.links.value("BGM",param);
        else label += " · 未模拟";
    } else if (e.tag == "AddConditionalActions") load(e.target);
    else if (e.tag == "StartScreenBleedEffect" || e.tag == "CancelScreenBleedEffect") {
        pending.remove(screenEnd);
        screenEnd = {-1,-1};
        if (e.tag == "StartScreenBleedEffect" && !e.target.isEmpty()) {
            auto duration = a.value("TotalDurationSeconds").toDouble();
            if (duration > 0 && std::isfinite(duration)) {
                screenEnd = {now + duration,++serial};
                pending.insert(screenEnd,ref);
            } else label += " · 时长无效";
        }
    }
    else if (e.tag == "LoadMission") enter(e.target);
    else if (e.tag == "AddIRCMessage") chat[target].append(a.value("Author") + "  ›  " + e.text);
    else if (e.tag == "AddMissionToHubServer" && !e.target.isEmpty()) contracts[target].append(e.target);
    else if (e.tag == "RemoveMissionFromHubServer") contracts[target].removeAll(e.target);
    else if (e.tag == "ShowNode") { hidden.remove(target); shown.insert(target); }
    else if (e.tag == "HideNode") { shown.remove(target); hidden.insert(target); }
    else if (e.tag == "HideAllNodes") {
        shown.clear();
        for (const auto &id : index.computers.keys()) hidden.insert(id);
    } else if (e.tag == "SwitchToTheme") theme = a.value("ThemePathOrName");
    else if (e.tag == "LaunchHackScript") label += " · 仅时间轴 · " + e.target;
    else label += " · 未模拟";
    record(ref,label);
}
}
