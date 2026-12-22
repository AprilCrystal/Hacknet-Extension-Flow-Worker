#include "FlowLayout.h"
#include <QUuid>

#include <QCoreApplication>
#include <QFileInfo>
#include <QJsonArray>
#include <cmath>

namespace hefw {
namespace {
QString tr(const char *s) { return QCoreApplication::translate("FlowLayout", s); }
QString fileName(const QString &path) { return QFileInfo(path).fileName(); }
QString timeLabel(double seconds) { return QString("+%1 s").arg(seconds, 0, 'g', 6); }

constexpr int kMaxItems = 1600;
constexpr int kMaxDepth = 48;
constexpr int kWidth = 174;
constexpr int kPitch = 288;

struct Timeline
{
    const GameIndex &index;
    FlowSection &section;
    QList<QString> &loads;
    QMap<QString, int> ancestors;


    int add(FlowKind kind, const QString &title, const QString &detail,
            const QString &path, const GameElement &e, double time, int parent)
    {
        const int id = section.nodes.size();
        QString tip = path + ":" + QString::number(e.line) + "\n" + e.tag;
        for (auto [key, value] : e.attributes.asKeyValueRange())
            tip += "\n" + key + " = " + value;
        for (auto [key, destination] : e.links.asKeyValueRange())
            tip += "\n" + key + " → " + destination;
        const auto function = e.role == Role::Command ? e.text : e.attributes.value("FunctionName");
        if (function.startsWith("addRank")) {
            int value = e.attributes.value(e.role == Role::Command ? "val" : "FunctionValue", e.role == Role::Command ? "1" : "0").toInt();
            tip += "\nRank " + QString(value > 0 ? "+" : "") + QString::number(value);
        }
        if (!e.target.isEmpty()) {
            const auto target = index.files.constFind(e.target);
            tip += "\n→ " + e.target;
            if (target != index.files.cend()) tip += "\n" + target->source.left(260).simplified();
        }
        if (!e.plugin.isEmpty())
            tip += "\nPF · " + e.plugin;
        if (!e.text.isEmpty())
            tip += "\n" + e.text.left(500);
        section.nodes.append({kind, title, detail, path, e.line, time,
                              QRectF(0, 32, kWidth, 48), tip, e.ordinal});
        section.nodes.last().mod = !e.plugin.isEmpty();
        if (parent >= 0)
            section.edges.append({parent, id});
        return id;
    }

    void follow(const QString &path, const GameElement &e, int parent, double time)
    {
        if (e.reference.isEmpty())
            return;
        if (e.target.isEmpty()) {
            add(FlowKind::Missing, tr("未找到引用"), e.reference, path, e, time, parent);
            return;
        }
        const auto found = index.files.constFind(e.target);
        if (found == index.files.cend() || (e.expected != ResourceKind::Other && found->kind != e.expected)) {
            add(FlowKind::Missing, tr("无法解析目标"), e.target, path, e, time, parent);
            return;
        }
        // Assignment identifies the faction but does not itself advance its rank.
        if (found->kind == ResourceKind::Faction && (e.text.startsWith("setFaction:") ||
            e.attributes.value("FunctionName").startsWith("setFaction:"))) {
            add(FlowKind::File,fileName(e.target),tr("切换阵营"),e.target,{},time,parent);
            return;
        }
        if (found->kind == ResourceKind::Mission) {
            if (e.tag == "LoadMission")
                loads.append(e.target);
            add(FlowKind::File, fileName(e.target), e.tag, e.target, {}, time, parent);
            return;
        }
        if (found->kind != ResourceKind::Actions && found->kind != ResourceKind::Faction &&
            found->kind != ResourceKind::HackScript)
            return;
        if (ancestors.contains(e.target)) {
            section.edges.append({parent, ancestors.value(e.target), true});
            return;
        }
        if (ancestors.size() >= kMaxDepth || section.nodes.size() >= kMaxItems) {
            section.truncated = true;
            return;
        }
        const int file = add(FlowKind::File, fileName(e.target), timeLabel(time), e.target, {}, time, parent);
        ancestors.insert(e.target, file);
        expand(e.target, found.value(), file, time);
        ancestors.remove(e.target);
    }

