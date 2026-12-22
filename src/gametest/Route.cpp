#include "Route.h"
#include <QDataStream>
#include <QElapsedTimer>
#include <QIODevice>
#include <QJsonArray>
#include <algorithm>
#include <optional>
#include <queue>

namespace hefw {
namespace {
struct State
{
    Simulation sim;
    QList<Route::Step> steps;
    QStringList missions, assumed;
    // 经由回信完成的分支进入，旧版 Pathfinder 会清空此任务自带的分支。
    bool bare = false;
    int cost = 0, serial = 0;
};
struct Later
{
    bool operator()(const State &a, const State &b) const { return std::pair(a.cost,a.serial) > std::pair(b.cost,b.serial); }
};

bool automatic(const GameResource &doc)
{
    return !doc.elements.isEmpty() && !doc.elements.first().attributes.value("activeCheck").compare("true",Qt::CaseInsensitive);
}

class Finder
{
public:
    Finder(const GameIndex &source, Route &result, const std::atomic_bool *flag, bool old) : index(source), route(result), stop(flag), clears(old)
    {
        // 能通向目标的文件，优先沿这些文件搜索。
        QStringList open{route.target};
        while (!open.isEmpty()) {
            const auto path = open.takeLast();
            if (leads.contains(path)) continue;
            leads.insert(path);
            open += index.callers.values(path);
        }
    }

    bool run()
    {
        State first;
        first.sim.reset(index);
        QElapsedTimer clock;
        clock.start();
        push(std::move(first),0);
        for (int i = 0; !done && !queue.empty() && i < 4000 && clock.elapsed() < 5000 && !(stop && *stop); ++i) {
            const auto next = queue.top();
            queue.pop();
            expand(next);
        }
        return done;
    }

private:
    const GameIndex &index;
    Route &route;
    const std::atomic_bool *stop;
    const bool clears;
    QSet<QString> leads;
    QSet<QByteArray> seen;
    std::priority_queue<State,std::vector<State>,Later> queue;
    int serial = 0;
    bool done = false;

    const GameResource &doc(const QString &path) const
    {
        static const GameResource none;
        const auto it = index.files.constFind(path);
        return it == index.files.cend() ? none : *it;
    }
    // 索引中的 ID 统一为小写，游戏区分大小写。
    QString written(const QString &id) const
    {
        const auto &elements = doc(index.computers.value(id)).elements;
        return elements.isEmpty() ? id : elements.first().attributes.value("id",id).trimmed();
    }
    bool passes(const QString &mission) const
    {
        const auto &d = doc(mission);
        return automatic(d) && std::none_of(d.elements.cbegin(),d.elements.cend(),[](const auto &e) { return e.role == Role::Goal; });
    }

    void push(State s, int cost, const QString &from = {})
    {
        auto moved = [&](const QString &before) { if (!before.isEmpty() && s.sim.mission != before) s.missions << before; };
        moved(from);
        for (int i = 0; !done && i < 50; ++i) {
            const bool branch = !s.bare && s.sim.branches().contains(route.target);
            if (s.sim.mission == route.target || branch) {
                done = true;
                route.arrive = s.sim.mission;
                route.passing = passes(s.sim.mission);
                if (route.passing) {
                    s.sim.finish();
                    route.arrive = s.sim.mission;
                }
                route.steps = s.steps;
                route.missions = s.missions;
                route.assumed = s.assumed;
                return;
            }
            if (s.sim.stopped || !passes(s.sim.mission)) break;
            // 游戏会立刻完成这类任务，不需要步骤。
            const auto before = s.sim.mission;
            s.sim.finish();
            s.bare = false;
            moved(before);
            if (s.sim.mission == before) return;
        }
        if (done || s.sim.stopped) return;
        s.sim.history.clear();
        s.sim.mails.clear();
        s.sim.chat.clear();
        s.sim.lines.clear();
        const auto key = print(s);
        if (seen.contains(key)) return;
        seen.insert(key);
        s.cost += cost;
        s.serial = ++serial;
        queue.push(std::move(s));
    }

    static QByteArray print(const State &s)
    {
        QByteArray bytes;
        QDataStream out(&bytes,QIODevice::WriteOnly);
        auto flags = s.sim.flags.values();
        flags.sort();
        QStringList rest;
        for (const auto &ref : s.sim.waiting) rest << ref.path + '|' + QString::number(ref.id);
        for (const auto &ref : s.sim.pending) rest << '+' + ref.path + '|' + QString::number(ref.id);
        for (auto [host,list] : s.sim.board.asKeyValueRange())
            for (const auto &c : list) rest << host + '|' + c.mission + '|' + c.agent + (c.done ? '1' : '0');
        rest.sort();
        out << s.sim.mission << s.sim.faction << s.sim.contractHost << s.bare << flags << rest << s.sim.ranks;
        return bytes;
    }

