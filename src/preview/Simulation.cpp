#include "Simulation.h"
#include "game/Text.h"
#include <QFileInfo>
#include <cmath>
#include <limits>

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
    ++revision;
    if (history.size() >= 500) history.removeFirst();
    history.append({ref,text.left(512),now});
}

void Simulation::reset(const GameIndex &source, bool skipStartingActions)
{
    *this = Simulation{};
    index = source;
    network = NetLayout::build(index);
    QString start, actions;
    QStringList visible;
    ElementRef startup;
    const bool pf = index.disk && index.disk->pathfinder;
    for (auto [path,doc] : std::as_const(index.files).asKeyValueRange()) {
        if (doc.elements.isEmpty()) continue;
        const auto &root = doc.elements.first();
        if (doc.kind == ResourceKind::Computer && !doc.malformed) {
            const auto id = root.attributes.value("id").trimmed().toCaseFolded();
            if (id.isEmpty()) continue;
            mount(id,path,doc);
            for (const auto *key : {"ip","name"})
                if (const auto alias = root.attributes.value(key).trimmed().toCaseFolded(); !alias.isEmpty() && !aliases.contains(alias)) aliases.insert(alias,id);
            for (const auto &e : doc.elements) {
                if (e.tag == "post" && e.parent > 0) {
                    const auto &host = doc.elements.at(e.parent).tag;
                    if (host == "IRCDaemon" || host == "DHSDaemon") say(id,e.attributes.value("user"),e.text,{path,e.ordinal});
                }
                if (e.tag == "missionHubServer")
                    for (auto [key,file] : e.links.asKeyValueRange())
                        if (key.startsWith("missionFolderPath") && index.files.value(file).kind == ResourceKind::Mission)
                            board[id].append({file,{},false,true});
            }
        }
        if (doc.kind == ResourceKind::Faction)
            ranks[path] = root.attributes.value("playerVal").toInt();
        if (doc.kind == ResourceKind::Extension) {
            for (const auto &e : doc.elements) {
                if (e.parent != 0) continue;
                if (e.tag == "StartingMission") start = e.target;
                if (e.tag == "StartingActions") { actions = e.target; startup = {path,e.ordinal}; }
                if (e.tag == "StartingVisibleNodes") visible += PathfinderAdapter::visibleNodes(e.text);
                if (e.tag == "StartingTheme") theme = e.text;
            }
        }
    }
    for (const auto &id : std::as_const(visible)) reveal(nodeId(id));
    latest.clear();
    if (!start.isEmpty()) enter(start);
    if (pf && !actions.isEmpty()) {
        drain();
        record(startup,skipStartingActions ? tr("PF · 跳过读档时的 StartingActions") : tr("PF · 节点加载后运行 StartingActions"));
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
        record(ref,tr("已暂停 · 事件数量超出上限，请检查循环"));
        return;
    }
    const double delay = e->role == Role::Action && std::isfinite(e->delay) ? qMax(0.,e->delay) : 0;
    pending.insert({now + delay,++serial},ref);
    if (closingScope) closing.insert(serial);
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
            record({path,0},tr("已暂停 · 待触发条件过多"));
            break;
        }
        waiting.append({path,e.ordinal});
        if (closingScope) closingWaits.insert(path + "|" + QString::number(e.ordinal));
    }
}

void Simulation::enter(QString path, bool send)
{
    auto doc = index.files.constFind(path);
    if (doc == index.files.cend() || doc->kind != ResourceKind::Mission || doc->malformed) return;
    mission = path;
    completed = false;
    ticked.clear();
    contractHost.clear();
    entered = now;
    // 流程仍在继续，先前的结束命令不再代表终点。
    lastMission.clear();
    closing.clear();
    closingWaits.clear();
    closingScope = false;
    finished = -1;
    record({path,0},tr("进入 ") + QFileInfo(path).fileName());
    // nextMission 的 IsSilent 控制本任务自己的邮件。
    bool letter = false, silent = false;
    for (const auto &e : doc->elements) {
        if (e.tag == "email") letter = true;
        if (e.role == Role::Next && e.attributes.contains("IsSilent"))
            silent = e.attributes.value("IsSilent").compare("false",Qt::CaseInsensitive) != 0;
    }
    if (letter && !silent && send) mails.append({now,path});
    for (const auto &e : doc->elements)
        if (e.tag == "missionStart") enqueue({path,e.ordinal});
}

void Simulation::complete(const QString &branch)
{
    if (!stopped && branch.isEmpty() && !contractHost.isEmpty() && index.files.contains(mission)) finishContract();
    else finish(branch);
}

