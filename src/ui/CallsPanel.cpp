#include "CallsPanel.h"
#include "DeleteDialog.h"
#include "EntryDialog.h"
#include "FileTabs.h"
#include "Theme.h"

#include <QApplication>
#include <QClipboard>
#include <QDropEvent>
#include <QHeaderView>
#include <QFileInfo>
#include <QInputDialog>
#include <QMenu>
#include <QMessageBox>
#include <QStatusBar>
#include <QTableWidget>
#include <QTabWidget>
#include <QTimer>
#include <QXmlStreamReader>

namespace hefw {

CallsPanel::CallsPanel(FileTabs *tabs, QTabWidget *inspector, QTabWidget *output)
    : m_tabs(tabs), m_inspector(inspector), m_output(output), m_grid(new QTableWidget)
{
    setObjectName("calls");
    setColumnCount(3);
    setHeaderLabels({tr("调用表 / 条目"), tr("参数或目标"), tr("行")});
    setSelectionMode(ExtendedSelection);
    setDragDropMode(InternalMove);
    setDefaultDropAction(Qt::MoveAction);
    setDropIndicatorShown(true);
    setExpandsOnDoubleClick(false);
    setIndentation(15);
    setUniformRowHeights(true);
    header()->setStretchLastSection(false);
    header()->setSectionResizeMode(1, QHeaderView::Stretch);
    setColumnWidth(0, 255);
    setColumnWidth(2, 52);
    setSelectionBehavior(SelectRows);
    setContextMenuPolicy(Qt::CustomContextMenu);
    connect(this, &QWidget::customContextMenuRequested, this, [this](QPoint pos) {
        auto *item = itemAt(pos);
        if (!item)
            return;
        if (!item->isSelected())
            setCurrentItem(item);
        QMenu menu(this);
        const auto ref = refOf(item);
        emit m_tabs->nodeMenu(&menu, ref);
        if (auto *e = EditService(m_tabs->index()).element(ref); e && e->role == Role::Action)
            menu.addAction(tr("创建游离时间轴"), this, [this, ref] {
                m_tabs->showMap();
                m_tabs->addAxis(ref);
            });
        menu.addAction(tr("定位源码"), this, [this, ref] { m_tabs->locate(ref); });
        if (ref.id > 0) {
            menu.addSeparator();
            menu.addAction(tr("复制条目"), this, [this] { copyRows(false); });
            menu.addAction(tr("剪切条目"), this, [this] { copyRows(true); });
            menu.addAction(tr("删除条目"), this, &CallsPanel::removeRows);
        }
        menu.addAction(tr("粘贴条目"), this, [this, ref] { pasteRows(ref); })->setEnabled(!m_tabs->clip.copies.isEmpty());
        menu.exec(viewport()->mapToGlobal(pos));
    });
    connect(this, &QTreeWidget::itemActivated, this, [this](auto *item) { m_tabs->locate(refOf(item)); });
    connect(this, &QTreeWidget::currentItemChanged, this, [this](auto *item) {
        if (!item || m_refreshing)
            return;
        m_selected = refOf(item);
        fillProperties();
        if (m_inspector->currentIndex() != 2)
            m_inspector->setCurrentWidget(m_grid);
        m_tabs->highlight(m_selected);
        emit m_tabs->caretMoved(m_selected);
    });
    m_grid->setObjectName("properties");
    m_grid->setColumnCount(2);
    m_grid->setHorizontalHeaderLabels({tr("属性"), tr("值")});
    m_grid->verticalHeader()->hide();
    m_grid->horizontalHeader()->setStretchLastSection(true);
    m_grid->setColumnWidth(0, 108);
    m_grid->setShowGrid(false);
    m_grid->verticalHeader()->setDefaultSectionSize(28);
    m_grid->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_grid->horizontalHeader()->setHighlightSections(false);
    connect(m_grid, &QTableWidget::cellChanged, this, [this](int row, int column) {
        if (m_refreshing || column != 1)
            return;
        EditService service(m_tabs->index());
        auto *doc = service.document(m_selected.path);
        if (!doc || doc->source != m_selectedSource) {
            report(tr("源码已变更，请重新选择。"));
            return;
        }
        const auto key = m_grid->item(row, 0)->data(Qt::UserRole).toString();
        const auto text = m_grid->item(row, 1)->text();
        submit(service.field(m_selected, key, text));
    });
    m_grid->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_grid, &QWidget::customContextMenuRequested, this, [this](QPoint pos) {
        const auto row = m_grid->rowAt(pos.y());
        if (m_selected.id < 0)
            return;
        QMenu menu(this);
        if (auto *doc = EditService(m_tabs->index()).document(m_selected.path); !doc || doc->kind == ResourceKind::HackScript)
            return;
        menu.addAction(tr("添加属性…"), this, &CallsPanel::editAttribute);
        if (row >= 0) {
            const auto key = m_grid->item(row, 0)->data(Qt::UserRole).toString();
            if (!key.isEmpty())
                menu.addAction(tr("移除属性 %1").arg(key), this, [this, key] {
                    submit(EditService(m_tabs->index()).field(m_selected, key, {}, true));
                });
        }
        menu.exec(m_grid->viewport()->mapToGlobal(pos));
    });
    connect(m_tabs, &FileTabs::rootChanged, this, [this] {
        m_selectedUuid.clear();
        m_start = m_selected = {};
        m_tabs->clip = {};
        refresh();
    });
    connect(m_tabs, &FileTabs::indexChanged, this, &CallsPanel::refresh);
    connect(m_tabs, &FileTabs::elementPicked, this, [this](ElementRef ref) { selectElement(ref, true); });
    connect(m_tabs, &FileTabs::caretMoved, this, [this](ElementRef ref) { selectElement(ref, false); });
    connect(m_tabs, &FileTabs::nodeMenu, this, &CallsPanel::menuFor);
}