    void expand(const QString &target, const GameResource &doc, int file, double time)
    {
        int condition = file;
        for (const auto &child : doc.elements) {
            if (section.nodes.size() >= kMaxItems) {
                section.truncated = true;
                break;
            }
            if (child.role == Role::Script) {
                condition = add(FlowKind::Script, child.tag, child.text, target, child, time, condition);
                time += child.delay;
            } else if (child.role == Role::Trigger) {
                const auto flags = child.attributes.value("Flags");
                const auto detail = flags.isEmpty() ? tr("满足阈值时") : "Flags · " + flags;
                condition = add(FlowKind::Condition, "Rank ≥ " + child.attributes.value("ValueRequired"),
                                detail, target, child, time, file);
            } else if (child.role == Role::Condition) {
                condition = add(FlowKind::Condition, child.tag, child.attributes.values().join(" · "),
                                target, child, time, file);
            } else if (child.role == Role::Action) {
                actionChain(target, child, condition, time);
            }
        }
    }

    void actionChain(const QString &path, const GameElement &child, int condition, double time)
    {
        const bool delayed = child.delay > 0 && std::isfinite(child.delay);
        const double due = time + (delayed ? child.delay : 0);
        int action = add(delayed ? FlowKind::Mounted : FlowKind::Action, child.tag,
            delayed ? tr("已挂载  ·  %1").arg(timeLabel(time)) : timeLabel(time),
            path, child, time, condition);
        if (delayed) {
            action = add(FlowKind::Trigger, child.tag, tr("触发  ·  %1").arg(timeLabel(due)),
                         path, child, due, action);
        }
        follow(path, child, action, due);
    }