void Simulation::finish(const QString &branch)
{
    const auto previous = branch.isEmpty() ? mission : branch;
    const auto doc = index.files.constFind(previous);
    if (stopped || mission.isEmpty() || doc == index.files.cend()) return;
    const auto current = mission;
    completed = true;
    // 目标达成后，等待任务完成的条件先于回信触发。
    drain();
    if (stopped) return;
    if (mission != current) {
        record({previous,0},tr("任务已被替换，不再执行结束命令"));
        return;
    }
    QString next;
    const bool last = std::none_of(doc->elements.cbegin(),doc->elements.cend(),[](const auto &e) {
        return (e.role == Role::Next || e.role == Role::Branch) && !e.reference.isEmpty();
    });
    for (const auto &e : doc->elements) if (e.role == Role::Next) next = e.target;
    record({previous,0},tr("完成 ") + QFileInfo(previous).fileName());
    ++missionsDone;
    // 游戏先载入后续任务，再执行本任务的结束命令。
    mission.clear();
    contractHost.clear();
    if (!next.isEmpty()) enter(next);
    if (last) lastMission = previous;
    closingScope = last;
    for (const auto &e : doc->elements)
        if (e.tag == "missionEnd") enqueue({previous,e.ordinal});
    closingScope = false;
    drain();
}

void Simulation::finishContract()
{
    const auto previous = mission, host = contractHost;
    completed = true;
    drain();
    if (stopped || mission != previous) return;
    const auto &doc = index.files.constFind(previous).value();
    record({previous,0},tr("完成合约 ") + QFileInfo(previous).fileName());
    ++missionsDone;
    mission.clear();
    contractHost.clear();
    for (const auto &e : doc.elements)
        if (e.tag == "missionEnd") enqueue({previous,e.ordinal});
    drain();
    const auto *hub = daemon(host,"DHSDaemon");
    if (hub && hub->attributes.value("addsFactionPointOnMissionComplete").compare("false",Qt::CaseInsensitive) && !faction.isEmpty()) changeRank(faction,1);
    QString name = "UNKNOWN";
    for (const auto &e : doc.elements) if (e.tag == "posting") name = e.attributes.value("title",name);
    say(host,"Channel",QString("CONTRACT COMPLETE: %1 completed contract \"%2\"").arg(player(),name));
    // 完成一份后，同一批合约全部归档。
    board.remove(host);
    syncContracts(host);
}

bool Simulation::goalDone(const GameElement &goal) const
{
    if (ticked.contains(goal.ordinal)) return true;
    const auto type = goal.attributes.value("type").toLower();
    if (type == "hasflag") return flags.contains(goal.attributes.value("target"));
    if (type == "getadmin") return admins.contains(targetOf(goal));
    if (type == "delay") return now - entered >= goal.attributes.value("time").toDouble();
    return fileGoal(goal);
}

bool Simulation::ready() const
{
    if (completed) return true;
    const auto doc = index.files.constFind(mission);
    if (mission.isEmpty() || doc == index.files.cend()) return false;
    return std::all_of(doc->elements.cbegin(),doc->elements.cend(),[this](const auto &e) { return e.role != Role::Goal || goalDone(e); });
}

void Simulation::tick(int goal, bool done)
{
    if (stopped || mission.isEmpty()) return;
    if (done) ticked.insert(goal);
    else ticked.remove(goal);
    ++revision;
    drain();
}

QStringList Simulation::branches() const
{
    QStringList out;
    for (const auto &e : index.files.value(mission).elements)
        if (e.role == Role::Branch && !e.target.isEmpty()) out << e.target;
    return out;
}

QString Simulation::nodeId(const QString &text) const
{
    const auto key = text.trimmed().toCaseFolded();
    return index.computers.contains(key) ? key : aliases.value(key,key);
}

QString Simulation::targetOf(const GameElement &e) const
{
    for (const auto *key : {"TargetComp","Target","target"})
        if (e.attributes.contains(key)) return nodeId(e.attributes.value(key));
    return {};
}

const GameElement *Simulation::daemon(const QString &id, const QString &tag) const
{
    const auto doc = index.files.constFind(index.computers.value(id));
    if (doc == index.files.cend()) return nullptr;
    for (const auto &e : doc->elements) if (e.parent == 0 && e.tag == tag) return &e;
    return nullptr;
}

void Simulation::reveal(const QString &id)
{
    if (id.isEmpty()) return;
    hidden.remove(id);
    shown.insert(id);
    if (!order.contains(id)) order.append(id);
    latest = id;
}

void Simulation::discover(const QString &id)
{
    const auto node = nodeId(id);
    if (stopped || node.isEmpty()) return;
    reveal(node);
    record({index.computers.value(node),0},tr("发现节点 · ") + node);
}