    static void step(State &s, Route::Step item)
    {
        if (item.kind != "delays") item.mission = s.sim.mission;
        s.steps.append(item);
    }
    enum Outcome { Kept, Ended, Replaced };
    // 让延迟动作依次到期，任务改变时停下。
    static Outcome wait(State &s)
    {
        const auto before = s.sim.mission;
        const int count = s.sim.missionsDone;
        for (int i = 0; i < Route::delayRounds && !s.sim.stopped && s.sim.scheduled() && s.sim.mission == before; ++i) s.sim.advance();
        Route::Step item{.kind = "delays"};
        Outcome out = Kept;
        if (s.sim.mission != before) {
            out = !before.isEmpty() && s.sim.missionsDone != count ? Ended : Replaced;
            item.until = s.sim.mission;
            item.ends = out == Ended;
            if (item.ends) item.mission = before;
            s.bare = false;
        }
        s.steps.append(item);
        return out;
    }
    void visit(State &s, const QString &node, bool admin) const
    {
        step(s,{.kind = "visit", .node = written(node), .admin = admin});
        s.sim.connectTo(node);
        if (admin) s.sim.gainAdmin(node);
        s.sim.connectTo({});
    }

    struct Watch { QString node, path; int id; bool admin, complete; };
    // 等待玩家连接、断开或取得权限的条件。
    QList<Watch> watches(const Simulation &sim) const
    {
        QList<Watch> out;
        for (const auto &ref : sim.waiting) {
            const auto *e = sim.element(ref);
            if (!e || !e->plugin.isEmpty() || (e->tag != "OnConnect" && e->tag != "OnAdminGained" && e->tag != "OnDisconnect")) continue;
            const auto node = sim.targetOf(*e);
            if (!index.computers.contains(node)) continue;
            out.append({node,ref.path,ref.id,e->tag == "OnAdminGained",
                        !e->attributes.value("needsMissionComplete").compare("true",Qt::CaseInsensitive)});
        }
        return out;
    }
    // 条件的动作是否会添加该 Flag。
    bool gives(const Watch &w, const QString &flag) const
    {
        const auto &d = doc(w.path);
        for (int i = w.id + 1; i < d.elements.size() && d.elements.at(i).parent >= w.id; ++i) {
            const auto name = d.elements.at(i).attributes.value("FunctionName");
            if (!name.startsWith("addFlags:")) continue;
            for (const auto &part : name.mid(9).split(','))
                if (part.trimmed() == flag) return true;
        }
        return false;
    }

    // 像玩家那样完成目标：连接目标节点并取得权限，补齐需要的 Flag。任务改变时返回 false。
    // 途中有限时动作会换掉任务时，赶在它之前完成，并在 late 中留下没有赶上的情形。
    bool achieve(State &s, std::optional<State> &late) const
    {
        const auto mission = s.sim.mission;
        const auto &d = doc(mission);
        QStringList nodes, flags;
        QList<int> goals;
        for (const auto &e : d.elements) {
            if (e.role != Role::Goal) continue;
            goals << e.ordinal;
            const auto type = e.attributes.value("type").toLower();
            if (type == "hasflag") {
                flags << e.attributes.value("target");
                continue;
            }
            if (type == "delay" || type == "sendemail" || type == "getstring") continue;
            const auto node = s.sim.targetOf(e);
            if (index.computers.contains(node) && !nodes.contains(node)) nodes << node;
        }
        for (const auto &node : std::as_const(nodes)) {
            visit(s,node,true);
            if (s.sim.mission != mission) return false;
        }
        for (int round = 0; round < 3; ++round) {
            bool tried = false;
            for (const auto &flag : std::as_const(flags)) {
                if (s.sim.flags.contains(flag)) continue;
                for (const auto &w : watches(s.sim)) {
                    if (w.complete || !gives(w,flag)) continue;
                    visit(s,w.node,w.admin);
                    tried = true;
                    break;
                }
                if (s.sim.mission != mission) return false;
            }
            auto next = s;
            const auto out = wait(next);
            if (out == Replaced) {
                if (!late) late = std::move(next);
                break;
            }
            s = std::move(next);
            if (out == Ended) return false;
            if (!tried) break;
        }
        for (const auto &flag : std::as_const(flags)) {
            if (flag.isEmpty() || s.sim.flags.contains(flag)) continue;
            step(s,{.kind = "flag", .flag = flag});
            s.assumed << flag;
            s.sim.changeFlags(flag,true);
            if (s.sim.mission != mission) return false;
        }
        // 目标达成后才成立的条件。
        step(s,{.kind = "solve"});
        for (int goal : std::as_const(goals)) {
            s.sim.tick(goal,true);
            if (s.sim.mission != mission) return false;
        }
        for (const auto &w : watches(s.sim)) {
            if (!w.complete || (!nodes.contains(w.node) && !s.sim.shown.contains(w.node))) continue;
            visit(s,w.node,w.admin);
            if (s.sim.mission != mission) return false;
        }
        return true;
    }

