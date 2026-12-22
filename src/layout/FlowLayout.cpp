#include "FlowLayout.h"
#include <QUuid>

#include <QCoreApplication>
#include <QFileInfo>
#include <QJsonArray>
#include <QRegularExpression>
#include <cmath>

namespace hefw {
namespace {
QString tr(const char *s) { return QCoreApplication::translate("FlowLayout", s); }
QString fileName(const QString &path) { return QFileInfo(path).fileName(); }
QString timeLabel(double seconds) { return QString("+%1 s").arg(seconds, 0, 'g', 6); }

QString flagList(const QString &text)
{
    QStringList names;
    for (const auto &part : text.split(',', Qt::SkipEmptyParts))
        if (!part.trimmed().isEmpty()) names << part.trimmed();
    return names.join(", ");
}

constexpr int kMaxItems = 1600;
constexpr int kMaxDepth = 48;
constexpr int kWidth = 174;
constexpr int kPitch = 288;

// 任务关系不能依赖时间轴的展开深度、折叠状态或节点数上限。
// 从任务加载、发布和解锁的位置沿可执行调用反查，遇到最近的任务或扩展入口即停。
struct MissionGraph
{
    QStringList missions;
    QMap<QString, QStringList> successors, hubs, requirements, evidence;
    QSet<QString> hasParent;
    QMap<QString, QStringList> transitions;
    QMap<QString, QString> subtitles;

    explicit MissionGraph(const GameIndex &index)
    {
        QMap<QString, QStringList> callers, publishers, setters, flags, folders;
        QSet<QString> anchors;
        QMap<QString, QStringList> chapters;
        // 过滤加载提示、片尾字幕等借用章节标题显示的消息。
        static const QRegularExpression numbered(
            R"(^(?:(?:chapter|phase)\s*[\dIVXLCDM]+(?:\b|$)|第\s*[零一二三四五六七八九十百〇\d]+\s*[章节幕]))",
            QRegularExpression::CaseInsensitiveOption);
        auto append = [](QStringList &list, const QString &value) {
            if (!value.isEmpty() && !list.contains(value)) list.append(value);
        };
        auto split = [&](QStringList &list, const QString &values) {
            for (const auto &value : values.split(',')) append(list, value.trimmed());
        };
        for (const auto &[path, doc] : index.files.asKeyValueRange()) {
            if (doc.kind == ResourceKind::Mission) missions << path;
            if (doc.kind == ResourceKind::Mission || doc.kind == ResourceKind::Extension)
                anchors.insert(path);
            if (doc.kind == ResourceKind::Computer) {
                for (const auto &e : doc.elements) {
                    if (e.tag != "missionHubServer") continue;
                    for (auto [key, file] : e.links.asKeyValueRange())
                        if (key.startsWith("missionFolderPath")) append(folders[file], path);
                }
                continue;
            }
            if (!anchors.contains(path) && doc.kind != ResourceKind::Actions &&
                doc.kind != ResourceKind::Faction && doc.kind != ResourceKind::HackScript) continue;
            for (const auto &e : doc.elements) {
                if (e.tag == "posting" && e.parent == 0 && doc.kind == ResourceKind::Mission)
                    split(requirements[path], e.attributes.value("reqs"));
                if (e.role == Role::Next || e.role == Role::Branch || e.tag == "StartingMission") {
                    if (!e.target.isEmpty()) hasParent.insert(e.target);
                    continue;
                }
                if (e.role != Role::Command && e.role != Role::Action && e.role != Role::Entry &&
                    e.role != Role::Script && e.tag != "Faction") continue;
                const auto cmd = e.role == Role::Command ? e.text :
                    e.tag == "RunFunction" ? e.attributes.value("FunctionName") : QString();
                if (e.tag == "ShowChapterTitle") {
                    const auto title = e.attributes.value("ChapterTitle").trimmed();
                    if (numbered.match(title).hasMatch()) {
                        append(chapters[path], title);
                        subtitles[title] = e.attributes.value("ChapterSubTitle").trimmed();
                    }
                }
                if (cmd.startsWith("addFlags:")) {
                    QStringList names;
                    split(names, cmd.section(':', 1));
                    for (const auto &name : names) append(flags[name], path);
                }
                if (cmd.startsWith("setHubServer:")) {
                    const auto hub = index.computers.value(cmd.section(':', 1).trimmed().toCaseFolded());
                    if (!hub.isEmpty()) append(setters[hub], path);
                }
                if (e.target.isEmpty() || cmd.startsWith("setFaction:")) continue;
                const auto target = index.files.constFind(e.target);
                if (target == index.files.cend()) continue;
                if (target->kind == ResourceKind::Actions || target->kind == ResourceKind::Faction ||
                    target->kind == ResourceKind::HackScript) {
                    append(callers[e.target], path);
                } else if (target->kind == ResourceKind::Mission &&
                           (e.tag == "LoadMission" || e.tag == "AddMissionToHubServer")) {
                    append(publishers[e.target], path);
                    if (e.tag == "AddMissionToHubServer")
                        append(hubs[e.target], e.attributes.value("TargetComp"));
                    append(evidence[e.target], e.tag + " · " + path + ":" + QString::number(e.line));
                }
            }
        }

        QHash<QString, QStringList> origins;
        auto upstream = [&](const QString &source) {
            if (origins.contains(source)) return origins.value(source);
            QStringList result, todo{source};
            QSet<QString> seen;
            while (!todo.isEmpty()) {
                const auto current = todo.takeLast();
                if (seen.contains(current)) continue;
                seen.insert(current);
                if (anchors.contains(current)) result << current;
                else todo.append(callers.value(current));
            }
            result.sort();
            origins.insert(source, result);
            return result;
        };
        for (const auto &[source, titles] : chapters.asKeyValueRange())
            for (const auto &parent : upstream(source))
                for (const auto &title : titles) append(transitions[parent], title);
        for (const auto &mission : std::as_const(missions)) {
            auto connect = [&](const QStringList &sources, const QString &reason) {
                bool found = false;
                for (const auto &source : sources) {
                    for (const auto &parent : upstream(source)) {
                        if (!reason.isEmpty() && parent == mission) continue;
                        append(successors[parent], mission);
                        hasParent.insert(mission);
                        if (!reason.isEmpty()) append(evidence[mission], reason + " · " + source);
                        found = true;
                    }
                }
                return found;
            };
            connect(publishers.value(mission), {});
            if (!folders.contains(mission) && !hubs.contains(mission)) continue;
            // posting.reqs 是领取条件，不代表自动接取。找不到标记来源时才退回到设置 Hub 的位置。
            bool gated = false;
            for (const auto &name : requirements.value(mission))
                if (connect(flags.value(name), "addFlags:" + name)) gated = true;
            for (const auto &hub : folders.value(mission)) {
                append(hubs[mission], index.files.constFind(hub)->elements.first().attributes.value("id"));
                append(evidence[mission], "missionHubServer · " + hub);
                if (!gated) connect(setters.value(hub), "setHubServer");
            }
        }
    }
};

struct Timeline
{
    const GameIndex &index;
    FlowSection &section;
    QMap<QString, int> ancestors;
    // 展开过程中读取过的文件，用于判断结果能否沿用。
    QHash<QString, GameResource> *uses = nullptr;