void Simulation::setVisible(const QString &id, bool visible)
{
    if (visible) return discover(id);
    const auto node = nodeId(id);
    shown.remove(node);
    hidden.insert(node);
    order.removeAll(node);
    record({index.computers.value(node),0},tr("隐藏节点 · ") + node);
}

void Simulation::connectTo(const QString &id)
{
    const auto node = nodeId(id);
    if (stopped || node == connected) return;
    left = connected;
    connected = node;
    cwd = "/";
    if (node.isEmpty()) record({index.computers.value(left),0},tr("断开连接 · ") + left);
    else {
        if (node != "playercomp" && !shown.contains(node)) reveal(node);
        record({index.computers.value(node),0},tr("连接 · ") + node);
    }
    drain();
}

void Simulation::gainAdmin(const QString &id)
{
    const auto node = nodeId(id);
    if (stopped || node.isEmpty() || admins.contains(node)) return;
    admins.insert(node);
    record({index.computers.value(node),0},tr("获得管理员权限 · ") + node);
    drain();
}

void Simulation::say(const QString &id, const QString &author, const QString &text, ElementRef ref, double time)
{
    auto &log = lines[id];
    if (log.size() >= 500) log.removeFirst();
    log.append({time < 0 ? now : time,author,text,ref});
    ++revision;
}

// 供调用方按节点查看动作加入的合约，任务文件夹自带的不计入。
void Simulation::syncContracts(const QString &id)
{
    QStringList out;
    for (const auto &c : board.value(id)) if (!c.preset) out << c.mission;
    if (out.isEmpty()) contracts.remove(id);
    else contracts[id] = out;
    ++revision;
}

QString Simulation::accept(const QString &id, int position)
{
    auto &list = board[id];
    if (stopped || position < 0 || position >= list.size()) return {};
    const auto contract = list.at(position);
    if (!contract.agent.isEmpty() || contract.done) return tr("合约已被接取。");
    const bool dhs = daemon(id,"DHSDaemon");
    const auto doc = index.files.constFind(contract.mission);
    if (doc == index.files.cend()) return tr("找不到任务文件。");
    QString name = "UNKNOWN";
    for (const auto &e : doc->elements) {
        if (e.tag != "posting") continue;
        name = e.attributes.value("title",name);
        if (!dhs && daemon(id,"missionHubServer"))
            for (const auto &flag : splitFlags(e.attributes.value("reqs")))
                if (!flags.contains(flag)) return tr("缺少标记 %1。").arg(flag);
    }
    if (dhs) {
        if (std::any_of(list.cbegin(),list.cend(),[](const auto &c) { return c.agent == player(); })) return tr("一次只能接取一份合约。");
        list[position].agent = player();
    } else {
        if (!mission.isEmpty()) return tr("请先完成或放弃当前任务。");
        list.removeAt(position);
    }
    syncContracts(id);
    record({contract.mission,0},tr("接取合约 · ") + name);
    // DHS 合约不发送邮件，在频道内查看和提交。
    enter(contract.mission,!dhs);
    if (dhs) {
        contractHost = id;
        say(id,"Channel",QString("CONTRACT CLAIMED: %1 claimed contract \"%2\"").arg(player(),name));
    }
    drain();
    return {};
}

void Simulation::abandon()
{
    if (stopped || mission.isEmpty()) return;
    if (!contractHost.isEmpty())
        for (auto &c : board[contractHost]) if (c.agent == player()) c.agent.clear();
    record({mission,0},tr("放弃任务 ") + QFileInfo(mission).fileName());
    mission.clear();
    contractHost.clear();
    ticked.clear();
    drain();
}

void Simulation::advanceTo(double time)
{
    while (!stopped && scheduled() && nextTime() <= time) advance();
    if (stopped || time <= now) return;
    now = time;
    // 限时目标随时间达成。
    if (!waiting.isEmpty() || !mission.isEmpty()) drain();
}