ElementRef CallsPanel::refOf(QTreeWidgetItem *item) const
{
    if (!item)
        return {};
    return {item->data(0, Qt::UserRole).toString(), item->data(0, Qt::UserRole + 1).toInt()};
}

void CallsPanel::refresh()
{
    QSet<QString> expanded;
    for (auto it = m_items.cbegin(); it != m_items.cend(); ++it)
        for (auto *item : it.value())
            if (item->isExpanded())
                expanded.insert(it.key() + "#" + QString::number(refOf(item).id));
    m_refreshing = true;
    setUpdatesEnabled(false);
    if (!m_selectedUuid.isEmpty()) m_selected = {};
    m_items.clear();
    clear();
    for (const auto &[path, doc] : m_tabs->index().files.asKeyValueRange()) {
        if (!doc.editable)
            continue;
        auto &items = m_items[path];
        for (const auto &e : doc.elements) {
            if (!e.uuid.isEmpty() && e.uuid == m_selectedUuid) m_selected = {path,e.ordinal};
            auto *parent = e.parent < 0 ? invisibleRootItem() : items.at(e.parent);
            QString summary = e.text.left(160).simplified();
            for (const auto &[k, v] : e.attributes.asKeyValueRange())
                summary += "  " + k + "=" + v.left(96);
            auto *item = new QTreeWidgetItem(parent, {e.parent < 0 ? path : e.tag, summary, QString::number(e.line)});
            item->setData(0, Qt::UserRole, path);
            item->setData(0, Qt::UserRole + 1, e.ordinal);
            item->setToolTip(0, path + ":" + QString::number(e.line));
            item->setToolTip(1, summary.toHtmlEscaped());
            if (e.parent < 0) {
                item->setFlags(item->flags() & ~Qt::ItemIsDragEnabled);
                item->setForeground(0, theme::kAccent);
            } else if (!e.target.isEmpty())
                item->setForeground(0, theme::kBlue);
            if (!e.plugin.isEmpty()) {
                item->setForeground(0, theme::kViolet);
                item->setToolTip(0, ("PF · " + e.plugin + "\n" + path).toHtmlEscaped());
            }
            if (expanded.contains(path + "#" + QString::number(e.ordinal)))
                item->setExpanded(true);
            items.append(item);
        }
    }
    setUpdatesEnabled(true);
    m_refreshing = false;
    selectElement(m_selected, false);
}