    int price(const QString &mission) const { return leads.contains(mission) ? 1 : 3; }

    void expand(const State &from)
    {
        const auto mission = from.sim.mission;
        State base = from;
        std::optional<State> late;
        bool ended = false;
        if (from.sim.scheduled()) {
            const auto out = wait(base);
            if (out == Ended || (out == Replaced && mission.isEmpty())) {
                const int cost = price(base.sim.mission);
                push(std::move(base),cost,mission);
                ended = out == Ended;
                base = from;
            } else if (out == Replaced) {
                late = std::move(base);
                base = from;
            }
        }
        if (!mission.isEmpty()) {
            auto work = base;
            // 到时会自行完成的任务不必再去完成，只能抢先完成分支。
            if (ended) branch(work);
            else if (!achieve(work,late)) {
                work.bare = false;
                push(std::move(work),1,mission);
            } else if (!done) {
                auto next = work;
                if (work.sim.contractHost.isEmpty()) step(next,{.kind = "finish"});
                else step(next,{.kind = "submit", .node = written(work.sim.contractHost)});
                next.sim.complete();
                next.bare = false;
                const int cost = price(next.sim.mission);
                push(std::move(next),cost,mission);
                branch(work);
            }
            // 先考虑正常完成，再考虑等到任务被换掉。
            if (late && !done) {
                const int cost = price(late->sim.mission) + 1;
                push(std::move(*late),cost,mission);
            }
        } else contracts(base);
        // 主动访问节点触发的内容，优先尝试与目标有关的。
        QSet<QString> tried;
        for (const auto &w : watches(base.sim)) {
            const auto key = w.node + (w.admin ? "+" : "");
            if (done || w.complete || tried.contains(key)) continue;
            tried.insert(key);
            auto next = base;
            const auto count = base.sim.waiting.size();
            visit(next,w.node,w.admin);
            if (next.sim.waiting.size() == count && next.sim.mission == mission && !next.sim.scheduled()) continue;
            if (next.sim.mission != mission) next.bare = false;
            push(std::move(next),(leads.contains(w.path) ? 1 : 4) + (base.sim.shown.contains(w.node) ? 0 : 3),mission);
        }
    }

    void branch(const State &base)
    {
        if (!base.sim.contractHost.isEmpty() || base.bare) return;
        for (const auto &path : base.sim.branches()) {
            if (done) return;
            auto next = base;
            step(next,{.kind = "finish", .branch = path});
            next.sim.complete(path);
            next.bare = clears && !automatic(doc(path));
            next.missions << path;
            const int cost = price(next.sim.mission);
            push(std::move(next),cost);
        }
    }

    void contracts(const State &base)
    {
        for (auto [host,list] : base.sim.board.asKeyValueRange())
            for (int i = 0; i < list.size(); ++i) {
                if (done || list.at(i).done || !list.at(i).agent.isEmpty()) continue;
                const auto contract = list.at(i).mission;
                auto next = base;
                visit(next,host,false);
                // 连接后任务板可能变化。
                const auto &now = next.sim.board.value(host);
                const auto at = std::find_if(now.cbegin(),now.cend(),[&](const auto &c) { return c.mission == contract && !c.done && c.agent.isEmpty(); });
                if (!next.sim.mission.isEmpty() || at == now.cend()) continue;
                step(next,{.kind = "accept", .node = written(host), .contract = contract});
                if (!next.sim.accept(host,int(at - now.cbegin())).isEmpty()) continue;
                push(std::move(next),price(contract));
            }
    }
};
}

Route Route::find(const GameIndex &index, const QString &target, const std::atomic_bool *stop, bool clears)
{
    Route out;
    for (const auto &doc : index.files)
        if (doc.kind == ResourceKind::Extension)
            for (const auto &e : doc.elements)
                if (e.parent == 0 && e.tag == "StartingMission") out.start = e.target;
    out.target = target.isEmpty() ? out.start : target;
    out.arrive = out.target;
    if (out.target.isEmpty() || out.target == out.start) {
        out.found = true;
        return out;
    }
    out.found = Finder(index,out,stop,clears).run();
    if (out.found) return out;
    out.arrive = out.target;
    out.steps = {{.kind = "load", .mission = out.start, .contract = out.target}};
    return out;
}

QJsonObject Route::plan(const QString &id, const QString &root, const QString &state) const
{
    QJsonArray list;
    for (const auto &s : steps) {
        QJsonObject o{{"kind",s.kind},{"mission",s.mission}};
        for (const auto &[key,value] : {std::pair{"node",s.node},{"branch",s.branch},{"contract",s.contract},{"flag",s.flag},{"until",s.until}})
            if (!value.isEmpty()) o[key] = value;
        if (s.admin) o["admin"] = true;
        if (s.ends) o["ends"] = true;
        list.append(o);
    }
    return {{"id",id},{"root",root},{"state",state},{"target",arrive},{"jump",jump()},{"steps",list}};
}
}