    const GameResource *look(const QString &path)
    {
        const auto found = index.files.constFind(path);
        const auto *doc = found == index.files.cend() ? nullptr : &found.value();
        if (uses) uses->insert(path, doc ? *doc : GameResource{});
        return doc;
    }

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
            const auto *target = look(e.target);
            tip += "\n→ " + e.target;
            if (target) tip += "\n" + target->source.left(260).simplified();
        }
        if (!e.plugin.isEmpty())
            tip += "\nPF · " + e.plugin;
        if (!e.text.isEmpty())
            tip += "\n" + e.text.left(500);
        section.nodes.append({kind, title, detail, path, e.line, time,
                              QRectF(0, 32, kWidth, 48), tip, e.ordinal});
        auto &node = section.nodes.last();
        node.mod = !e.plugin.isEmpty();
        node.owner = e.parent;
        if (e.role == Role::Condition || e.role == Role::Trigger) {
            node.phrase = conditionText(e, &node.clause);
        } else if (kind != FlowKind::File && kind != FlowKind::Missing) {
            node.summary = entrySummary(e);
            node.delay = e.delay;
        }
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
        const auto *found = look(e.target);
        if (!found || (e.expected != ResourceKind::Other && found->kind != e.expected)) {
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
        section.nodes[file].expanded = true;
        ancestors.insert(e.target, file);
        expand(e.target, *found, file, time);
        ancestors.remove(e.target);
    }