void CallsPanel::selectElement(ElementRef ref, bool reveal)
{
    m_selected = ref;
    auto *item = m_items.value(ref.path).value(ref.id);
    m_refreshing = true;
    if (item) {
        setCurrentItem(item);
        if (reveal || isVisible()) {
            for (auto *p = item->parent(); p; p = p->parent())
                p->setExpanded(true);
            scrollToItem(item);
        }
    }
    m_refreshing = false;
    fillProperties();
    if (reveal) {
        if (m_inspector->currentIndex() != 2)
            m_inspector->setCurrentWidget(m_grid);
        m_output->setCurrentWidget(this);
    }
}

void CallsPanel::fillProperties()
{
    m_refreshing = true;
    m_grid->setRowCount(0);
    EditService service(m_tabs->index());
    const auto *e = service.element(m_selected);
    if (e) m_selectedUuid = e->uuid;
    auto add = [&](QString name, QString value, QString key, bool editable) {
        int row = m_grid->rowCount();
        m_grid->insertRow(row);
        auto *field = new QTableWidgetItem(name);
        field->setData(Qt::UserRole, key);
        field->setFlags(field->flags() & ~Qt::ItemIsEditable);
        field->setForeground(theme::kMuted);
        auto *cell = new QTableWidgetItem(value);
        if (!editable)
            cell->setFlags(cell->flags() & ~Qt::ItemIsEditable);
        cell->setToolTip(value.toHtmlEscaped());
        m_grid->setItem(row, 0, field);
        m_grid->setItem(row, 1, cell);
    };
    if (e) {
        const auto *doc = service.document(m_selected.path);
        m_selectedSource = doc->source;
        add(tr("元素"), e->tag, {}, false);
        add(tr("文件"), m_selected.path, {}, false);
        if (!e->plugin.isEmpty())
            add(tr("PF 来源"), e->plugin, {}, false);
        const bool leaf = e->ordinal + 1 == doc->elements.size() ||
                          doc->elements.at(e->ordinal + 1).parent != e->ordinal;
        if (e->role == Role::Script) {
            add(tr("指令"), doc->source.mid(e->openEnd, e->closeBegin-e->openEnd), {}, true);
            add(tr("步长（秒）"), QString::number(e->delay), {}, false);
        } else if (leaf && (service.tableType(m_selected).isEmpty() || e->tag == "PFPorts" || !e->contentField.isEmpty()))
            add(e->contentField.isEmpty() ? tr("内容") : tr("正文 · %1").arg(e->contentField), e->text, {}, true);
        for (auto [field,target] : e->links.asKeyValueRange())
            add("→ " + field, target, {}, false);
        for (auto [key, value] : e->attributes.asKeyValueRange())
            add(key, value, key, true);
        for (const auto &key : e->customFields)
            if (!e->attributes.contains(key))
                add(key, {}, key, true);
    } else {
        add(tr("提示"), tr("请选择节点或条目"), {}, false);
    }
    m_refreshing = false;
}

void CallsPanel::report(const QString &error)
{
    if (!error.isEmpty())
        QMessageBox::warning(this, tr("无法编辑"), error);
}

void CallsPanel::submit(const Change &change)
{
    const auto error = m_tabs->applyChange(change);
    if (!error.isEmpty()) {
        report(error);
        QTimer::singleShot(0, this, &CallsPanel::fillProperties);
    }
}

ElementRef CallsPanel::container(ElementRef ref) const
{
    EditService svc(m_tabs->index());
    if (!svc.tableType(ref).isEmpty())
        return ref;
    if (auto *e = svc.element(ref))
        return {ref.path, e->parent};
    return {};
}