void Simulation::check()
{
    auto match = [&](QString names, bool positive) {
        for (const auto &name : splitFlags(names))
            if (flags.contains(name) != positive) return false;
        return true;
    };
    QList<ElementRef> remaining;
    const bool done = ready();
    const bool away = connected.isEmpty() || connected == "playercomp";
    for (const auto &ref : std::as_const(waiting)) {
        const auto *e = element(ref);
        if (!e) continue;
        const auto &a = e->attributes;
        const bool permitted = done || a.value("needsMissionComplete").compare("true",Qt::CaseInsensitive) != 0;
        const auto node = targetOf(*e);
        const bool known = index.computers.contains(node) || node == "playercomp";
        bool ready = permitted && e->plugin.isEmpty() && (e->tag == "Instantly" ||
            (e->tag == "HasFlags" && match(a.value("requiredFlags"),true)) ||
            (e->tag == "OnConnect" && known && node == connected && match(a.value("requiredFlags"),true)) ||
            (e->tag == "OnAdminGained" && known && admins.contains(node)) ||
            // 没有指定节点时，只要未连接任何节点就成立。
            (e->tag == "OnDisconnect" && (known ? left == node && connected != node : away)) ||
            (e->tag == "DoesNotHaveFlags" && index.disk && index.disk->pathfinder && match(a.value("Flags"),false)));
        if (ready) {
            closingScope = closingWaits.remove(ref.path + "|" + QString::number(ref.id));
            children(ref);
            closingScope = false;
        } else remaining.append(ref);
    }
    waiting = remaining;
    left.clear();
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
        record({id,e.ordinal},tr("阵营触发 · Rank ≥ ") + QString::number(threshold));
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
    record(ref,tr("手动满足 · ") + element(ref)->tag);
    children(ref);
    drain();
}

ElementRef Simulation::sequencer() const
{
    for (auto [path,doc] : index.files.asKeyValueRange())
        if (doc.kind == ResourceKind::Extension)
            for (const auto &e : doc.elements)
                if (e.parent == 0 && e.tag == "ActionsToRunOnSequencerStart" && !e.target.isEmpty()) return {path,e.ordinal};
    return {};
}

QString Simulation::sequencerFlag() const
{
    const auto ref = sequencer();
    if (ref.id < 0) return {};
    for (const auto &e : index.files.value(ref.path).elements)
        if (e.parent == 0 && e.tag == "SequencerFlagRequiredForStart" && !e.text.trimmed().isEmpty() && !flags.contains(e.text.trimmed()))
            return e.text.trimmed();
    return {};
}

void Simulation::runSequencer()
{
    const auto ref = sequencer();
    if (stopped || ref.id < 0) return;
    const auto missing = sequencerFlag();
    record(ref,missing.isEmpty() ? tr("Sequencer 启动") : tr("Sequencer 无法启动 · 缺少 Flag ") + missing);
    if (missing.isEmpty()) load(element(ref)->target);
    drain();
}

void Simulation::simulate(ElementRef ref)
{
    const auto *e = element(ref);
    if (stopped || !e) return;
    if (ref == sequencer()) return runSequencer();
    if (e->role == Role::Trigger || e->role == Role::Condition) {
        waiting.removeOne(ref);
        record(ref,tr("手动触发 · ") + e->tag);
        children(ref);
    } else if (ref.id == 0) {
        switch (index.files.value(ref.path).kind) {
        case ResourceKind::Actions: load(ref.path); break;
        case ResourceKind::Mission: enter(ref.path); break;
        case ResourceKind::Faction: faction = ref.path; break;
        default: record(ref,tr("仅预览 · ") + e->tag); break;
        }
    } else enqueue(ref);
    drain();
}

double Simulation::nextTime() const
{
    double next = pending.isEmpty() ? std::numeric_limits<double>::infinity() : pending.firstKey().first;
    for (const auto &job : processes) next = qMin(next,job.end);
    return next;
}

void Simulation::advance()
{
    if (stopped || !scheduled()) return;
    now = nextTime();
    for (int i = 0; i < processes.size();) {
        if (processes.at(i).end > now) { ++i; continue; }
        finishProcess(processes.takeAt(i));
    }
    drain();
}

void Simulation::drain()
{
    running = true;
    check();
    int steps = 0;
    while (!stopped && !pending.isEmpty() && pending.firstKey().first <= now) {
        const bool effect = pending.firstKey() == screenEnd;
        const bool ending = closing.remove(pending.firstKey().second);
        auto ref = pending.first();
        pending.erase(pending.begin());
        if (++steps > 1024) {
            stopped = true;
            record(ref,tr("已暂停 · 同刻事件超过 1024，请检查循环"));
            break;
        }
        closingScope = ending;
        if (effect) {
            screenEnd = {-1,-1};
            record(ref,tr("计时结束 · ") + element(ref)->target);
            load(element(ref)->target);
        } else dispatch(ref);
        closingScope = false;
        check();
        settle();
    }
    settle();
    running = false;
    // 自动检查的任务在目标达成后立即结束。没有目标的任务留给使用者推进，避免一次跳过整条流程。
    if (stopped || completed || mission.isEmpty()) return;
    const auto doc = index.files.constFind(mission);
    if (doc == index.files.cend() || doc->elements.first().attributes.value("activeCheck").compare("true",Qt::CaseInsensitive)) return;
    if (std::any_of(doc->elements.cbegin(),doc->elements.cend(),[](const auto &e) { return e.role == Role::Goal; }) && ready()) finish();
}