    void expand(const QString &target, const GameResource &doc, int file, double time)
    {
        int condition = file;
        QList<QList<int>> runs;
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
                if (runs.isEmpty())
                    runs.append(QList<int>{});
                runs.last().append(section.nodes.size());
                actionChain(target, child, condition, time);
            }
            if (child.role == Role::Trigger || child.role == Role::Condition)
                runs.append(QList<int>{});
        }
        for (const auto &run : std::as_const(runs)) {
            if (run.size() < 2)
                continue;
            for (int i = 0; i < run.size(); ++i) {
                for (int id : {run.at(i), run.at(i) + 1}) {
                    auto &node = section.nodes[qMin(id, int(section.nodes.size()) - 1)];
                    if (id != run.at(i) && node.kind != FlowKind::Trigger)
                        continue;
                    node.order = i + 1;
                }
                section.nodes[run.at(i)].tooltip += tr("\n同一条件内第 %1 条，按 XML 顺序").arg(i + 1);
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
            if (e.role == Role::Command || e.role == Role::Entry || e.tag == "Faction")
                follow(path, e, root, 0);
            return root;
        };
        for (const auto &e : doc.elements) {
            if (e.tag == "Faction" && e.expected == ResourceKind::Faction)
                group(e, tr("阵营触发条件"), e.text);
            if (e.tag == "StartingActions" && e.role == Role::Entry)
                group(e, e.tag, e.text);
            if (e.role == Role::Command && e.tag == "missionStart")
                group(e, e.tag, e.text);
        }
        for (const auto &e : doc.elements) {
            if (e.tag != "ActionsToRunOnSequencerStart" || e.role != Role::Entry || e.reference.trimmed().isEmpty())
                continue;
            QString flag;
            for (const auto &other : doc.elements)
                if (other.parent == e.parent && other.tag == "SequencerFlagRequiredForStart")
                    flag = other.text.trimmed();
            // 何时运行由玩家决定，单独成组，组内时间从启动时算起。
            const int root = group(e, tr("Sequencer 启动"), flag.isEmpty() ? tr("由玩家触发") : "Flag · " + flag);
            section.nodes[root].tooltip += tr("\n玩家运行 ExtensionSequencer 时触发，无法推断相对流程的时刻") +
                (flag.isEmpty() ? QString() : tr("\n需要先具有 Flag %1").arg(flag));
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

// 末尾任务的终点是结束命令触发的最后一个延迟动作。没有延迟动作时，结束命令本身即为终点。
void markFinish(FlowSection &s)
{
    const auto parents = s.parents();
    int end = -1, goals = -1;
    for (int i = 1; i < s.nodes.size(); ++i) {
        if (parents.at(i) || s.nodes.at(i).kind != FlowKind::Event)
            continue;
        if (s.nodes.at(i).title == "missionEnd") end = i;
        else if (goals < 0 && s.nodes.at(i).title.startsWith(tr("任务目标"))) goals = i;
    }
    int finish = end < 0 ? goals : end;
    if (finish < 0)
        return;
    bool uncertain = false;
    if (end >= 0) {
        QList<bool> reached(s.nodes.size(), false);
        reached[end] = true;
        for (int i = end + 1; i < s.nodes.size(); ++i) {
            if (!reached.at(parents.at(i)))
                continue;
            const auto &n = s.nodes.at(i);
            // 其他条件何时满足无法静态判断，不参与计算。
            if (n.kind == FlowKind::Condition && n.title != "Instantly") {
                uncertain = true;
                continue;
            }
            reached[i] = true;
            if (n.kind == FlowKind::Trigger && n.seconds >= s.nodes.at(finish).seconds)
                finish = i;
        }
    }
    auto &node = s.nodes[finish];
    node.finish = true;
    node.tooltip += tr("\n末尾任务的终点") + (uncertain ? tr("。结束命令还挂载了其他条件，满足后可能更晚结束") : QString());
}

// Rebuild chain partitions in traversal order. The trigger of a delayed
// action belongs to its mount, including when that mount starts a new group.
void partition(FlowSection &s, const QJsonObject &layout, const GameIndex &index)
{
    const auto names = layout.value("groups").toObject(), shifts = layout.value("shifts").toObject();
    const auto owner = index.files.value(s.path).uuid;
    const auto scope = owner.isEmpty() ? s.path : owner;
    auto object = [&](const FlowNode &node) {
        auto doc = index.files.constFind(node.path);
        return doc == index.files.cend() || node.ordinal < 0 || node.ordinal >= doc->elements.size()
            ? QString() : doc->elements.at(node.ordinal).uuid;
    };
    auto derive = [](const QString &id, const QString &name) {
        return QUuid::createUuidV5(QUuid(id), name).toString(QUuid::WithoutBraces);
    };
    auto annotate = [&](FlowNode &node, const FlowNode *parent) {
        if (parent && parent->path == node.path && parent->ordinal == node.ordinal) return;
        const auto doc = index.files.constFind(node.path);
        if (doc == index.files.cend() || node.ordinal < 0 || node.ordinal >= doc->elements.size()) return;
        const auto &e = doc->elements.at(node.ordinal);
        node.note = e.note + (e.note.isEmpty() || e.groupNote.isEmpty() ? QString() : QString("\n")) + e.groupNote;
        if (!node.note.isEmpty()) node.tooltip += tr("\n注释 · ") + node.note.left(800);
    };
    QMap<QString, int> twins;
    auto identify = [&](FlowNode &node, const QString &parent, int repeat) {
        const auto id = object(node);
        if (id.isEmpty()) return;
        const auto kind = QString::number(int(node.kind));
        node.object = kind + "|" + id;
        node.priorId = derive(id, scope + "|" + kind + "|" + QString::number(repeat));
        const auto name = (parent.isEmpty() ? scope : parent) + "|" + kind;
        const int twin = twins[id + "|" + name]++;
        node.viewId = derive(id, twin ? name + "|" + QString::number(twin) : name);
    };
    if (!s.nodes.isEmpty()) {
        identify(s.nodes[0], {}, 0);
        annotate(s.nodes[0], nullptr);
    }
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
        identify(n, parents[i] ? parent.viewId : QString(), repeat);
        annotate(n, &parent);
        n.key = n.viewId.isEmpty() || names.contains(n.legacyKey) ? n.legacyKey
            : names.contains(n.viewId) || !names.contains(n.priorId) ? n.viewId : n.priorId;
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
        n.base = bases.at(n.group);
        n.seconds -= n.base;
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
        double h = 24 + rows * 76;
        for (int i : ids) {
            auto &n = s.nodes[i];
            // 触发点始终与挂载点同行。首行是分组边界，不能越过。
            const auto &anchor = n.kind == FlowKind::Trigger ? s.nodes.at(parents.at(i)) : n;
            const double wanted = shifts.value(shifts.contains(anchor.viewId) ? anchor.viewId : anchor.key).toDouble();
            if (!wanted || !std::isfinite(wanted)) continue;
            const double top = n.box.top();
            n.box.moveTop(s.upward ? qBound(-20000., top + wanted, 32.) : qBound(32., top + wanted, 20000.));
            n.shift = n.box.top() - top;
            h = qMax(h, s.upward ? 128 - n.box.top() : n.box.bottom() + 16);
        }
        s.groups.append(QRectF(left, s.upward ? 112 - h : 0, lanes.first().right + 58 - left, h));
        s.height = qMax(s.height, h);
        left = s.groups.last().right() + 22;
    }
}

// 分析未改动的文件共用同一份数据，比较地址即可。
bool same(const GameResource &a, const GameResource &b)
{
    return a.kind == b.kind && a.malformed == b.malformed && a.uuid == b.uuid && a.elements.size() == b.elements.size() &&
        a.elements.constData() == b.elements.constData() && a.source.constData() == b.source.constData();
}

QString cacheKey(const FlowSection &s) { return s.path + "|" + QString::number(int(s.nodes.first().kind)); }

// 分组名称或位置调整发生变化的键。
QSet<QString> changedKeys(const QJsonObject &a, const QJsonObject &b)
{
    QSet<QString> out;
    for (auto it = a.begin(); it != a.end(); ++it) if (b.value(it.key()) != it.value()) out.insert(it.key());
    for (auto it = b.begin(); it != b.end(); ++it) if (!a.contains(it.key())) out.insert(it.key());
    return out;
}

void organize(FlowLayout &out, const QJsonObject &layout, const QMap<QString, int> &placed, const GameIndex &index, FlowCache *cache)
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
    const auto spots = layout.value("spots").toObject();
    for (auto &s : out.sections)
        if (const auto spot = spots.value(s.path).toObject(); !s.floating() && !spot.isEmpty())
            s.offset = {spot.value("x").toDouble(), spot.value("y").toDouble()};
    QSet<QString> touched;
    if (cache) {
        const auto groups = layout.value("groups").toObject(), shifts = layout.value("shifts").toObject();
        touched = changedKeys(cache->groups, groups) + changedKeys(cache->shifts, shifts);
        cache->groups = groups;
        cache->shifts = shifts;
    }
    for (auto &s : out.sections) {
        const auto entry = cache && !s.floating() ? cache->entries.find(cacheKey(s)) : QHash<QString, FlowCache::Entry>::iterator();
        if (!cache || s.floating() || entry == cache->entries.end()) {
            partition(s, layout, index);
            continue;
        }
        auto &ready = entry->ready;
        const bool finish = std::any_of(s.nodes.cbegin(), s.nodes.cend(), [](const auto &n) { return n.finish; });
        const bool valid = !ready.nodes.isEmpty() && entry->finish == finish && ready.upward == s.upward &&
            (touched.isEmpty() || std::none_of(ready.nodes.cbegin(), ready.nodes.cend(), [&](const auto &n) {
                return touched.contains(n.viewId) || touched.contains(n.priorId) || touched.contains(n.legacyKey); }));
        if (!valid) {
            partition(s, layout, index);
            ready = s;
            entry->finish = finish;
            continue;
        }
        s.nodes = ready.nodes;
        s.groups = ready.groups;
        s.groupNames = ready.groupNames;
        s.groupKeys = ready.groupKeys;
        s.height = ready.height;
    }

    const auto joins = layout.value("joins").toObject();
    for (auto [source, value] : joins.asKeyValueRange()) {
        const auto join = value.toObject();
        int a = placed.value(source.toString(), -1), b = placed.value(join.value("section").toString(), -1);
        if (a < 1 || b < 1 || a == b)
            continue;
        const auto &dest = out.sections.at(b);
        const int target = dest.find(join.value("node").toString());
        if (target < 0)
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
    const auto links = layout.value("links").toObject();
    for (auto [id, value] : links.asKeyValueRange()) {
        const auto link = value.toObject();
        auto end = [&](const char *name) {
            const auto point = link.value(QLatin1String(name)).toObject();
            const int section = placed.value(point.value("section").toString(), -1);
            return QPair<int,int>(section, section < 0 ? -1 : out.sections.at(section).find(point.value("node").toString()));
        };
        const auto from = end("from"), to = end("to");
        if (from.second < 0 || to.second < 0)
            out.lostLinks.append(id.toString());
        else
            out.links.append({id.toString(), from.first, from.second, to.first, to.second});
    }
}
}

QString conditionText(const GameElement &e, QString *extra)
{
    const auto &a = e.attributes;
    const auto target = a.value("target").trimmed();
    const auto place = target.isEmpty() ? QString("?") : target;
    const auto flags = flagList(a.value("requiredFlags"));
    QStringList more;
    QString text;
    if (a.value("needsMissionComplete").compare("true", Qt::CaseInsensitive) == 0) more << tr("任务完成后");
    if (e.role == Role::Trigger) {
        text = "Rank ≥ " + a.value("ValueRequired");
        if (const auto names = flagList(a.value("Flags")); !names.isEmpty()) more << tr("且有标记 %1").arg(names);
    } else if (e.tag == "Instantly") {
        text = tr("立即");
    } else if (e.tag == "HasFlags") {
        text = tr("有标记 %1 时").arg(flags.isEmpty() ? QString("?") : flags);
    } else if (e.tag == "DoesNotHaveFlags") {
        const auto names = flagList(a.value("Flags"));
        text = tr("没有标记 %1 时").arg(names.isEmpty() ? QString("?") : names);
    } else if (e.tag == "OnConnect" || e.tag == "OnAdminGained" || e.tag == "OnDisconnect") {
        if (e.tag == "OnConnect") text = tr("连接到 %1 时").arg(place);
        else if (e.tag == "OnAdminGained") text = tr("取得 %1 的权限时").arg(place);
        else text = target.isEmpty() || target.compare("NONE", Qt::CaseInsensitive) == 0 ? tr("断开任意节点时") : tr("断开 %1 时").arg(place);
        if (!flags.isEmpty()) more << tr("且有标记 %1").arg(flags);
    } else {
        text = e.tag;
        for (const auto &value : a)
            if (!value.isEmpty()) more << value;
    }
    if (extra) *extra = more.join(" · ");
    return text;
}

QString entrySummary(const GameElement &e)
{
    const auto &a = e.attributes;
    const auto text = e.text.left(200).simplified();
    if (e.role == Role::Script || e.role == Role::Command || e.role == Role::Next || e.role == Role::Entry || e.tag == "Faction") {
        const auto value = a.value("val");
        return value.isEmpty() || value == "1" ? text : text + "  ×" + value;
    }
    if (e.tag == "AddIRCMessage") return a.value("Author") + (a.value("Author").isEmpty() ? "" : "：") + text;
    if (e.tag == "RunFunction") {
        const auto value = a.value("FunctionValue");
        return a.value("FunctionName") + (value.isEmpty() || value == "0" ? QString() : "  " + value);
    }
    // 目标写在最前，时间在时间轴上已经可见。
    QStringList parts;
    static const QStringList first{"target", "Target", "TargetComp", "SourceComp", "DestComp", "MissionName", "MissionFilepath", "Filepath"};
    static const QStringList skip{"Delay", "DelayHost", "type"};
    for (const auto &key : first)
        if (!a.value(key).isEmpty()) parts << a.value(key);
    for (auto [key, value] : a.asKeyValueRange())
        if (!first.contains(key) && !skip.contains(key) && !value.isEmpty()) parts << value;
    if (!text.isEmpty()) parts << text;
    return parts.join("  ").left(200).simplified();
}

QList<int> FlowSection::parents() const
{
    QList<int> result(nodes.size(), 0);
    for (const auto &edge : edges)
        if (!edge.loop)
            result[edge.to] = edge.from;
    return result;
}

QRectF FlowSection::extent(bool folded) const
{
    QRectF box = nodes.first().box;
    if (!folded)
        for (const auto &group : groups) box |= group;
    return box;
}

// 空键表示标题节点。
int FlowSection::find(const QString &key) const
{
    if (key.isEmpty())
        return 0;
    for (int i = 0; i < nodes.size(); ++i)
        if (nodes.at(i).key == key || nodes.at(i).legacyKey == key || nodes.at(i).viewId == key)
            return i;
    // 旧标识按出现次序编号，只在没有更可靠的匹配时使用。
    for (int i = 0; i < nodes.size(); ++i)
        if (nodes.at(i).priorId == key)
            return i;
    return -1;
}

QStringList FlowSection::chain(int node) const
{
    QStringList result;
    const auto from = parents();
    for (int at = node; at >= 0; at = at ? from.at(at) : -1)
        result.append(nodes.at(at).object);
    return result;
}

QJsonObject FlowLayout::anchor(QJsonObject layout, bool *moved) const
{
    if (moved) *moved = false;
    if (!stale.isEmpty())
        return layout;
    struct Spot { int section, node; };
    const auto saved = layout.value("anchors").toObject();
    QJsonObject anchors;
    auto locate = [&](const QString &key, const QString &section) {
        for (int i = 0; i < sections.size(); ++i)
            if (section.isEmpty() || sections.at(i).path == section)
                if (const int node = sections.at(i).find(key); node >= 0)
                    return Spot{i, node};
        return Spot{-1, -1};
    };
    // 返回锚点现在的位置。找不到或不唯一时保留原记录，交给用户重新关联。
    auto resolve = [&](const QString &key, const QString &section) {
        auto spot = key.isEmpty() ? Spot{-1, -1} : locate(key, section);
        if (spot.section < 0 && !key.isEmpty()) {
            const auto wanted = saved.value(key).toVariant().toStringList();
            int best = 0;
            bool tie = false;
            for (int i = 0; !wanted.isEmpty() && !wanted.first().isEmpty() && i < sections.size(); ++i) {
                if (sections.at(i).floating())
                    continue;
                for (int j = 1; j < sections.at(i).nodes.size(); ++j) {
                    if (sections.at(i).nodes.at(j).object != wanted.first())
                        continue;
                    const auto chain = sections.at(i).chain(j);
                    int score = 0;
                    while (score < chain.size() && score < wanted.size() && chain.at(score) == wanted.at(score))
                        ++score;
                    if (score > best) {
                        best = score;
                        spot = {i, j};
                        tie = false;
                    } else if (score == best) {
                        tie = true;
                    }
                }
            }
            if (tie) spot = {-1, -1};
            if (spot.section >= 0 && moved) *moved = true;
        }
        if (spot.section < 0) {
            if (saved.contains(key)) anchors[key] = saved.value(key);
            return spot;
        }
        if (const auto &n = sections.at(spot.section).nodes.at(spot.node); spot.node && !n.viewId.isEmpty())
            anchors[n.viewId] = QJsonArray::fromStringList(sections.at(spot.section).chain(spot.node));
        return spot;
    };
    auto name = [&](Spot spot) {
        const auto &n = sections.at(spot.section).nodes.at(spot.node);
        return spot.node ? n.viewId.isEmpty() ? n.key : n.viewId : QString();
    };
    for (const QString area : {"groups", "shifts"}) {
        auto entries = layout.value(area).toObject();
        for (const auto &key : entries.keys()) {
            const auto spot = resolve(key, {});
            if (spot.section < 0 || !spot.node) continue;
            const auto next = name(spot);
            if (next == key || entries.contains(next)) continue;
            entries[next] = entries.take(key);
        }
        if (!entries.isEmpty()) layout[area] = entries;
    }
    auto point = [&](QJsonObject at) {
        const auto key = at.value("node").toString();
        if (key.isEmpty()) return at;
        if (const auto spot = resolve(key, at.value("section").toString()); spot.section >= 0) {
            at["section"] = sections.at(spot.section).path;
            at["node"] = name(spot);
        }
        return at;
    };
    auto joins = layout.value("joins").toObject();
    for (const auto &key : joins.keys()) joins[key] = point(joins.value(key).toObject());
    if (!joins.isEmpty()) layout["joins"] = joins;
    auto links = layout.value("links").toObject();
    for (const auto &key : links.keys()) {
        auto link = links.value(key).toObject();
        for (const QString end : {"from", "to"}) link[end] = point(link.value(end).toObject());
        links[key] = link;
    }
    if (!links.isEmpty()) layout["links"] = links;
    if (anchors.isEmpty()) layout.remove("anchors");
    else layout["anchors"] = anchors;
    return layout;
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
    Timeline timeline{index,s};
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
        s.nodes[file].expanded = true;
        timeline.expand(path,it.value(),file,0);
    }
    partition(s,layout,index);
    flow.sections.append(s);
    return flow;
}