void CallsPanel::menuFor(QMenu *menu, ElementRef ref)
{
    EditService svc(m_tabs->index());
    if (!svc.element(ref))
        return;
    auto parent = container(ref);
    const auto kind = svc.document(ref.path)->kind;
    if (kind == ResourceKind::Computer || kind == ResourceKind::Faction || kind == ResourceKind::HackScript || kind == ResourceKind::Actions)
        menu->addAction(tr("打开资源视图"), this, [this, ref] { m_tabs->openTimeline(ref.path); });
    if (m_tabs->manage && (kind == ResourceKind::Computer || kind == ResourceKind::Faction || kind == ResourceKind::Mission ||
                           kind == ResourceKind::Person || kind == ResourceKind::Extension))
        menu->addAction(tr("在管理器中打开"), this, [this, ref] { m_tabs->manage(ref.path); });
    auto links = svc.element(ref)->links;
    if (!svc.element(ref)->target.isEmpty()) links[tr("引用")] = svc.element(ref)->target;
    for (auto [field, path] : links.asKeyValueRange())
        menu->addAction(field + " → " + path, this, [this, target = path] { m_tabs->locate({target,0}); });
    menu->addAction(tr("查看调用表和属性"), this, [this, ref] { selectElement(ref, true); });
    if (kind != ResourceKind::HackScript)
        menu->addAction(svc.element(ref)->note.isEmpty() ? tr("添加注释…") : tr("编辑注释…"), this, [this, ref] {
            EditService service(m_tabs->index());
            if (!service.element(ref)) return;
            const auto source = service.document(ref.path)->source;
            const int start = commentStart(source, service.element(ref)->begin);
            // 相邻的多条注释合并显示，确认后写回一条。
            static const QRegularExpression marks("<!--\\s*|\\s*-->\\s*");
            auto old = source.mid(start, service.element(ref)->begin - start).replace(QRegularExpression("-->\\s*<!--"), "\n")
                .remove(marks).remove('\r');
            bool ok;
            const auto text = QInputDialog::getMultiLineText(this, tr("注释"), tr("写入 XML，紧贴此条目。清空即删除。"), old, &ok);
            if (!ok || text.trimmed() == old.trimmed()) return;
            EditService current(m_tabs->index());
            if (!current.document(ref.path) || current.document(ref.path)->source != source)
                return report(tr("源码已变化，请重新编辑注释。"));
            submit(current.comment(ref, text));
        });
    if (!svc.tableType(parent).isEmpty())
        menu->addAction(tr("新建条目…"), this, [this, parent] { addRow(parent); });
    const auto &disk = m_tabs->index().disk;
    const auto table = svc.tableType(parent);
    if (disk && disk->pathfinder && !table.isEmpty()) {
        QMenu *mods = nullptr;
        QMap<QString, QMenu *> groups;
        for (const auto &entry : disk->mods.entries) {
            const bool exe = table == "Computer" && entry.table == "executable";
            if ((!exe && entry.table != table) || disk->mods.find(entry.table, entry.name) != &entry)
                continue;
            if (!mods)
                mods = menu->addMenu(tr("按 Mod 新建"));
            if (!groups.contains(entry.dll))
                groups[entry.dll] = mods->addMenu(QFileInfo(entry.dll).completeBaseName());
            auto *item = groups[entry.dll]->addAction(entry.name, this, [this, parent, entry, exe] {
                auto xml = exe ? "<file path=\"bin\" name=\"Program.exe\">" + entry.name.toHtmlEscaped() + "</file>"
                               : "<" + entry.initial() + "></" + entry.tag + ">";
                submit(EditService(m_tabs->index()).transfer({}, parent, -1, true, xml));
            });
            item->setToolTip(entry.kind + " · " + entry.type + "\n" + entry.fields.join(", "));
            groups[entry.dll]->setToolTipsVisible(true);
        }
    }
    menu->addAction(tr("新建连接"), this, [this, ref] {
        m_start = ref;
        m_startSource = m_tabs->index().files.value(ref.path).source;
        m_output->setCurrentWidget(this);
        if (auto *bar = window()->findChild<QStatusBar *>())
            bar->showMessage(tr("起点 %1，右键目标节点或调用表条目，选择「确认连接」").arg(ref.path));
    });
    if (m_start.id >= 0) {
        const auto confirm = [this, ref](const QString &key) {
            EditService service(m_tabs->index());
            const auto *source = service.document(m_start.path);
            if (!source || source->source != m_startSource) {
                m_start = {};
                report(tr("连接起点已变化，请重新发起连接。"));
                return;
            }
            const auto error = m_tabs->applyChange(service.connectTo(m_start, ref.path, key));
            if (error.isEmpty())
                m_start = {};
            report(error);
        };
        const auto *from = svc.document(m_start.path);
        const auto fields = from && from->source == m_startSource ? svc.connectFields(m_start, ref.path) : QStringList();
        if (fields.size() > 1) {
            auto *choices = menu->addMenu(tr("确认连接到属性"));
            for (const auto &key : fields) {
                const auto now = svc.element(m_start)->attributes.value(key);
                choices->addAction(now.isEmpty() ? key : tr("%1，替换 %2").arg(key, now), this, [confirm, key] { confirm(key); });
            }
        } else {
            menu->addAction(tr("确认连接"), this, [confirm, key = fields.value(0)] { confirm(key); });
        }
        menu->addAction(tr("取消连接"), this, [this] { m_start = {}; });
    }
    auto *e = svc.element(ref);
    if (e->role == Role::Next || e->tag == "StartingActions" || e->tag == "StartingMission")
        menu->addAction(tr("解除连接"), this, [this, ref] {
            submit(EditService(m_tabs->index()).field(ref, {}, "NONE"));
        });
    const auto erase = [this, ref](const QString &target) {
        if (DeleteDialog(m_tabs, target, ref, this).choose() != DeleteDialog::Detach) return;
        const EditService service(m_tabs->index());
        for (auto item : service.removals(target))
            if (item.ref == ref) submit(service.detach({item}));
    };
    const bool call = (e->role == Role::Branch || e->role == Role::Action) && !e->reference.isEmpty();
    const auto target = e->target;
    if (!call && !target.isEmpty() && e->parent >= 0 && !FileTabs::isFixed(target))
        menu->addAction(tr("删除目标文件…"), this, [erase, target] { erase(target); });
    if (e->parent < 0 && !FileTabs::isFixed(ref.path))
        menu->addAction(tr("删除此文件…"), this, [this, path = ref.path] { DeleteDialog(m_tabs, path, {}, this).choose(); });
    if (call)
        menu->addAction(tr("移除此调用…"), this, [this, ref, erase, target] {
            if (!target.isEmpty() && !FileTabs::isFixed(target)) erase(target);
            else if (QMessageBox::question(this, tr("移除此调用"),
                    tr("移除此条目及关联注释，保留目标文件和其他引用？")) == QMessageBox::Yes)
                submit(EditService(m_tabs->index()).transfer({ref}, {}, -1, false));
        });
    menu->addSeparator();
}