    void build(const GameResource &doc)
    {
        const auto &path = section.path;
        int goals = 0;
        QString subject;
        for (const auto &e : doc.elements) {
            if (e.role == Role::Goal)
                ++goals;
            if (e.role == Role::Mail && e.tag == "subject")
                subject = e.text;
        }
        auto group = [&](const GameElement &e, QString name, QString detail) {
            const auto root = add(FlowKind::Event, name, detail, path, e, 0, 0);
            if (index.disk && index.disk->pathfinder && e.tag == "StartingActions")
                section.nodes[root].tooltip += tr("\nPF · 新开局在节点加载后执行，读档时跳过");
            if (e.role == Role::Command || e.tag == "StartingActions" || e.tag == "Faction")
                follow(path, e, root, 0);
        };
        for (const auto &e : doc.elements) {
            if (e.tag == "Faction" && e.expected == ResourceKind::Faction)
                group(e, tr("阵营触发条件"), e.text);
            if (e.tag == "StartingActions" && e.role == Role::Entry)
                group(e, e.tag, e.text);
            if (e.role == Role::Command && e.tag == "missionStart")
                group(e, e.tag, e.text);
        }
        if (doc.kind == ResourceKind::Mission) {
            for (const auto &e : doc.elements) {
                if (e.tag != "goals" || e.parent != 0)
                    continue;
                int head = add(FlowKind::Event, tr("任务目标  ·  %1").arg(goals),
                               subject.isEmpty() ? fileName(path) : subject, path, e, 0, 0);
                for (const auto &goal : doc.elements) {
                    if (goal.role == Role::Goal)
                        add(FlowKind::Action, goal.attributes.value("type"), goal.attributes.value("target"),
                            path, goal, 0, head);
                }
                break;
            }
            for (const auto &e : doc.elements)
                if (e.role == Role::Command && e.tag == "missionEnd")
                    group(e, e.tag, e.text);
            for (const auto &e : doc.elements)
                if (e.role == Role::Next)
                    group(e, e.tag, e.text);
        }
        for (const auto &e : doc.elements) {
            if ((e.tag == "StartingMission" || e.role == Role::Branch) && !e.reference.isEmpty() && e.target.isEmpty())
                group(e, tr("未找到引用"), e.reference);
        }
    }
};

// Rebuild chain partitions in traversal order. The trigger of a delayed
// action belongs to its mount, including when that mount starts a new group.
void partition(FlowSection &s, const QJsonObject &names, const GameIndex &index)
{
    const auto owner = index.files.value(s.path).uuid;
    auto view = [&](FlowNode &node, int repeat) {
        auto doc = index.files.constFind(node.path);
        if (doc == index.files.cend() || node.ordinal < 0 || node.ordinal >= doc->elements.size()) return QString();
        const auto id = doc->elements.at(node.ordinal).uuid;
        if (id.isEmpty()) return QString();
        const auto scope = owner.isEmpty() ? s.path : owner;
        return QUuid::createUuidV5(QUuid(id),scope + "|" + QString::number(int(node.kind)) + "|" +
                                   QString::number(repeat)).toString(QUuid::WithoutBraces);
    };
    if (!s.nodes.isEmpty()) s.nodes[0].viewId = view(s.nodes[0],0);
    QList<int> parents(s.nodes.size(), 0);
    for (const auto &edge : s.edges)
        if (!edge.loop)
            parents[edge.to] = edge.from;
    QList<QList<int>> members;
    QList<double> bases;
    QMap<QString, int> repeats;
    s.groups.clear();
    s.height = 92;
    for (int i = 1; i < s.nodes.size(); ++i) {
        auto &n = s.nodes[i];
        const auto &parent = s.nodes.at(parents[i]);
        auto prefix = QString("%1|%2|%3|%4").arg(s.path, n.path).arg(n.ordinal).arg(int(n.kind));
        const int repeat = repeats[prefix]++;
        n.legacyKey = prefix + "|" + QString::number(repeat);
        n.viewId = view(n,repeat);
        n.key = n.viewId.isEmpty() || names.contains(n.legacyKey) ? n.legacyKey : n.viewId;
        if (!parents[i] || (n.kind != FlowKind::Trigger && names.contains(n.key))) {
            n.group = members.size();
            members.append(QList<int>{});
            bases.append(n.seconds);
            s.groupKeys.append(n.key);
            s.groupNames.append(names.value(n.key).toString(tr("组 %1").arg(n.group + 1)));
        } else {
            n.group = parent.group;
        }
        members[n.group].append(i);
        n.seconds -= bases.at(n.group);
        if (n.kind == FlowKind::Mounted)
            n.detail = tr("已挂载  ·  %1").arg(timeLabel(n.seconds));
        else if (n.kind == FlowKind::Trigger)
            n.detail = tr("触发  ·  %1").arg(timeLabel(n.seconds));
        else if (n.detail.startsWith('+') && n.detail.endsWith(" s"))
            n.detail = timeLabel(n.seconds);
    }
    // Only sibling conditions of one invocation fan out. Each branch owns
    // its time columns, while ordinary simultaneous actions stay stacked.
    QList<QList<int>> children(s.nodes.size());
    for (int i = 1; i < s.nodes.size(); ++i)
        if (s.nodes.at(parents[i]).group == s.nodes.at(i).group)
            children[parents[i]].append(i);
    double left = 246;
    for (const auto &ids : members) {
        struct Lane {
            QMap<double,double> columns;
            int row = 0;
            double right = 0;
        };
        QList<Lane> lanes(1);
        QHash<int,int> laneOf;
        QSet<int> forks;
        for (int i : ids) {
            int parent = parents.at(i);
            int lane = laneOf.value(parent);
            if (s.nodes.at(parent).group == s.nodes.at(i).group &&
                s.nodes.at(parent).kind == FlowKind::File && children.at(parent).size() > 1 &&
                s.nodes.at(i).kind == FlowKind::Condition) {
                forks.insert(parent);
                lane = lanes.size();
                lanes.append(Lane{});
            }
            laneOf.insert(i,lane);
            lanes[lane].columns.insert(s.nodes.at(i).seconds,0);
        }
        int rows = 0;
        auto placeColumns = [&](Lane &lane, double start) {
            double x = start, last = lane.columns.firstKey();
            for (auto [t,pos] : lane.columns.asKeyValueRange()) {
                if (t > last)
                    x += kPitch + qMin(360., qMax(0.,t - last - 0.5) * 84.);
                pos = x;
                last = t;
            }
            lane.right = x + kWidth;
        };
        placeColumns(lanes[0],left + 58);
        for (int i : ids) {
            auto &n = s.nodes[i];
            auto &lane = lanes[laneOf.value(i)];
            const auto parent = parents.at(i);
            if (forks.contains(parent) && n.kind == FlowKind::Condition) {
                auto &base = lanes[laneOf.value(parent)];
                const auto &file = s.nodes.at(parent).box;
                lane.row = 1 + qRound(qAbs(file.top()-32) / 76.);
                placeColumns(lane, children.at(parent).first() == i ? file.x() : base.right + 114);
            }
            if (n.kind != FlowKind::Trigger)
                ++lane.row;
            n.box.moveTo(lane.columns.value(n.seconds),32 + (s.upward ? -76 : 76) * (lane.row - 1));
            rows = qMax(rows,lane.row);
            // On leaving a branch, reserve its entire footprint for its siblings.
            int current = i;
            if (!children.at(current).isEmpty()) continue;
            while (true) {
                int up = parents.at(current);
                if (!laneOf.contains(up)) break;
                auto &base = lanes[laneOf.value(up)];
                const auto &child = lanes.at(laneOf.value(current));
                base.right = qMax(base.right,child.right);
                base.row = qMax(base.row,child.row);
                if (children.at(up).last() != current) break;
                current = up;
            }
        }
        const double h = 24 + rows * 76;
        s.groups.append(QRectF(left, s.upward ? 112 - h : 0, lanes.first().right + 58 - left, h));
        s.height = qMax(s.height, h);
        left = s.groups.last().right() + 22;
    }
}

void organize(FlowLayout &out, const QJsonObject &layout, const QMap<QString, int> &placed, const GameIndex &index)
{
    QMap<int, int> incoming;
    QMultiMap<int, int> forward;
    int lane = 0;
    for (auto &e : out.routes) {
        // Only a path back to the source closes a cycle. A previously
        // visited destination can also be a perfectly ordinary join.
        if (e.loop) {
            QList<int> todo{e.to};
            QSet<int> visited;
            while (!todo.isEmpty()) {
                const int v = todo.takeLast();
                if (visited.contains(v))
                    continue;
                visited.insert(v);
                todo.append(forward.values(v));
            }
            e.loop = visited.contains(e.from);
        }
        if (e.loop)
            continue;
        forward.insert(e.from, e.to);
        e.merge = incoming.contains(e.to);
        if (!e.merge) {
            incoming.insert(e.to, e.from);
            out.sections[e.to].lane = e.branch ? ++lane : out.sections.at(e.from).lane;
        }
    }
    const auto phases = layout.value("phases").toObject();
    for (auto [id, value] : phases.asKeyValueRange()) {
        const auto phase = value.toObject();
        int firstLane = -1;
        for (auto &s : out.sections) {
            if (s.nodes.first().kind == FlowKind::Start || s.floating() ||
                !phase.value("members").toArray().contains(s.path))
                continue;
            if (firstLane < 0)
                firstLane = s.lane;
            s.phase = id.toString();
            s.phaseName = phase.value("name").toString();
            s.upward = s.lane == firstLane;
        }
    }
    for (auto &s : out.sections)
        partition(s, layout.value("groups").toObject(),index);

    const auto joins = layout.value("joins").toObject();
    for (auto [source, value] : joins.asKeyValueRange()) {
        const auto join = value.toObject();
        int a = placed.value(source.toString(), -1), b = placed.value(join.value("section").toString(), -1);
        if (a < 1 || b < 1 || a == b)
            continue;
        const auto &dest = out.sections.at(b);
        int target = 0;
        const auto key = join.value("node").toString();
        while (target < dest.nodes.size() && dest.nodes.at(target).key != key && dest.nodes.at(target).legacyKey != key && dest.nodes.at(target).viewId != key)
            ++target;
        if (target == dest.nodes.size())
            continue;
        bool found = false;
        for (auto &e : out.routes) {
            if (e.from == a && e.to == b) {
                e.targetNode = target;
                e.merge = found = true;
            }
        }
        if (!found)
            out.routes.append({a, b, false, true, target, true});
    }
}
}

FlowLayout FlowLayout::resource(const GameIndex &index, const QString &path, const QJsonObject &layout)
{
    FlowLayout flow;
    auto it = index.files.constFind(path);
    if (it == index.files.cend() || it->elements.isEmpty())
        return flow;
    FlowSection s;
    s.path = path;
    const auto &root = it->elements.first();
    s.nodes.append({FlowKind::Resource, fileName(path), root.tag + "  " + root.attributes.value("id"),
                    path, 1, 0, QRectF(0,0,208,84), path});
    QList<QString> ignored;
    Timeline timeline{index,s,ignored};
    timeline.ancestors.insert(path,0);
    if (it->kind == ResourceKind::Computer) {
        QList<int> ids{0};
        for (const auto &e : it->elements) {
            if (e.parent < 0) continue;
            if (s.nodes.size() >= kMaxItems) { s.truncated = true; break; }
            int item = timeline.add(e.role == Role::Daemon ? FlowKind::Condition : FlowKind::Event,
                e.tag, e.text.isEmpty() ? e.attributes.values().join(" · ") : e.text.left(100),path,e,0,ids.at(e.parent));
            ids.append(item);
            timeline.follow(path,e,item,0);
        }
    } else {
        const bool multiple = std::count_if(it->elements.cbegin(),it->elements.cend(),
            [](const auto &e){ return e.role == Role::Condition || e.role == Role::Trigger; }) > 1;
        const int file = multiple ? timeline.add(FlowKind::File,root.tag,tr("条件入口"),path,root,0,0) : 0;
        timeline.expand(path,it.value(),file,0);
    }
    partition(s,layout.value("groups").toObject(),index);
    flow.sections.append(s);
    return flow;
}

FlowLayout FlowLayout::build(const GameIndex &index, const QJsonObject &layout)
{
    FlowLayout out;
    QString entry;
    for (auto [path, doc] : index.files.asKeyValueRange())
        if (doc.kind == ResourceKind::Extension)
            entry = path;
    struct Visit { QString path; int from; bool branch; };
    QList<Visit> pending{{entry, -1, false}};
    QMap<QString, int> placed;
    while (!pending.isEmpty()) {
        const auto visit = pending.takeFirst();
        auto it = index.files.constFind(visit.path);
        if (it == index.files.cend() || (visit.from >= 0 && it->kind != ResourceKind::Mission))
            continue;
        const bool seen = placed.contains(visit.path);
        const int id = placed.value(visit.path, out.sections.size());
        if (visit.from >= 0)
            out.routes.append({visit.from, id, seen && id <= visit.from, visit.branch});
        if (seen)
            continue;
        placed.insert(visit.path, id);
        FlowSection section;
        section.path = visit.path;
        section.height = 92;
        const bool start = visit.from < 0;
        QString title = start ? QString("Extension Start") : fileName(visit.path);
        QString detail = start ? tr("StartingMission 未设置") : tr("无后继任务");
        QList<QString> loads;
        for (const auto &e : it->elements) {
            if (e.tag == "StartingMission" || e.role == Role::Next) {
                detail = (start ? "StartingMission  " : "→  ") + fileName(e.text);
                if (!e.target.isEmpty())
                    pending.prepend({e.target, id, false});
            } else if (e.role == Role::Branch && !e.target.isEmpty()) {
                pending.append({e.target, id, true});
            }
        }
        const auto kind = start ? FlowKind::Start : visit.branch ? FlowKind::Branch : FlowKind::Mission;
        section.nodes.append({kind, title, detail, visit.path, 1, 0, QRectF(0, 0, 208, 84), visit.path + "\n" + detail});
        Timeline{index, section, loads}.build(it.value());
        for (const auto &load : loads)
            pending.append({load, id, true});
        out.sections.append(std::move(section));
    }
    const auto axes = layout.value("axes").toObject();
    for (auto [id, value] : axes.asKeyValueRange()) {
        const auto axis = value.toObject();
        auto path = axis.value("path").toString();
        const auto wanted = axis.value("uuid").toString();
        const bool byId = !wanted.isEmpty() && !index.files.isEmpty() &&
            std::any_of(index.files.cbegin(),index.files.cend(),[](const auto &d){ return !d.uuid.isEmpty(); });
        if (byId) {
            for (auto [candidate,doc] : index.files.asKeyValueRange())
                if (std::any_of(doc.elements.cbegin(),doc.elements.cend(),[&](const auto &e){return e.uuid == wanted;})) {
                    path = candidate;
                    break;
                }
        }
        const auto file = index.files.constFind(path);
        if (file == index.files.cend())
            continue;
        for (const auto &e : file->elements) {
            if (e.role != Role::Action || (byId ? e.uuid != wanted : (e.ordinal != axis.value("ordinal").toInt(-1)
                || e.tag != axis.value("tag").toString())))
                continue;
            FlowSection section;
            section.path = id.toString();
            section.owner = axis.value("owner").toString();
            section.offset = {axis.value("x").toDouble(), axis.value("y").toDouble()};
            section.nodes.append({FlowKind::Floating, e.tag, fileName(path), path, e.line, 0,
                                  QRectF(0, 0, 208, 84), tr("拖动标题移动整条游离轴"), e.ordinal});
            QList<QString> ignored;
            Timeline{index, section, ignored}.actionChain(path, e, 0, 0);
            out.sections.append(std::move(section));
            break;
        }
    }
    organize(out, layout, placed, index);
    return out;
}
}