FlowLayout FlowLayout::build(const GameIndex &index, const QJsonObject &layout, FlowCache *cache)
{
    FlowLayout out;
    QHash<QString, FlowCache::Entry> entries;
    QString entry;
    for (auto [path, doc] : index.files.asKeyValueRange())
        if (doc.kind == ResourceKind::Extension)
            entry = path;
    const MissionGraph graph(index);
    struct Visit { QString path; int from; bool branch; };
    QList<Visit> pending{{entry, -1, false}};
    QMap<QString, int> placed;
    // 先排可达链，再排无前驱的独立链，最后处理完全封闭的环。不制造虚假的起点连线。
    QStringList remaining;
    for (const auto &path : graph.missions)
        if (!graph.hasParent.contains(path)) remaining << path;
    remaining.append(graph.missions);
    QSet<QString> detached;
    bool independent = false;
    while (!pending.isEmpty() || !remaining.isEmpty()) {
        if (pending.isEmpty()) {
            const auto path = remaining.takeFirst();
            if (placed.contains(path)) continue;
            independent = true;
            pending.append({path, -1, false});
        }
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
        const bool start = visit.path == entry;
        if (independent) detached.insert(visit.path);
        QString title = start ? QString("Extension Start") : fileName(visit.path);
        QString detail = start ? tr("StartingMission 未设置") : tr("无后继任务");
        QSet<QString> direct;
        for (const auto &e : it->elements) {
            if (e.tag == "StartingMission" || e.role == Role::Next) {
                detail = (start ? "StartingMission  " : "→  ") + fileName(e.text);
                if (!e.target.isEmpty()) {
                    direct.insert(e.target);
                    pending.prepend({e.target, id, false});
                }
            } else if (e.role == Role::Branch && !e.target.isEmpty()) {
                direct.insert(e.target);
                pending.append({e.target, id, true});
            }
        }
        const auto kind = start ? FlowKind::Start : visit.branch ? FlowKind::Branch : FlowKind::Mission;
        section.nodes.append({kind, title, detail, visit.path, 1, 0, QRectF(0, 0, 208, 84), visit.path + "\n" + detail});
        const auto key = cacheKey(section);
        const auto kept = cache ? cache->entries.constFind(key) : QHash<QString, FlowCache::Entry>::const_iterator();
        if (cache && kept != cache->entries.cend() && std::all_of(kept->uses.keyValueBegin(), kept->uses.keyValueEnd(), [&](const auto &use) {
                const auto now = index.files.constFind(use.first);
                return same(now == index.files.cend() ? GameResource{} : now.value(), use.second);
            })) {
            section = kept->raw;
            entries.insert(key, *kept);
        } else {
            FlowCache::Entry entry;
            Timeline timeline{index, section};
            if (cache) timeline.uses = &entry.uses;
            timeline.build(it.value());
            if (cache) {
                entry.uses.insert(visit.path, it.value());
                entry.raw = section;
                entries.insert(key, entry);
            }
        }
        for (const auto &load : graph.successors.value(visit.path))
            if (!direct.contains(load)) pending.append({load, id, true});
        out.sections.append(std::move(section));
    }
    for (int i = 1; i < out.sections.size(); ++i) {
        const auto &elements = index.files.constFind(out.sections.at(i).path)->elements;
        const bool leads = std::any_of(out.routes.cbegin(), out.routes.cend(), [i](const auto &r) { return r.from == i; }) ||
            std::any_of(elements.cbegin(), elements.cend(), [](const auto &e) {
                return (e.role == Role::Next || e.role == Role::Branch) && !e.reference.isEmpty(); });
        if (!leads)
            markFinish(out.sections[i]);
    }
    // 清理已不存在的任务。
    if (cache) cache->entries = std::move(entries);
    const auto axes = layout.value("axes").toObject();
    QHash<QString, QString> homes;
    if (!axes.isEmpty()) {
        QSet<QString> wanted;
        for (const auto &axis : axes) wanted.insert(axis.toObject().value("uuid").toString());
        wanted.remove({});
        if (!wanted.isEmpty())
            for (auto file = index.files.cbegin(); file != index.files.cend(); ++file)
                for (const auto &e : file->elements)
                    if (wanted.contains(e.uuid) && !homes.contains(e.uuid)) homes.insert(e.uuid, file.key());
    }
    for (auto [id, value] : axes.asKeyValueRange()) {
        const auto axis = value.toObject();
        auto path = axis.value("path").toString();
        const auto wanted = axis.value("uuid").toString();
        const bool byId = !wanted.isEmpty() && !index.files.isEmpty() &&
            std::any_of(index.files.cbegin(),index.files.cend(),[](const auto &d){ return !d.uuid.isEmpty(); });
        if (byId) path = homes.value(wanted, path);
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
            // 组内编辑以所在的条件为轨道标题。
            if (e.parent >= 0) section.nodes[0].phrase = conditionText(file->elements.at(e.parent), &section.nodes[0].clause);
            Timeline{index, section}.actionChain(path, e, 0, 0);
            out.sections.append(std::move(section));
            break;
        }
    }
    // 仅用真实任务边推断章节。多条前驱携带不同章节时不强行归类，也不修改手动 Phase。
    QMap<int, QList<int>> children;
    QMap<int, QStringList> previous;
    QMap<int, QSet<QString>> chapters;
    QList<int> todo;
    for (const auto &route : std::as_const(out.routes)) {
        const auto &from = out.sections.at(route.from).path;
        previous[route.to] << from;
        const auto titles = graph.transitions.value(from);
        if (titles.isEmpty()) children[route.from] << route.to;
        else if (titles.size() == 1) {
            chapters[route.to].insert(titles.first());
            todo << route.to;
        }
    }
    while (!todo.isEmpty()) {
        const int from = todo.takeFirst();
        for (const int to : children.value(from)) {
            if (!to || chapters.value(to).size() >= 2) continue;
            const auto count = chapters.value(to).size();
            chapters[to].unite(chapters.value(from));
            if (chapters.value(to).size() != count) todo << to;
        }
    }
    organize(out, layout, placed, index, cache);
    // 来自其他文件的入边可能单独变化。分组缓存复用之后再写标题与提示。
    for (const auto &path : graph.missions) {
        const int id = placed.value(path, -1);
        if (id < 0) continue;
        auto &head = out.sections[id].nodes.first();
        QStringList badges;
        if (detached.contains(path)) badges << tr("未接入入口");
        if (graph.hubs.contains(path)) {
            badges << "Hub " + graph.hubs.value(path).join(", ");
            if (!graph.requirements.value(path).isEmpty())
                badges << graph.requirements.value(path).join(" + ");
        }
        if (head.detail == "→  NONE" || head.detail == tr("无后继任务")) {
            const auto next = graph.successors.value(path);
            if (!next.isEmpty()) {
                head.detail = next.size() == 1 ? "→  " + fileName(next.first()) : tr("%1 个后续任务").arg(next.size());
                head.tooltip = path + "\n" + head.detail;
            }
        }
        if (chapters.value(id).size() == 1) {
            head.chapter = *chapters.value(id).cbegin();
            const auto subtitle = graph.subtitles.value(head.chapter);
            head.tooltip += "\n" + head.chapter + (subtitle.isEmpty() ? QString() : " · " + subtitle);
        }
        if (!badges.isEmpty()) head.detail = badges.join(" · ");
        if (previous.contains(id))
            head.tooltip += "\n" + tr("上一步") + "\n" + previous.value(id).join("\n");
        if (graph.evidence.contains(path))
            head.tooltip += "\n" + graph.evidence.value(path).join("\n");
        if (!badges.isEmpty()) head.tooltip += "\n" + head.detail;
    }
    return out;
}
}