void Simulation::settle()
{
    if (lastMission.isEmpty() || !closing.isEmpty() || stopped) return;
    finished = now;
    record({lastMission,0},tr("流程终点 · ") + QFileInfo(lastMission).fileName());
    lastMission.clear();
}

void Simulation::dispatch(ElementRef ref)
{
    const auto &e = *element(ref);
    const auto &a = e.attributes;
    const auto target = targetOf(e);
    if (!e.plugin.isEmpty()) {
        record(ref,"Mod · " + e.tag + tr(" · 效果未知 · ") + e.plugin);
        return;
    }
    if (e.role != Role::Action && e.role != Role::Command) {
        record(ref,tr("仅预览 · ") + e.tag);
        return;
    }
    QString label = target.isEmpty() ? e.tag : e.tag + " · " + target;
    if (e.role == Role::Command || e.tag == "RunFunction") {
        const bool cmd = e.role == Role::Command;
        const auto function = cmd ? e.text : a.value("FunctionName");
        const int value = cmd ? a.value("val","1").toInt() : a.value("FunctionValue").toInt();
        const auto name = function.section(':',0,0), param = function.section(':',1);
        label = function;
        if (name == "addFlags" || name == "removeFlags") changeFlags(param,name == "addFlags");
        else if (name == "setFaction") {
            faction = index.factions.value(param.toCaseFolded());
            if (faction.isEmpty()) label += tr(" · 未解析阵营");
        } else if (name == "addRank" || name == "addRankSilent" || name == "addRankFaction") {
            const auto path = name == "addRankFaction" ? index.factions.value(param.toCaseFolded()) : faction;
            if (path.isEmpty()) label += tr(" · 未指定阵营");
            else changeRank(path,value);
        } else if (name == "loadConditionalActions") load(e.target);
        else if (name == "playCustomSong" || name == "playCustomSongImmediatley") music = e.links.value("BGM",param);
        else label += tr(" · 未模拟");
    } else if (e.tag == "AddConditionalActions") load(e.target);
    else if (e.tag == "StartScreenBleedEffect" || e.tag == "CancelScreenBleedEffect") {
        pending.remove(screenEnd);
        closing.remove(screenEnd.second);
        screenEnd = {-1,-1};
        if (e.tag == "StartScreenBleedEffect" && !e.target.isEmpty()) {
            auto duration = a.value("TotalDurationSeconds").toDouble();
            if (duration > 0 && std::isfinite(duration)) {
                screenEnd = {now + duration,++serial};
                pending.insert(screenEnd,ref);
                if (closingScope) closing.insert(serial);
            } else label += tr(" · 时长无效");
        }
    }
    else if (fileAction(ref,e,target)) return;
    else if (e.tag == "LoadMission") enter(e.target);
    else if (e.tag == "AddIRCMessage") {
        chat[target].append(a.value("Author") + "  ›  " + e.text);
        // 负数延迟表示消息早已发出，只改变显示的时间。
        say(target,a.value("Author"),e.text,ref,qMax(-86400.,now + qMin(0.,a.value("Delay").toDouble())));
    }
    else if (e.tag == "AddMissionToHubServer" && !e.target.isEmpty()) {
        const auto tag = a.value("AssignmentTag").trimmed();
        const bool dhs = daemon(target,"DHSDaemon");
        board[target].append({e.target,dhs ? tag : QString(),dhs && a.value("StartsComplete").compare("true",Qt::CaseInsensitive) == 0});
        syncContracts(target);
    }
    else if (e.tag == "RemoveMissionFromHubServer") {
        board[target].removeIf([&](const Contract &c) { return c.mission == e.target; });
        syncContracts(target);
    }
    else if (e.tag == "ShowNode") reveal(target);
    else if (e.tag == "HideNode") { shown.remove(target); order.removeAll(target); hidden.insert(target); }
    else if (e.tag == "ChangeNetmapSortMethod") sorting = a.value("Method").trimmed().toLower();
    else if (e.tag == "HideAllNodes") {
        shown.clear();
        order.clear();
        for (const auto &id : index.computers.keys()) hidden.insert(id);
    } else if (e.tag == "SwitchToTheme") theme = a.value("ThemePathOrName");
    else if (e.tag == "LaunchHackScript") label += tr(" · 仅时间轴 · ") + e.target;
    else label += tr(" · 未模拟");
    record(ref,label);
}
}
