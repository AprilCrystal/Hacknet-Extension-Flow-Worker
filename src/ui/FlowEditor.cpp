#include "FlowEditor.h"
#include "EntryDialog.h"
#include "FileTabs.h"
#include "canvas/MapView.h"
#include "game/VanillaAdapter.h"
#include <QAction>
#include <QDir>
#include <QFileInfo>
#include <QInputDialog>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QStatusBar>

namespace hefw {
namespace {
QString number(double value) { return QString::number(value, 'g', 9); }
int firstChild(const GameResource &doc, int parent, const QString &tag)
{
    for (const auto &e : doc.elements)
        if (e.parent == parent && e.tag == tag) return e.ordinal;
    return -1;
}
}

FlowEditor::FlowEditor(FileTabs *tabs) : QObject(tabs), m_tabs(tabs)
{
    setObjectName("flowEditor");
    connect(m_tabs, &FileTabs::canvasEdit, this, &FlowEditor::run);
    connect(m_tabs, &FileTabs::nodeMenu, this, &FlowEditor::menuFor);
    connect(m_tabs, &FileTabs::rootChanged, this, [this] {
        m_waiting.clear();
        m_path.clear();
    });
    connect(m_tabs, &FileTabs::indexChanged, this, [this] {
        // 新条目已进入索引，选中它。
        if (!m_path.isEmpty() && m_tabs->current(m_path)) {
            const auto path = std::exchange(m_path, {});
            if (const auto doc = m_tabs->index().files.constFind(path); doc != m_tabs->index().files.cend())
                for (const auto &e : doc->elements)
                    if (e.begin >= m_from && e.begin < m_to) {
                        m_tabs->highlight({path, e.ordinal});
                        break;
                    }
        }
        resume();
    });
}

void FlowEditor::report(const QString &error)
{
    if (!error.isEmpty()) QMessageBox::warning(m_tabs, tr("无法编辑"), error);
}

void FlowEditor::announce(const QString &text)
{
    if (auto *bar = m_tabs->window()->findChild<QStatusBar *>()) bar->showMessage(text, 6000);
}

bool FlowEditor::submit(const Change &change, MapView *map)
{
    const auto error = change.error.isEmpty() ? m_tabs->applyChange(change) : change.error;
    if (!error.isEmpty()) {
        if (map) map->revert();
        report(error);
        return false;
    }
    if (!change.insertPath.isEmpty()) {
        m_path = change.insertPath;
        m_from = change.insertStart;
        m_to = change.insertEnd;
    }
    return true;
}

bool FlowEditor::fresh(const CanvasEdit &edit) const
{
    QStringList paths;
    for (const auto &ref : edit.items) paths << ref.path;
    if (!edit.parent.path.isEmpty()) paths << edit.parent.path;
    return std::all_of(paths.cbegin(), paths.cend(), [this](const QString &path) { return m_tabs->current(path); });
}

void FlowEditor::run(const CanvasEdit &edit, MapView *map)
{
    if (edit.kind == CanvasEdit::Source || edit.kind == CanvasEdit::Open || (m_waiting.isEmpty() && fresh(edit)))
        return perform(edit, map);
    // 上一次编辑还没有重新解析，序号可能已经变化。按标识记下，解析后继续。
    const EditService service(m_tabs->index());
    Waiting next{edit, map, {}, {}, {}};
    auto id = [&](ElementRef ref) {
        const auto *e = service.element(ref);
        return e ? e->uuid : QString();
    };
    bool known = true;
    for (const auto &ref : edit.items) {
        next.items << id(ref);
        known &= !next.items.last().isEmpty();
    }
    if (edit.parent.id >= 0) known &= !(next.parent = id(edit.parent)).isEmpty();
    if (edit.before >= 0) known &= !(next.before = id({edit.parent.path, edit.before})).isEmpty();
    if (!known) {
        if (map) map->revert();
        return announce(tr("源码正在重新解析，请稍后再试。"));
    }
    m_waiting.append(next);
}

void FlowEditor::resume()
{
    if (m_waiting.isEmpty()) return;
    const auto next = m_waiting.first();
    QHash<QString, ElementRef> refs;
    for (const auto &[path, doc] : m_tabs->index().files.asKeyValueRange())
        for (const auto &e : doc.elements)
            if (!e.uuid.isEmpty()) refs.insert(e.uuid, {path, e.ordinal});
    auto edit = next.edit;
    bool known = true;
    for (int i = 0; i < next.items.size(); ++i) {
        known &= refs.contains(next.items.at(i));
        edit.items[i] = refs.value(next.items.at(i));
    }
    if (!next.parent.isEmpty()) {
        known &= refs.contains(next.parent);
        edit.parent = refs.value(next.parent);
    }
    if (!next.before.isEmpty()) {
        known &= refs.contains(next.before);
        edit.before = refs.value(next.before).id;
    }
    // 编辑器又有了新的输入，等下一次解析。
    if (known && !fresh(edit)) return;
    m_waiting.removeFirst();
    if (known) perform(edit, next.map);
    else {
        if (next.map) next.map->revert();
        announce(tr("要编辑的条目已不存在。"));
    }
}

void FlowEditor::perform(const CanvasEdit &edit, MapView *map)
{
    if (!m_tabs->index().disk) return;
    switch (edit.kind) {
    case CanvasEdit::Add: return add(edit, map);
    case CanvasEdit::AddMenu: return addMenu(edit, map);
    case CanvasEdit::Edit: if (!edit.items.isEmpty()) this->edit(edit.items.first(), map); return;
    case CanvasEdit::Move: return move(edit, map);
    case CanvasEdit::Remove: return remove(edit, map);
    case CanvasEdit::Paste: return paste(edit, map);
    case CanvasEdit::Source: if (!edit.items.isEmpty()) m_tabs->locate(edit.items.first()); return;
    case CanvasEdit::Copy: case CanvasEdit::Cut: {
        const auto error = m_tabs->copyEntries(edit.items, edit.kind == CanvasEdit::Cut);
        if (!error.isEmpty()) report(error);
        else announce(tr("已复制 %1 个条目").arg(edit.items.size()));
        return;
    }
    case CanvasEdit::Duplicate: {
        const EditService service(m_tabs->index());
        const auto *last = edit.items.isEmpty() ? nullptr : service.element(edit.items.last());
        if (!last) return;
        const ElementRef parent{edit.items.last().path, last->parent};
        int before = -1;
        for (const auto &e : service.document(parent.path)->elements)
            if (e.parent == parent.id && e.ordinal > last->ordinal) { before = e.ordinal; break; }
        submit(service.transfer(edit.items, parent, before, true), map);
        return;
    }
    case CanvasEdit::Open: {
        const auto *e = edit.items.isEmpty() ? nullptr : EditService(m_tabs->index()).element(edit.items.first());
        if (e && !e->target.isEmpty()) m_tabs->openTarget(e->target);
        return;
    }
    }
}

void FlowEditor::script(ElementRef parent, ElementRef old, MapView *map)
{
    const auto index = m_tabs->index();
    const EditService service(index);
    auto choices = Content::entries("HackScript", index.disk->pathfinder);
    int row = 0;
    if (old.id >= 0) {
        choices.prepend(service.fragment(old).trimmed());
        choices.removeDuplicates();
    }
    bool ok;
    const auto text = QInputDialog::getItem(m_tabs, old.id >= 0 ? tr("编辑脚本指令") : tr("新建脚本指令"), tr("指令与参数"),
                                            choices, row, true, &ok).trimmed();
    if (!ok || text.isEmpty()) return;
    if (text.contains("$#%#$")) return report(tr("请填写单条脚本指令，不包含分隔符。"));
    if (!m_tabs->current(parent.path) || m_tabs->index().files.value(parent.path).source != index.files.value(parent.path).source)
        return report(tr("源码已变化，请重新操作。"));
    submit(old.id >= 0 ? service.field(old, {}, text) : service.transfer({}, parent, -1, true, text), map);
}

void FlowEditor::add(const CanvasEdit &edit, MapView *map)
{
    const auto index = m_tabs->index();
    const EditService service(index);
    const auto type = service.tableType(edit.parent);
    if (type.isEmpty()) return report(tr("此处不能新建条目，请在源码中编辑。"));
    if (type == "HackScript") return script(edit.parent, {}, map);
    QMap<QString, QString> presets;
    if (edit.delay > 0) {
        presets["Delay"] = number(edit.delay);
        presets["DelayHost"] = service.suggestHost(edit.parent);
    }
    EntryDialog dialog(index, edit.parent, type, m_tabs, presets);
    if (dialog.exec() != QDialog::Accepted) return;
    if (m_tabs->index().files.value(edit.parent.path).source != index.files.value(edit.parent.path).source || !m_tabs->current(edit.parent.path))
        return report(tr("源码已变化，请重新新建条目。"));
    Draft draft(index);
    if (!draft.apply(service.transfer({}, edit.parent, dialog.before(), true, dialog.xml()))) return report(draft.error);
    // 写了延迟却没有宿主的动作在游戏中会出错，补上。
    if (const auto made = draft.inserted(edit.parent); !made.isEmpty()) {
        const auto *e = draft.service().element(made.first());
        if (e && e->delay > 0 && e->attributes.value("DelayHost").isEmpty() && !setDelay(draft, made.first(), e->delay)) return;
    }
    submit(draft.total(), map);
}

void FlowEditor::edit(ElementRef ref, MapView *map)
{
    const auto index = m_tabs->index();
    const EditService service(index);
    const auto *e = service.element(ref);
    if (!e) return;
    const ElementRef parent{ref.path, e->parent};
    if (e->role == Role::Script) return script(parent, ref, map);
    const auto table = Definitions::scope(*service.document(ref.path), *e);
    EntryDialog dialog(index, parent, table, m_tabs, {}, ref);
    if (dialog.exec() != QDialog::Accepted) return;
    if (m_tabs->index().files.value(ref.path).source != index.files.value(ref.path).source || !m_tabs->current(ref.path))
        return report(tr("源码已变化，请重新编辑。"));
    const auto body = dialog.body();
    Draft draft(index);
    if (!draft.apply(service.rewrite(ref, dialog.attributes(), dialog.hasBody() ? &body : nullptr))) return report(draft.error);
    const auto *now = draft.service().element(ref);
    if (now && now->role == Role::Action && now->delay > 0 && now->attributes.value("DelayHost").isEmpty() && !setDelay(draft, ref, now->delay)) return;
    submit(draft.total(), map);
}

bool FlowEditor::setDelay(Draft &draft, ElementRef ref, double delay)
{
    const auto &index = draft.index();
    const auto service = draft.service();
    const auto *e = service.element(ref);
    if (!e) return false;
    auto attributes = e->attributes;
    const auto known = index.disk->definitions.get(Definitions::scope(*service.document(ref.path), *e), e->tag, e->attributes.value("type"));
    if (delay <= 0) {
        // 延迟为零等同于没有延迟，宿主也不再需要。
        attributes.remove("Delay");
        if (!known.required.contains("DelayHost")) attributes.remove("DelayHost");
        if (known.required.contains("Delay")) attributes["Delay"] = "0";
    } else {
        if (!known.attributes.contains("Delay") && !attributes.contains("Delay")) {
            report(tr("%1 不支持延迟。").arg(e->tag));
            return false;
        }
        attributes["Delay"] = number(delay);
        if (known.attributes.contains("DelayHost") && attributes.value("DelayHost").trimmed().isEmpty()) {
            auto host = service.suggestHost({ref.path, e->parent});
            if (host.isEmpty()) {
                QMessageBox box(QMessageBox::Question, tr("延迟宿主"),
                    tr("延迟动作需要一个带 IRC、DHS 或 FastActionHost 服务的节点来计时，项目中还没有这样的节点。要新建一个隐藏的宿主节点吗？"),
                    QMessageBox::Cancel, m_tabs);
                box.setObjectName("createHost");
                auto *yes = box.addButton(tr("新建宿主节点"), QMessageBox::AcceptRole);
                box.button(QMessageBox::Cancel)->setText(tr("取消"));
                box.exec();
                if (box.clickedButton() != yes) return false;
                host = "delayHost";
                Change make;
                auto path = QString("Nodes/DelayHost.xml");
                for (int i = 2; index.files.contains(path) || QFileInfo::exists(QDir(m_tabs->projectRoot()).filePath(path)); ++i)
                    path = QString("Nodes/DelayHost%1.xml").arg(i);
                make.created.insert(path, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<Computer id=\"delayHost\" name=\"Delay Host\" security=\"5\">\n"
                                          "    <portsForCrack val=\"100\" />\n    <FastActionHost />\n</Computer>\n");
                if (!draft.apply(make)) return false;
            }
            attributes["DelayHost"] = host;
        }
    }
    if (!draft.apply(draft.service().rewrite(ref, attributes))) {
        report(draft.error);
        return false;
    }
    return true;
}

void FlowEditor::move(const CanvasEdit &edit, MapView *map)
{
    const auto index = m_tabs->index();
    Draft draft(index);
    const auto service = draft.service();
    if (edit.items.isEmpty() || !service.element(edit.items.first())) return;
    auto items = edit.items;
    const bool stay = edit.parent.path == items.first().path && service.element(items.first())->parent == edit.parent.id && edit.before == -2;
    auto fail = [&](const QString &error) {
        if (map) map->revert();
        report(error);
    };
    if (!stay) {
        if (!draft.apply(service.transfer(items, edit.parent, edit.before == -2 ? -1 : edit.before, false))) return fail(draft.error);
        // 父元素的序号可能因为移走了前面的条目而改变，按插入位置重新找到它。
        const auto total = draft.total();
        const auto &doc = draft.index().files.value(total.insertPath);
        items.clear();
        for (const auto &e : doc.elements)
            if (e.begin >= total.insertStart && e.end <= total.insertEnd && (items.isEmpty() || e.parent == doc.elements.at(items.first().id).parent))
                items.append({total.insertPath, e.ordinal});
    }
    for (int i = 0; i < edit.delays.size() && i < items.size(); ++i) {
        const auto now = draft.service();
        const auto *e = now.element(items.at(i));
        if (!e || edit.delays.at(i) < 0 || qFuzzyCompare(qMax(0., e->delay) + 1, edit.delays.at(i) + 1)) continue;
        if (!setDelay(draft, items.at(i), edit.delays.at(i))) {
            if (map) map->revert();
            return;
        }
    }
    submit(draft.total(), map);
}

void FlowEditor::remove(const CanvasEdit &edit, MapView *map)
{
    const EditService service(m_tabs->index());
    // 条目可能来自不同的父元素，从后往前逐个删除。
    auto items = edit.items;
    std::sort(items.begin(), items.end(), [](const auto &a, const auto &b) { return a.path == b.path ? a.id > b.id : a.path < b.path; });
    Draft draft(m_tabs->index());
    int count = 0, inner = 0;
    for (const auto &ref : std::as_const(items)) {
        const auto *e = service.element(ref);
        if (!e || e->parent < 0) continue;
        const auto now = draft.service();
        if (e->role == Role::Condition || e->role == Role::Trigger)
            for (const auto &child : service.document(ref.path)->elements) inner += child.parent == ref.id;
        if (!draft.apply(now.transfer({ref}, {}, -1, false))) return report(draft.error);
        ++count;
    }
    if (inner && QMessageBox::question(m_tabs, tr("删除条件"), tr("删除此条件和其中的 %1 个动作？").arg(inner)) != QMessageBox::Yes) return;
    if (count && submit(draft.total(), map)) announce(tr("已删除 %1 个条目，按 Ctrl+Z 撤销").arg(count));
}

void FlowEditor::paste(const CanvasEdit &edit, MapView *map)
{
    auto &clip = m_tabs->clip;
    if (clip.copies.isEmpty()) return announce(tr("剪贴板中没有条目"));
    Draft draft(m_tabs->index());
    const auto service = draft.service();
    if (clip.type.isEmpty() || service.tableType(edit.parent) != clip.type) return report(tr("请选择类型相同的目标调用表。"));
    const bool cut = !clip.cut.isEmpty();
    if (cut && (!m_tabs->current(clip.cut.first().path) || service.document(clip.cut.first().path)->source != clip.source))
        return report(tr("剪切源已改变，请重新选择。"));
    if (!draft.apply(service.transfer(clip.cut, edit.parent, -1, !cut, cut ? QString() : clip.copies.join(clip.type == "HackScript" ? " $#%#$\n" : "\n"))))
        return report(draft.error);
    if (edit.delay >= 0) {
        const auto total = draft.total();
        const auto doc = draft.index().files.value(total.insertPath);
        QList<ElementRef> items;
        for (const auto &e : doc.elements)
            if (e.role == Role::Action && e.begin >= total.insertStart && e.end <= total.insertEnd) items.append({total.insertPath, e.ordinal});
        // 保持各条之间的间隔，最早的一条落在指定时刻。
        double first = -1;
        for (const auto &ref : std::as_const(items))
            if (const double delay = qMax(0., doc.elements.at(ref.id).delay); first < 0 || delay < first) first = delay;
        for (const auto &ref : std::as_const(items)) {
            const double delay = qMax(0., doc.elements.at(ref.id).delay) - first + edit.delay;
            if (delay > 0 && !setDelay(draft, ref, delay)) return;
        }
    }
    if (submit(draft.total(), map)) clip.cut.clear();
}

Change FlowEditor::insertChild(const GameIndex &index, ElementRef parent, const QString &tag, const QString &xml) const
{
    const EditService service(index);
    const auto table = service.tableType(parent);
    const int order = index.disk->definitions.get(table, tag).order;
    int before = -1;
    if (order)
        for (const auto &e : service.document(parent.path)->elements)
            if (e.parent == parent.id && index.disk->definitions.get(table, e.tag).order > order) { before = e.ordinal; break; }
    return service.transfer({}, parent, before, true, xml);
}

QString FlowEditor::createFile(const QString &type, const QString &folder, const QString &title, const QString &suggest, Change &change)
{
    const QDir root(m_tabs->projectRoot());
    auto taken = [&](const QString &path) {
        const auto &files = m_tabs->index().files;
        return change.created.contains(path) || QFileInfo::exists(root.filePath(path)) ||
            std::any_of(files.keyBegin(), files.keyEnd(), [&](const QString &p) { return p.compare(path, Qt::CaseInsensitive) == 0; });
    };
    auto name = suggest;
    for (int i = 2; taken(folder + "/" + name + ".xml"); ++i) name = suggest + QString::number(i);
    while (true) {
        bool ok;
        name = QInputDialog::getText(m_tabs, title, tr("文件名，保存在 %1 文件夹").arg(folder), QLineEdit::Normal, name, &ok).trimmed();
        if (!ok || name.isEmpty()) return {};
        if (name.endsWith(".xml", Qt::CaseInsensitive)) name.chop(4);
        static const QRegularExpression bad(R"([<>:"|?*\\]|^[/.]|[/. ]$|\.\.)");
        const auto path = folder + "/" + name + ".xml";
        if (name.contains(bad)) report(tr("文件名含有不能使用的字符。"));
        else if (taken(path)) report(tr("%1 已存在。").arg(path));
        else {
            change.created.insert(path, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n" + Content::templateText(type, QFileInfo(name).fileName()));
            return path;
        }
    }
}

void FlowEditor::addMenu(const CanvasEdit &edit, MapView *map)
{
    QMenu menu(m_tabs);
    menu.setObjectName("addMenu");
    auto *create = m_tabs->window()->findChild<QAction *>("createResource");
    const auto index = m_tabs->index();
    const EditService service(index);
    const auto *root = service.element(edit.parent);
    if (!root) {
        // 空白处没有所属条目，只能新建文件。
        if (create && create->isEnabled()) create->trigger();
        return;
    }
    const auto doc = *service.document(edit.parent.path);
    if (doc.kind == ResourceKind::Computer && m_tabs->manage && m_tabs->manage(edit.parent.path)) return;
    const auto parent = ElementRef{edit.parent.path, 0};
    // 新建文件并把路径写进 tag。已有该元素时改写正文，否则按顺序插入。
    auto link = [this, index, doc, parent, map](const QString &tag, const QString &type, const QString &folder, const QString &title,
                                                const QString &suggest, const QString &prefix, bool repeat) {
        Change file;
        const auto path = createFile(type, folder, title, suggest, file);
        if (path.isEmpty()) return;
        if (!m_tabs->current(parent.path) || m_tabs->index().files.value(parent.path).source != doc.source) return report(tr("源码已变化，请重新操作。"));
        Draft draft(index);
        const int old = repeat ? -1 : firstChild(doc, 0, tag);
        const auto change = old >= 0 ? draft.service().field({parent.path, old}, {}, prefix + path)
                                     : insertChild(index, parent, tag, "<" + tag + ">" + prefix + path + "</" + tag + ">");
        if (!draft.apply(change) || !draft.apply(file)) return report(draft.error);
        submit(draft.total(), map);
    };
    auto text = [&](const QString &tag) {
        const int at = firstChild(doc, 0, tag);
        const auto value = at < 0 ? QString() : doc.elements.at(at).text.trimmed();
        return value == "NONE" ? QString() : value;
    };
    // 已经指定了内容的位置不提供覆盖，避免误断开原有流程。
    auto offer = [&](const QString &label, const QString &tag, auto action) {
        const auto now = text(tag);
        auto *item = menu.addAction(now.isEmpty() ? label : label + "   " + tr("已设置 %1").arg(now.left(60)), this, action);
        item->setEnabled(now.isEmpty());
    };
    if (doc.kind == ResourceKind::Mission) {
        menu.addAction(tr("任务目标…"), this, [this, doc, parent, index, map] {
            const int goals = firstChild(doc, 0, "goals");
            if (goals >= 0) return add({CanvasEdit::Add, {}, {parent.path, goals}}, map);
            submit(insertChild(index, parent, "goals", QString("<goals>") + QChar(2) + "</goals>"), map);
        });
        menu.addSeparator();
        offer(tr("任务开始时执行的动作…"), "missionStart", [link] {
            link("missionStart", "ConditionalActions", "Actions", tr("新建条件动作文件"), "OnMissionStart", "loadConditionalActions:", false); });
        offer(tr("任务结束时执行的动作…"), "missionEnd", [link] {
            link("missionEnd", "ConditionalActions", "Actions", tr("新建条件动作文件"), "OnMissionEnd", "loadConditionalActions:", false); });
        menu.addSeparator();
        offer(tr("后续任务…"), "nextMission", [link] {
            link("nextMission", "Mission", "Missions", tr("新建后续任务"), "NextMission", {}, false); });
        menu.addAction(tr("分支任务…"), this, [this, index, doc, parent, map] {
            Change file;
            const auto path = createFile("Mission", "Missions", tr("新建分支任务"), "BranchMission", file);
            if (path.isEmpty()) return;
            if (!m_tabs->current(parent.path) || m_tabs->index().files.value(parent.path).source != doc.source) return report(tr("源码已变化，请重新操作。"));
            Draft draft(index);
            const int list = firstChild(doc, 0, "branchMissions");
            const auto entry = "<branch>" + path + "</branch>";
            const auto change = list >= 0 ? draft.service().transfer({}, {parent.path, list}, -1, true, entry)
                : insertChild(index, parent, "branchMissions", QString("<branchMissions>") + QChar(2) + "    " + entry + QChar(2) + "</branchMissions>");
            if (!draft.apply(change) || !draft.apply(file)) return report(draft.error);
            submit(draft.total(), map);
        });
    } else if (doc.kind == ResourceKind::Extension) {
        offer(tr("起始任务…"), "StartingMission", [link] {
            link("StartingMission", "Mission", "Missions", tr("新建起始任务"), "Start", {}, false); });
        offer(tr("起始动作…"), "StartingActions", [link] {
            link("StartingActions", "ConditionalActions", "Actions", tr("新建条件动作文件"), "Start", {}, false); });
        menu.addAction(tr("阵营…"), this, [link] { link("Faction", "Faction", "Factions", tr("新建阵营"), "Faction", {}, true); });
    } else if (!service.tableType(edit.parent).isEmpty()) {
        return add({CanvasEdit::Add, {}, edit.parent}, map);
    }
    menu.addSeparator();
    if (create) menu.addAction(create);
    menu.exec(edit.at.isNull() ? QCursor::pos() : edit.at);
}

void FlowEditor::menuFor(QMenu *menu, ElementRef ref)
{
    const auto index = m_tabs->index();
    const auto *e = EditService(index).element(ref);
    // 引用的文件还不存在时，可以直接按该路径创建。
    if (!e || e->reference.isEmpty() || !e->target.isEmpty() || e->reference.contains("..") || QDir::isAbsolutePath(e->reference)) return;
    static const QMap<ResourceKind, QString> types{{ResourceKind::Mission, "Mission"}, {ResourceKind::Actions, "ConditionalActions"},
        {ResourceKind::Faction, "Faction"}, {ResourceKind::HackScript, "HackScript"}};
    const auto type = types.value(e->expected);
    auto path = QString(e->reference).replace('\\', '/').trimmed();
    if (type.isEmpty() || QFileInfo(path).suffix().isEmpty() || QFileInfo::exists(QDir(m_tabs->projectRoot()).filePath(path))) return;
    menu->addAction(tr("创建缺少的文件 %1").arg(path), this, [this, type, path] {
        Change change;
        const auto text = Content::templateText(type, QFileInfo(path).completeBaseName());
        change.created.insert(path, type == "HackScript" ? text : "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n" + text);
        if (submit(change)) announce(tr("已创建 %1").arg(path));
    });
}
}