void CallsPanel::editAttribute()
{
    bool ok;
    EditService service(m_tabs->index());
    const auto *e = service.element(m_selected);
    auto disk = m_tabs->index().disk;
    if (!e || !disk) return;
    auto table = Definitions::scope(*service.document(m_selected.path),*e);
    auto keys = disk->definitions.get(table,e->tag,e->attributes.value("type")).attributes.keys();
    for (const auto &key : e->attributes.keys()) keys.removeAll(key);
    auto key = QInputDialog::getItem(this, tr("添加属性"), tr("属性名"), keys, 0, true, &ok);
    if (!ok || key.trimmed().isEmpty())
        return;
    auto value = QInputDialog::getText(this, tr("添加属性"), tr("属性值"), QLineEdit::Normal, {}, &ok);
    if (ok)
        submit(EditService(m_tabs->index()).field(m_selected, key.trimmed(), value));
}

void CallsPanel::addRow(ElementRef parent)
{
    const auto type = EditService(m_tabs->index()).tableType(parent);
    bool ok;
    const auto &disk = m_tabs->index().disk;
    if (!disk) return;
    if (type == "HackScript") {
        const auto cmd = QInputDialog::getItem(this, tr("新建脚本指令"), tr("指令与参数"), Content::entries(type,disk->pathfinder), 0, true, &ok).trimmed();
        if (ok && !cmd.isEmpty() && !cmd.contains("$#%#$"))
            submit(EditService(m_tabs->index()).transfer({},parent,-1,true,cmd));
        return;
    }
    // 对话框打开期间索引可能更新，使用一份固定的副本。
    const auto index = m_tabs->index();
    const auto source = index.files.value(parent.path).source;
    EntryDialog dialog(index, parent, type, this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    EditService service(m_tabs->index());
    if (!service.document(parent.path) || service.document(parent.path)->source != source)
        return report(tr("源码已变化，请重新新建条目。"));
    submit(service.transfer({}, parent, dialog.before(), true, dialog.xml()));
}

QList<ElementRef> CallsPanel::selection() const
{
    QList<ElementRef> rows;
    for (auto *item : selectedItems())
        rows.append(refOf(item));
    std::sort(rows.begin(), rows.end(), [](const auto &a, const auto &b) { return a.id < b.id; });
    return rows;
}

void CallsPanel::copyRows(bool cut)
{
    auto rows = selection();
    if (rows.isEmpty())
        return;
    report(m_tabs->copyEntries(rows, cut));
}

void CallsPanel::pasteRows(ElementRef ref)
{
    auto &clip = m_tabs->clip;
    if (clip.copies.isEmpty())
        return;
    EditService svc(m_tabs->index());
    auto parent = container(ref);
    if (svc.tableType(parent) != clip.type || clip.type.isEmpty()) {
        report(tr("请选择类型相同的目标调用表。"));
        return;
    }
    if (!clip.cut.isEmpty() && (!svc.document(clip.cut.first().path) ||
        svc.document(clip.cut.first().path)->source != clip.source)) {
        report(tr("剪切源已改变，请重新选择。"));
        return;
    }
    const auto error = m_tabs->applyChange(svc.transfer(clip.cut, parent, -1, clip.cut.isEmpty(),
                                            clip.cut.isEmpty() ? clip.copies.join(clip.type == "HackScript" ? " $#%#$\n" : "\n") : QString()));
    if (error.isEmpty())
        clip.cut.clear();
    report(error);
}

void CallsPanel::removeRows()
{
    auto rows = selection();
    if (!rows.isEmpty() && QMessageBox::question(this, tr("删除条目"),
        tr("从源文件中移除 %1 个条目及关联注释？不会删除引用的文件。").arg(rows.size())) == QMessageBox::Yes)
        submit(EditService(m_tabs->index()).transfer(rows, {}, -1, false));
}

void CallsPanel::keyPressEvent(QKeyEvent *event)
{
    if (event->matches(QKeySequence::Copy))
        copyRows(false);
    else if (event->matches(QKeySequence::Cut))
        copyRows(true);
    else if (event->matches(QKeySequence::Paste))
        pasteRows(refOf(currentItem()));
    else if (event->key() == Qt::Key_Delete)
        removeRows();
    else
        QTreeWidget::keyPressEvent(event);
}

void CallsPanel::dropEvent(QDropEvent *event)
{
    auto *target = itemAt(event->position().toPoint());
    if (event->source() != this || !target)
        return;
    auto ref = refOf(target);
    EditService svc(m_tabs->index());
    auto parent = container(ref);
    int before = -1;
    if (dropIndicatorPosition() != OnItem || ref != parent) {
        parent = {ref.path, svc.element(ref)->parent};
        before = ref.id;
        if (dropIndicatorPosition() == BelowItem && target->parent()) {
            auto *p = target->parent();
            before = refOf(p->child(p->indexOfChild(target) + 1)).id;
        }
    }
    event->ignore();
    submit(svc.transfer(selection(), parent, before, false));
}
}
