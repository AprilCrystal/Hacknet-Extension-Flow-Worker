#include "FileTabs.h"
#include "canvas/MapView.h"
#include <QDir>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMenu>
#include <QMessageBox>
#include <QSaveFile>
#include <QStatusBar>
#include <QUuid>

namespace hefw {
namespace {
QString id() { return QUuid::createUuid().toString(QUuid::WithoutBraces); }
QString location(const QString &root) { return QDir(root).filePath(".hefw/layout.json"); }
}

void FileTabs::readWorkspace()
{
    m_joinFrom.clear();
    m_linkFrom = {};
    m_focus.clear();
    for (auto *history : {&m_undo, &m_redo})
        history->removeIf([](const Group &g) { return g.isEmpty() || !g.from.isEmpty(); });
    m_workspace = {{"version", 1}};
    m_layoutPending = m_relocated = false;
    m_savedLayout.clear();
    QFile in(location(m_root));
    if (!m_root.isEmpty() && in.exists()) {
        if (in.open(QIODevice::ReadOnly))
            m_savedLayout = in.readAll();
        m_workspace = QJsonDocument::fromJson(m_savedLayout).object();
    }
}

// 流程更新后锚点可能换了位置。源码尚未保存时只改内存，避免布局先于源码落盘。
void FileTabs::followAnchors()
{
    if (!m_flow || m_relocated || m_root.isEmpty() || m_workspace.value("version").toInt() != 1)
        return;
    bool moved = false;
    const auto next = m_flow->anchor(m_workspace, &moved);
    if (!moved || next == m_workspace) {
        if (m_layoutPending && dirtyPaths().isEmpty()) flushLayout();
        return;
    }
    m_workspace = next;
    m_layoutPending = true;
    if (dirtyPaths().isEmpty()) flushLayout();
    emit layoutChanged();
}

void FileTabs::flushLayout()
{
    if (!m_layoutPending || !writeWorkspace(m_workspace, false))
        return;
    m_layoutPending = false;
}

bool FileTabs::saveWorkspace(QJsonObject next, bool record)
{
    if (next == m_workspace)
        return true;
    if (m_flow && !m_relocated)
        next = m_flow->anchor(next);
    if (!writeWorkspace(next, true))
        return false;
    m_layoutPending = false;
    if (record) {
        Group step;
        step.snapshot = m_workspace;
        m_undo.append(step);
        m_redo.clear();
    }
    m_workspace = next;
    emit layoutChanged();
    for (auto *page : m_files)
        if (page->property("resourceView").toBool())
            refreshResource(qobject_cast<MapView *>(page));
    if (!m_focus.isEmpty() && visibleMap() && visibleMap()->containsSection(m_focus)) {
        visibleMap()->focusNode(m_focus, 0);
        m_focus.clear();
    }
    return true;
}

bool FileTabs::writeWorkspace(const QJsonObject &next, bool report)
{
    QFile current(location(m_root));
    if (m_root.isEmpty() || m_workspace.value("version").toInt() != 1 ||
        (current.exists() ? !current.open(QIODevice::ReadOnly) || current.readAll() != m_savedLayout
                          : !m_savedLayout.isEmpty())) {
        if (report) QMessageBox::warning(this, tr("布局未保存"), tr("布局文件异常、版本不兼容或已在外部修改。请重新打开项目检查。"));
        return false;
    }
    current.close();
    QSaveFile out(location(m_root));
    const auto data = QJsonDocument(next).toJson();
    if (!QDir(m_root).mkpath(".hefw") || !out.open(QIODevice::WriteOnly) ||
        out.write(data) != data.size() || !out.commit()) {
        if (report) QMessageBox::warning(this, tr("布局未保存"), out.errorString());
        return false;
    }
    m_savedLayout = data;
    return true;
}

QJsonObject FileTabs::remapped(QJsonObject layout, const QMap<QString,QString> &changes)
{
    auto path = [&](QString original) { return changes.value(original,original); };
    for (const auto &area : {QString("phases"),QString("axes"),QString("joins"),QString("spots")}) {
        auto entries = layout.value(area).toObject();
        if (entries.isEmpty()) continue;
        for (const auto &key : entries.keys()) {
            auto entry = entries.value(key).toObject();
            if (area == "phases") {
                auto members = entry["members"].toArray();
                for (int i=0;i<members.size();++i) members[i] = path(members.at(i).toString());
                entry["members"] = members;
            } else {
                for (QString field : {"path","owner","section"})
                    if (entry.contains(field)) entry[field] = path(entry.value(field).toString());
            }
            const auto next = area == "joins" || area == "spots" ? path(key) : key;
            if (next != key && entries.contains(next)) continue;
            if (next != key) entries.remove(key);
            entries[next] = entry;
        }
        layout[area] = entries;
    }
    auto links = layout.value("links").toObject();
    for (const auto &key : links.keys()) {
        auto link = links.value(key).toObject();
        for (const QString end : {"from","to"}) {
            auto point = link.value(end).toObject();
            point["section"] = path(point.value("section").toString());
            link[end] = point;
        }
        links[key] = link;
    }
    if (!links.isEmpty()) layout["links"] = links;
    return layout;
}

void FileTabs::remapWorkspace(const QMap<QString,QString> &changes)
{
    if (saveWorkspace(remapped(m_workspace, changes), false)) {
        for (auto *history : {&m_undo,&m_redo})
            for (auto &step : *history) if (step.isEmpty()) step.snapshot = remapped(step.snapshot, changes);
    }
}

void FileTabs::addAxis(ElementRef ref, QString owner)
{
    auto *e = EditService(m_index).element(ref);
    if (!e || e->role != Role::Action)
        return;
    if (owner.isEmpty() && m_flow && !m_flow->sections.isEmpty())
        owner = m_flow->sections.first().path;
    double y = 0;
    if (m_flow) {
        for (const auto &s : m_flow->sections) {
            if (s.floating() && s.owner == owner)
                y = qMax(y, s.offset.y() + s.height + 56);
        }
    }
    auto next = m_workspace;
    auto axes = next["axes"].toObject();
    m_focus = "@axis/" + id();
    axes[m_focus] = QJsonObject{{"owner", owner}, {"path", ref.path}, {"tag", e->tag},
                               {"uuid", e->uuid}, {"ordinal", ref.id}, {"x", visibleMap() ? visibleMap()->freeColumn(owner) : 1200.}, {"y", y}};
    next["axes"] = axes;
    if (!saveWorkspace(next))
        m_focus.clear();
}

void FileTabs::layoutMenu(QMenu *menu, QString path, int index, QStringList selected)
{
    if (!m_flow)
        return;
    const auto *view = qobject_cast<MapView *>(sender());
    const auto *flow = view ? &view->model() : m_flow.get();
    auto it = std::find_if(flow->sections.begin(), flow->sections.end(),
                           [&](const auto &s) { return s.path == path; });
    if (it == flow->sections.end() || index < 0 || index >= it->nodes.size())
        return;
    const auto &s = *it;
    const auto n = s.nodes.at(index);
    auto update = [this](QString area, QString key, QJsonValue value) {
        auto next = m_workspace;
        auto entries = next[area].toObject();
        if (value.isNull())
            entries.remove(key);
        else
            entries[key] = value;
        next[area] = entries;
        saveWorkspace(next);
    };
    auto name = [this](QString title, QString initial) {
        return QInputDialog::getText(this, title, tr("名称"), QLineEdit::Normal, initial).trimmed();
    };
    using K = FlowKind;
    bool mission = s.nodes.first().kind == K::Mission || s.nodes.first().kind == K::Branch;
    if (!index && mission) {
        if (!selected.contains(path))
            selected = {path};
        auto phases = m_workspace.value("phases").toObject();
        auto assign = [this, phases, selected](QString target, QString title) mutable {
            for (const auto &key : phases.keys()) {
                auto phase = phases[key].toObject();
                auto members = phase["members"].toVariant().toStringList();
                for (const auto &p : selected)
                    members.removeAll(p);
                if (members.isEmpty() && key != target)
                    phases.remove(key);
                else {
                    phase["members"] = QJsonArray::fromStringList(members);
                    phases[key] = phase;
                }
            }
            if (!target.isEmpty()) {
                auto members = phases[target].toObject()["members"].toVariant().toStringList();
                members.append(selected);
                phases[target] = QJsonObject{{"name", title}, {"members", QJsonArray::fromStringList(members)}};
            }
            auto next = m_workspace;
            next["phases"] = phases;
            saveWorkspace(next);
        };
        menu->addAction(tr("新建 Phase（%1 个任务）…").arg(selected.size()), this, [=]() mutable {
            auto title = name(tr("新建阶段"), QString::number(phases.size() + 1));
            if (!title.isEmpty())
                assign(id(), title);
        });
        if (!phases.isEmpty()) {
            auto *sub = menu->addMenu(tr("加入 Phase"));
            for (auto [view, value] : phases.asKeyValueRange()) {
                auto key = view.toString();
                auto title = value.toObject()["name"].toString();
                sub->addAction(title, this, [assign, key, title]() mutable { assign(key, title); });
            }
        }
        if (!s.phase.isEmpty()) {
            auto key = s.phase;
            auto phase = phases[key].toObject();
            menu->addAction(tr("重命名 Phase…"), this, [=]() mutable {
                auto title = name(tr("阶段"), phase["name"].toString());
                if (!title.isEmpty()) {
                    phase["name"] = title;
                    update("phases", key, phase);
                }
            });
            menu->addAction(tr("移出 Phase"), this, [assign]() mutable { assign({}, {}); });
            menu->addAction(tr("解散 Phase"), this, [=] { update("phases", key, {}); });
        }
        if (s.lane) {
            menu->addAction(tr("设置分支汇合起点"), this, [this, path] {
                m_joinFrom = path;
                if (auto *bar = window()->findChild<QStatusBar *>())
                    bar->showMessage(tr("右键目标任务或 Action，选择「在此汇合」"), 10000);
            });
            if (m_workspace.value("joins").toObject().contains(path))
                menu->addAction(tr("清除手动汇合"), this, [=] { update("joins", path, {}); });
        }
    }
    const bool action = n.kind == K::Action || n.kind == K::Mounted || n.kind == K::Trigger;
    if (mission && !m_joinFrom.isEmpty() && path != m_joinFrom && (!index || action))
        menu->addAction(tr("在此汇合（仅布局）"), this, [this, path, n, update] {
            update("joins", m_joinFrom, QJsonObject{{"section", path}, {"node", n.key}});
            m_joinFrom.clear();
        });
    if (!m_joinFrom.isEmpty())
        menu->addAction(tr("取消汇合操作"), this, [this] { m_joinFrom.clear(); });
    // 编辑器不推测标志位等间接触发，由作者手动标注。
    const bool timeline = mission || s.nodes.first().kind == K::Start;
    if (timeline && (action || n.kind == K::Condition || n.kind == K::Event || n.kind == K::Script || (!index && mission))) {
        const QJsonObject here{{"section", path}, {"node", index ? n.key : QString()}};
        const auto place = s.nodes.first().title + (index ? "  ›  " + n.title : QString());
        if (index)
            menu->addAction(tr("设为跨任务触发起点"), this, [this, here, place] {
                m_linkFrom = {{"point", here}, {"title", place}};
                if (auto *bar = window()->findChild<QStatusBar *>())
                    bar->showMessage(tr("右键另一任务中被触发的节点，选择「确认跨任务触发」"), 10000);
            });
        const auto start = m_linkFrom.value("point").toObject();
        if (!start.isEmpty()) {
            if (start.value("section").toString() != path)
                menu->addAction(tr("确认跨任务触发（来自 %1）").arg(m_linkFrom.value("title").toString()), this, [=] {
                    m_linkFrom = {};
                    update("links", id(), QJsonObject{{"from", start}, {"to", here}});
                });
            menu->addAction(tr("取消跨任务触发"), this, [this] { m_linkFrom = {}; });
        }
        for (const auto &link : flow->links) {
            const auto &a = flow->sections.at(link.fromSection), &b = flow->sections.at(link.toSection);
            const bool from = a.path == path && link.fromNode == index, to = b.path == path && link.toNode == index;
            if (!from && !to)
                continue;
            const auto &other = from ? b : a;
            menu->addAction(tr("移除跨任务触发 %1 %2  ›  %3").arg(from ? "→" : "←", other.nodes.first().title,
                                other.nodes.at(from ? link.toNode : link.fromNode).title),
                            this, [=] { update("links", link.id, {}); });
        }
        if (!index && !flow->lostLinks.isEmpty())
            menu->addAction(tr("清除 %1 条失效的跨任务触发").arg(flow->lostLinks.size()), this, [this, lost = flow->lostLinks] {
                auto next = m_workspace;
                auto links = next["links"].toObject();
                for (const auto &key : lost) links.remove(key);
                next["links"] = links;
                saveWorkspace(next);
            });
    }
    if (!index && s.floating())
        menu->addAction(tr("移除游离时间轴"), this, [=] { update("axes", path, {}); });
    if (action) {
        ElementRef ref{n.path, n.ordinal};
        auto owner = s.floating() ? s.owner : path;
        if (auto *e = EditService(m_index).element(ref); e && e->role == Role::Action)
            menu->addAction(tr("创建游离时间轴"), this, [this, ref, owner] { addAxis(ref, owner); });
    }
    // Orphaned anchors remain in the workspace until explicitly reassigned.
    if (index > 0 && (action || n.kind == K::Condition)) {
        auto groups = m_workspace.value("groups").toObject();
        QSet<QString> present;
        for (const auto &section : flow->sections)
            for (const auto &node : section.nodes) present << node.key;
        QMenu *repair = nullptr;
        auto submenu = [&] {
            if (!repair) repair = menu->addMenu(tr("重新关联未定位的布局"));
            return repair;
        };
        const auto anchor = n.kind == K::Trigger ? s.nodes.at(index-1).key : n.key;
        for (auto old : groups.keys()) {
            if (present.contains(old) || groups.contains(anchor)) continue;
            submenu()->addAction(tr("Group · %1").arg(groups.value(old).toString()),this,[this,old,anchor] {
                auto next = m_workspace;
                auto g = next["groups"].toObject();
                g.insert(anchor,g.take(old));
                next["groups"] = g;
                saveWorkspace(next);
            });
        }
        if (mission) {
            const auto locate = [flow](const QJsonObject &point) {
                for (const auto &section : flow->sections)
                    if (section.path == point.value("section").toString())
                        return section.find(point.value("node").toString()) >= 0;
                return false;
            };
            const auto joins = m_workspace.value("joins").toObject();
            for (const auto &source : joins.keys())
                if (action && source != path && !locate(joins.value(source).toObject()))
                    submenu()->addAction(tr("汇合点 · %1").arg(source), this, [=] {
                        update("joins", source, QJsonObject{{"section", path}, {"node", n.key}});
                    });
            const auto links = m_workspace.value("links").toObject();
            for (const auto &key : flow->lostLinks)
                for (const QString end : {"from", "to"}) {
                    auto link = links.value(key).toObject();
                    if (locate(link.value(end).toObject())) continue;
                    link[end] = QJsonObject{{"section", path}, {"node", n.key}};
                    submenu()->addAction((end == "from" ? tr("跨任务触发起点 · %1") : tr("跨任务触发终点 · %1")).arg(key.right(6)),
                                         this, [=] { update("links", key, link); });
                }
        }
        auto axes = m_workspace.value("axes").toObject();
        for (auto key : axes.keys()) {
            if (!action || std::any_of(flow->sections.cbegin(),flow->sections.cend(),
                [&](const auto &section){ return section.path == key; })) continue;
            auto a = axes.value(key).toObject();
            auto *e = EditService(m_index).element({n.path,n.ordinal});
            if (!e || e->role != Role::Action) continue;
            a["path"] = n.path;
            a["uuid"] = e->uuid;
            a["ordinal"] = n.ordinal;
            submenu()->addAction(tr("游离轴 · %1 · %2").arg(a["tag"].toString(),key.right(6)),this,
                [update,key,a,tag=e->tag]() mutable { a["tag"] = tag; update("axes",key,a); });
        }
    }
    if (n.group >= 0) {
        auto key = s.groupKeys.at(n.group);
        auto title = s.groupNames.at(n.group);
        auto anchor = n.kind == K::Trigger ? s.nodes.at(index - 1).key : n.key;
        if (anchor != key && (action || n.kind == K::Condition))
            menu->addAction(tr("从此处新建 Group…"), this, [=] {
                auto title = name(tr("分组触发链"), n.title);
                if (!title.isEmpty())
                    update("groups", anchor, title);
            });
        menu->addAction(tr("重命名 Group…"), this, [=] {
            auto text = name(tr("组名"), title);
            if (!text.isEmpty())
                update("groups", key, text);
        });
        if (m_workspace.value("groups").toObject().contains(key))
            menu->addAction(tr("恢复默认分组"), this, [=] { update("groups", key, {}); });
    }
    const auto shifts = m_workspace.value("shifts").toObject(), spots = m_workspace.value("spots").toObject();
    auto keyOf = [&](const FlowNode &node) { return shifts.contains(node.viewId) ? node.viewId : node.key; };
    const auto &anchor = n.kind == K::Trigger ? s.nodes.at(index - 1) : n;
    const auto own = keyOf(anchor);
    if (index && shifts.contains(own))
        menu->addAction(tr("恢复节点自动位置"), this, [=] { update("shifts", own, {}); });
    QStringList moved;
    for (int i = 1; i < s.nodes.size(); ++i)
        if (shifts.contains(keyOf(s.nodes.at(i)))) moved << keyOf(s.nodes.at(i));
    if (!index && (spots.contains(path) || !moved.isEmpty()))
        menu->addAction(tr("恢复时间轴自动布局"), this, [=, this] {
            auto next = m_workspace;
            auto nodes = shifts, places = spots;
            for (const auto &key : moved) nodes.remove(key);
            places.remove(path);
            next["shifts"] = nodes;
            next["spots"] = places;
            saveWorkspace(next);
        });
    menu->addSeparator();
}
}
