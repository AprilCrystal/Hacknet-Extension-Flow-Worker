#include "ManagerPage.h"
#include "DeleteDialog.h"
#include "FieldEdit.h"
#include "FileTabs.h"
#include "FlowEditor.h"
#include "Theme.h"
#include <QApplication>
#include <QCryptographicHash>
#include <QFileInfo>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QScrollArea>
#include <QScrollBar>
#include <QSplitter>
#include <QTabBar>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

namespace hefw {
namespace {
const QList<ResourceKind> kKinds{ResourceKind::Computer, ResourceKind::Mission, ResourceKind::Faction, ResourceKind::Person, ResourceKind::Extension};

QToolButton *tool(const QString &text, const QString &tip, const char *id = nullptr)
{
    auto *button = new QToolButton;
    button->setText(text);
    button->setToolTip(tip);
    button->setAccessibleName(tip);
    button->setToolButtonStyle(Qt::ToolButtonTextOnly);
    if (id) button->setObjectName(id);
    return button;
}

// 常用属性排在前面，其余按名称。
QStringList ordered(QStringList names)
{
    static const QStringList first{"id", "name", "Name", "path", "username", "password", "type", "title", "target", "Target", "TargetComp", "uni"};
    std::sort(names.begin(), names.end(), [](const QString &a, const QString &b) {
        const int x = first.indexOf(a), y = first.indexOf(b);
        if ((x < 0) != (y < 0)) return x >= 0;
        return x >= 0 ? x < y : a.compare(b, Qt::CaseInsensitive) < 0;
    });
    names.removeDuplicates();
    return names;
}

QString summary(const GameElement &e)
{
    QStringList parts;
    for (const auto &key : ordered(e.attributes.keys()))
        if (!e.attributes.value(key).isEmpty()) parts << e.attributes.value(key);
    if (!e.text.trimmed().isEmpty()) parts << e.text.left(120).simplified();
    return parts.join("   ").left(220);
}
}

ManagerPage::ManagerPage(FileTabs *tabs, FlowEditor *editor) : m_tabs(tabs), m_editor(editor)
{
    setObjectName("managerPage");
    setAttribute(Qt::WA_StyledBackground);
    theme::style(this, "#managerPage{background:@panel}#managerSide{border-right:1px solid @line}"
                       "#card{background:@raised;border:1px solid @line;border-radius:6px}#card #card{background:@panel}"
                       "#sectionTitle{color:@text}#managerForm{background:@panel}");
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    m_kinds = new QTabBar;
    m_kinds->setObjectName("managerKinds");
    m_kinds->setDrawBase(false);
    m_kinds->setExpanding(false);
    for (const auto &name : {tr("节点"), tr("任务"), tr("阵营"), tr("人物"), tr("扩展信息")}) m_kinds->addTab(name);
    layout->addWidget(m_kinds);
    auto *split = new QSplitter;
    layout->addWidget(split, 1);
    m_side = new QWidget;
    m_side->setObjectName("managerSide");
    auto *side = new QVBoxLayout(m_side);
    side->setContentsMargins(10, 8, 10, 8);
    side->setSpacing(6);
    m_search = new QLineEdit;
    m_search->setObjectName("managerSearch");
    m_search->setPlaceholderText(tr("搜索 ID、名称或文件"));
    m_search->setClearButtonEnabled(true);
    side->addWidget(m_search);
    m_list = new QListWidget;
    m_list->setObjectName("managerList");
    m_list->setAccessibleName(tr("资源列表"));
    side->addWidget(m_list, 1);
    auto *row = new QHBoxLayout;
    row->setSpacing(4);
    auto *add = tool(tr("新建"), tr("新建资源文件"), "managerNew");
    m_copy = tool(tr("副本"), tr("以此为模板创建副本"), "managerCopy");
    m_delete = tool(tr("删除"), tr("删除此文件并处理引用"), "managerDelete");
    for (auto *button : {add, m_copy, m_delete}) {
        button->setProperty("boxed", true);
        row->addWidget(button);
    }
    row->addStretch();
    side->addLayout(row);
    split->addWidget(m_side);
    m_area = new QScrollArea;
    m_area->setWidgetResizable(true);
    m_area->setFrameShape(QFrame::NoFrame);
    m_area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    split->addWidget(m_area);
    split->setStretchFactor(1, 1);
    split->setSizes({250, 700});
    split->setChildrenCollapsible(false);
    m_area->viewport()->installEventFilter(this);
    theme::style(m_list, "QListWidget::item{padding:5px 8px;border-radius:4px}");
    connect(m_kinds, &QTabBar::currentChanged, this, [this] {
        if (m_filling) return;
        flush();
        m_path.clear();
        fillList();
        build();
    });
    connect(m_search, &QLineEdit::textChanged, this, &ManagerPage::fillList);
    connect(m_list, &QListWidget::currentItemChanged, this, [this](QListWidgetItem *item) {
        if (m_filling || !item) return;
        flush();
        m_path = item->data(Qt::UserRole).toString();
        build();
        emit m_tabs->elementPicked({m_path, 0});
    });
    connect(add, &QToolButton::clicked, this, &ManagerPage::create);
    connect(m_copy, &QToolButton::clicked, this, &ManagerPage::duplicate);
    connect(m_delete, &QToolButton::clicked, this, &ManagerPage::erase);
    connect(m_tabs, &FileTabs::indexChanged, this, &ManagerPage::refresh);
    connect(m_tabs, &FileTabs::flushRequested, this, &ManagerPage::flush);
    fillList();
    build();
}

int ManagerPage::columns() const { return m_area->viewport()->width() < 620 ? 1 : 2; }

bool ManagerPage::eventFilter(QObject *object, QEvent *event)
{
    // 宽度不足时改为单列。等布局稳定后再重建，避免在缩放过程中反复执行。
    if (object == m_area->viewport() && event->type() == QEvent::Resize && columns() != m_columns)
        QTimer::singleShot(0, this, [this] {
            if (columns() == m_columns) return;
            flush();
            build();
        });
    return QWidget::eventFilter(object, event);
}

ResourceKind ManagerPage::kind() const { return kKinds.value(m_kinds->currentIndex()); }

void ManagerPage::setKind(ResourceKind kind)
{
    if (const int i = kKinds.indexOf(kind); i >= 0) m_kinds->setCurrentIndex(i);
}

bool ManagerPage::open(const QString &path)
{
    const auto &files = m_tabs->index().files;
    const auto found = files.constFind(path);
    if (found == files.cend()) {
        // 文件刚创建，等索引完成后再打开。
        m_wanted = path;
        return true;
    }
    if (!kKinds.contains(found->kind)) return false;
    flush();
    m_wanted.clear();
    m_filling = true;
    setKind(found->kind);
    m_search->clear();
    m_filling = false;
    m_path = path;
    fillList();
    build();
    return true;
}

const GameResource *ManagerPage::doc() const
{
    const auto &files = m_tabs->index().files;
    const auto found = files.constFind(m_path);
    return found == files.cend() || found->elements.isEmpty() || found->malformed ? nullptr : &found.value();
}

int ManagerPage::find(const GameResource &doc, const QString &uuid) const
{
    for (const auto &e : doc.elements)
        if (e.uuid == uuid) return e.ordinal;
    return -1;
}

int ManagerPage::resolve(const GameResource &doc, const QString &path) const
{
    int at = 0;
    for (const auto &tag : path.split('/', Qt::SkipEmptyParts)) {
        int next = -1;
        for (const auto &e : doc.elements)
            if (e.parent == at && e.tag == tag) { next = e.ordinal; break; }
        if (next < 0) return -1;
        at = next;
    }
    return at;
}

void ManagerPage::fillList()
{
    m_filling = true;
    m_list->clear();
    const auto wanted = kind();
    const auto words = m_search->text().trimmed();
    int total = 0;
    for (const auto &[path, doc] : m_tabs->index().files.asKeyValueRange()) {
        if (doc.kind != wanted || doc.elements.isEmpty()) continue;
        ++total;
        const auto &root = doc.elements.first().attributes;
        QString title = root.value("name"), id = root.value("id");
        if (wanted == ResourceKind::Person) title = (root.value("firstName") + " " + root.value("lastName")).trimmed();
        if (wanted == ResourceKind::Mission)
            for (const auto &e : doc.elements) if (e.tag == "subject") { title = e.text.trimmed(); break; }
        if (title.isEmpty()) title = id.isEmpty() ? QFileInfo(path).completeBaseName() : id;
        const auto line = title.left(60) + "\n" + (id.isEmpty() || wanted == ResourceKind::Mission ? path : id + "  ·  " + QFileInfo(path).fileName());
        if (!words.isEmpty() && !line.contains(words, Qt::CaseInsensitive) && !path.contains(words, Qt::CaseInsensitive)) continue;
        auto *item = new QListWidgetItem(line, m_list);
        item->setData(Qt::UserRole, path);
        item->setToolTip(path);
        if (doc.malformed) item->setForeground(theme::kRed);
        if (path == m_path) m_list->setCurrentItem(item);
    }
    if (m_path.isEmpty() && m_list->count()) {
        m_list->setCurrentRow(0);
        m_path = m_list->item(0)->data(Qt::UserRole).toString();
    }
    m_side->setVisible(wanted != ResourceKind::Extension);
    if (auto *item = m_list->currentItem()) m_list->scrollToItem(item);
    m_filling = false;
}

// 只包含决定表单结构的内容。取值变化时沿用现有控件。
QByteArray ManagerPage::signature(const GameResource &doc) const
{
    QCryptographicHash hash(QCryptographicHash::Sha1);
    hash.addData(m_path.toUtf8());
    for (const auto &e : doc.elements) {
        hash.addData((e.tag + "|" + e.uuid + "|" + QString::number(e.parent) + "|" + e.attributes.keys().join(',') + "|" +
                      (e.tag == "goal" || e.tag == "admin" ? e.attributes.value("type") : QString()) + "\n").toUtf8());
    }
    return hash.result();
}

void ManagerPage::refresh()
{
    if (!m_wanted.isEmpty() && m_tabs->index().files.contains(m_wanted)) {
        const auto path = std::exchange(m_wanted, {});
        open(path);
        return;
    }
    if (!m_path.isEmpty() && !m_tabs->index().files.contains(m_path)) m_path.clear();
    fillList();
    const auto *now = doc();
    // 先执行等待中的修改，界面等它们全部写入后再更新。
    if (!m_waiting.isEmpty() && m_tabs->current(m_path)) {
        const auto next = m_waiting.takeFirst();
        if (const auto change = next(); change.error.isEmpty() && change.replacements.isEmpty() && change.created.isEmpty()) QTimer::singleShot(0, this, &ManagerPage::refresh);
        else m_editor->submit(change);
        return;
    }
    if (!now || signature(*now) != m_signature) return build();
    for (auto *f : std::as_const(m_fields)) f->refresh();
}

void ManagerPage::flush()
{
    for (auto *f : std::as_const(m_fields)) f->commit();
}

void ManagerPage::edit(std::function<Change()> action)
{
    if (m_waiting.isEmpty() && m_tabs->current(m_path)) {
        const auto change = action();
        if (!change.replacements.isEmpty() || !change.error.isEmpty() || !change.created.isEmpty()) m_editor->submit(change);
        return;
    }
    m_waiting.append(std::move(action));
}

QList<ManagerPage::Section> ManagerPage::sections(const GameResource &doc) const
{
    using S = Section;
    const auto rootTag = doc.elements.first().tag;
    const auto root = [&](const QString &title) {
        S section{title};
        const auto d = m_tabs->index().disk->definitions.get("root", rootTag);
        for (const auto &key : ordered(d.attributes.keys() + doc.elements.first().attributes.keys()))
            if (!key.startsWith("xmlns")) section.fields.append(Slot{key, {}, key, d.attributes.value(key), {}});
        return section;
    };
    auto caption = [](S &section, const QMap<QString, QString> &names, const QMap<QString, QString> &hints = {}) {
        for (auto &slot : section.fields) {
            if (hints.contains(slot.attribute)) slot.hint = hints.value(slot.attribute);
            if (names.contains(slot.attribute)) slot.label = names.value(slot.attribute);
        }
    };
    QList<S> out;
    switch (doc.kind) {
    case ResourceKind::Computer: {
        auto base = root(tr("基本"));
        caption(base, {{"name", tr("名称")}, {"ip", tr("IP 地址")}, {"security", tr("安全等级")}, {"type", tr("类型")}, {"icon", tr("图标")}, {"allowsDefaultBootModule", tr("默认界面")}},
                {{"ip", tr("留空则随机生成")}, {"security", "0"}});
        out << base;
        S guard{tr("端口与防护")};
        guard.fields = {{tr("开放端口"), "ports", {}, "ports", tr("没有开放端口")},
                        {tr("破解所需端口数"), "portsForCrack", "val", "number", {}},
                        {tr("管理员密码"), "adminPass", "pass", "text", tr("随机生成")},
                        {tr("追踪时间（秒）"), "trace", "time", "number", tr("不追踪")},
                        {tr("代理时间"), "proxy", "time", "number", tr("没有代理")},
                        {tr("防火墙等级"), "firewall", "level", "number", tr("没有防火墙")},
                        {tr("防火墙答案"), "firewall", "solution", "text", tr("随机生成")},
                        {tr("防火墙额外时间"), "firewall", "additionalTime", "number", {}},
                        {tr("管理员类型"), "admin", "type", "admins", tr("没有管理员")},
                        {tr("管理员重设密码"), "admin", "resetPassword", "bool", {}},
                        {tr("管理员为超级用户"), "admin", "isSuper", "bool", {}},
                        {tr("端口映射"), "portRemap", {}, "text", tr("例如 22=1234")}};
        guard.cards = true;
        guard.tags = {"PFPorts"};
        out << guard;
        S place{tr("位置与连接"), tr("在目标节点周围均匀摆放，留空则随机放置。")};
        place.fields = {{tr("靠近节点"), "positionNear", "target", "computer", tr("随机位置")},
                        {tr("第几个位置"), "positionNear", "position", "number", "0"},
                        {tr("一圈的位置数"), "positionNear", "total", "number", "3"},
                        {tr("额外距离"), "positionNear", "extraDistance", "number", "0"},
                        {tr("强制使用此位置"), "positionNear", "force", "bool", {}}};
        place.cards = true;
        place.tags = {"dlink", "link"};
        place.add = tr("+ 连接");
        out << place;
        out << S{tr("账户"), {}, {}, {}, {"account"}, true, tr("+ 账户")};
        out << S{tr("文件"), {}, {}, {}, {"file", "encryptedFile", "customthemefile", "memoryDumpFile", "Memory"}, true, tr("+ 文件")};
        out << S{tr("服务"), tr("延迟动作的宿主需要 IRCDaemon、DHSDaemon 或 FastActionHost 之一。"), {}, {}, {}, true, tr("+ 服务")};
        break;
    }
    case ResourceKind::Mission: {
        auto base = root(tr("基本"));
        caption(base, {{"activeCheck", tr("自动检查完成")}, {"shouldIgnoreSenderVerification", tr("忽略回信对象")}});
        out << base;
        S mail{tr("邮件")};
        mail.fields = {{tr("发件人"), "email/sender", {}, "text", {}}, {tr("主题"), "email/subject", {}, "text", {}}, {tr("正文"), "email/body", {}, "body", {}}};
        out << mail;
        out << S{tr("邮件附件"), {}, {}, "email/attachments", {}, true, tr("+ 附件")};
        out << S{tr("目标"), tr("没有目标的任务回信即可完成。"), {}, "goals", {}, true, tr("+ 目标")};
        S flow{tr("流程")};
        flow.fields = {{tr("开始时执行"), "missionStart", {}, "function", {}}, {tr("开始参数"), "missionStart", "val", "number", "1"},
                       {tr("完成时执行"), "missionEnd", {}, "function", {}}, {tr("完成参数"), "missionEnd", "val", "number", "1"},
                       {tr("后续任务"), "nextMission", {}, "mission", tr("没有后续任务")}};
        out << flow;
        out << S{tr("分支任务"), tr("与后续任务同时检查，先完成的生效。"), {}, "branchMissions", {}, true, tr("+ 分支")};
        S board{tr("公告"), tr("任务出现在 DHS、任务中心或公告板时显示。")};
        board.fields = {{tr("标题"), "posting", "title", "text", {}}, {tr("委托人"), "posting", "client", "text", {}}, {tr("目标"), "posting", "target", "text", {}},
                        {tr("所需标记"), "posting", "reqs", "flags", {}}, {tr("所需等级"), "posting", "requiredRank", "number", "0"},
                        {tr("难度"), "posting", "difficulty", "number", "0"}, {tr("内容"), "posting", {}, "body", {}}};
        out << board;
        break;
    }
    case ResourceKind::Faction: {
        auto base = root(tr("基本"));
        caption(base, {{"name", tr("名称")}, {"playerVal", tr("玩家初始等级")}, {"neededVal", tr("所需等级")}, {"playerHasPassed", tr("已通过")}}, {{"playerVal", "0"}});
        out << base;
        out << S{tr("等级动作"), tr("玩家等级达到要求时各执行一次。"), {}, {}, {}, true, tr("+ 等级条件")};
        break;
    }
    case ResourceKind::Person: {
        auto base = root(tr("基本"));
        caption(base, {{"handle", tr("网名")}, {"firstName", tr("名")}, {"lastName", tr("姓")}, {"isMale", tr("男性")}, {"isHacker", tr("黑客")}, {"forceHasNeopals", tr("强制拥有 Neopals")}});
        out << base;
        S life{tr("个人资料")};
        life.fields = {{tr("出生日期"), "DOB", {}, "text", tr("日/月/年")}, {tr("出生地"), "Birthplace", "name", "text", {}}};
        out << life;
        out << S{tr("学历"), {}, {}, "Degrees", {"Degree"}, true, tr("+ 学历")};
        S care{tr("医疗记录")};
        care.fields = {{tr("血型"), "Medical/Blood", {}, "text", {}}, {tr("身高（厘米）"), "Medical/Height", {}, "number", {}},
                       {tr("过敏"), "Medical/Allergies", {}, "text", {}}, {tr("备注"), "Medical/Notes", {}, "body", {}}};
        out << care;
        out << S{tr("处方"), {}, {}, "Medical", {"Perscription"}, true, tr("+ 处方")};
        break;
    }
    case ResourceKind::Extension: {
        S base{tr("基本")};
        base.fields = {{tr("扩展名称"), "Name", {}, "text", {}}, {tr("说明"), "Description", {}, "body", {}}, {tr("语言"), "Language", {}, "enum:en-us|de-de|fr-be|ru-ru|es-ar|ko-kr|ja-jp|zh-cn", "en-us"},
                       {tr("允许存档"), "AllowSaves", {}, "bool", "true"}};
        S start{tr("开局")};
        start.fields = {{tr("起始任务"), "StartingMission", {}, "mission", {}}, {tr("起始动作"), "StartingActions", {}, "actions", {}},
                        {tr("可见节点"), "StartingVisibleNodes", {}, "computers", tr("只显示玩家的计算机")}, {tr("起始主题"), "StartingTheme", {}, "theme", "HacknetBlue"},
                        {tr("播放原版教程"), "StartsWithTutorial", {}, "bool", "false"}, {tr("显示片头文字"), "HasIntroStartup", {}, "bool", "true"},
                        {tr("开局音乐"), "IntroStartupSong", {}, "music", {}}, {tr("音乐延迟（秒）"), "IntroStartupSongDelay", {}, "number", "0"}};
        S rush{"ExtensionSequencer", tr("玩家运行 ExtensionSequencer 时触发的结局流程。")};
        rush.fields = {{tr("启动时间（秒）"), "SequencerSpinUpTime", {}, "number", "17"}, {tr("启动后执行"), "ActionsToRunOnSequencerStart", {}, "actions", {}},
                       {tr("需要的标记"), "SequencerFlagRequiredForStart", {}, "flags", {}}, {tr("需要连接的节点"), "SequencerTargetID", {}, "computer", {}}};
        S shop{tr("创意工坊")};
        shop.fields = {{tr("说明"), "WorkshopDescription", {}, "body", {}}, {tr("可见性"), "WorkshopVisibility", {}, "enum:0|1|2", tr("0 公开，1 仅好友，2 仅自己")},
                       {tr("标签"), "WorkshopTags", {}, "text", {}}, {tr("预览图"), "WorkshopPreviewImagePath", {}, "image", {}},
                       {tr("语言"), "WorkshopLanguage", {}, "text", {}}, {tr("条目编号"), "WorkshopPublishID", {}, "text", tr("首次发布后自动写入")}};
        out << base << start << S{tr("阵营"), tr("只有列在这里的阵营文件才会载入。"), {}, {}, {"Faction"}, true, tr("+ 阵营")} << rush << shop;
        break;
    }
    default: break;
    }
    return out;
}

FieldEdit *ManagerPage::field(const QString &key, const QString &label, const QString &kind)
{
    auto *f = new FieldEdit(kind, [this]() -> const GameIndex & { return m_tabs->index(); });
    f->setObjectName("field_" + key);
    f->input()->setAccessibleName(label);
    m_fields.insert(key, f);
    return f;
}

void ManagerPage::build()
{
    const auto *now = doc();
    m_copy->setEnabled(now);
    m_delete->setEnabled(now);
    const int scroll = m_area->verticalScrollBar()->value();
    const bool same = m_area->property("path").toString() == m_path;
    // 重建后回到正在编辑的字段。
    m_focus.clear();
    for (auto it = m_fields.cbegin(); it != m_fields.cend(); ++it)
        if (it.value()->isAncestorOf(QApplication::focusWidget())) m_focus = it.key();
    m_fields.clear();
    auto *form = new QWidget;
    form->setObjectName("managerForm");
    auto *layout = new QVBoxLayout(form);
    layout->setContentsMargins(20, 14, 20, 24);
    layout->setSpacing(8);
    auto text = [](const QString &words, const char *role) {
        auto *label = new QLabel(words);
        label->setTextFormat(Qt::PlainText);
        label->setWordWrap(true);
        label->setProperty("role", role);
        return label;
    };
    m_signature = now ? signature(*now) : QByteArray();
    m_columns = columns();
    if (!now) {
        const auto found = m_tabs->index().files.constFind(m_path);
        auto *none = text(found != m_tabs->index().files.cend() && found->malformed ? tr("XML 有语法错误，请先在源码中修正。")
                              : tr("还没有内容，点击「新建」创建第一个。"), "muted");
        none->setAlignment(Qt::AlignCenter);
        layout->addStretch();
        layout->addWidget(none);
        if (found != m_tabs->index().files.cend()) {
            auto *source = tool(tr("打开源码"), tr("打开源码"));
            source->setProperty("boxed", true);
            connect(source, &QToolButton::clicked, this, [this, path = m_path] { m_tabs->navigate(m_tabs->projectRoot() + "/" + path, 1); });
            layout->addWidget(source, 0, Qt::AlignHCenter);
        }
        layout->addStretch();
        m_area->setWidget(form);
        return;
    }
    auto *head = new QHBoxLayout;
    auto *title = text(QFileInfo(m_path).fileName(), "heading");
    title->setObjectName("managerTitle");
    head->addWidget(title);
    head->addStretch();
    if (now->kind != ResourceKind::Person) {
        auto *flow = tool(tr("流程图"), tr("在流程图中查看"), "managerFlow");
        flow->setProperty("boxed", true);
        connect(flow, &QToolButton::clicked, this, [this, path = m_path, type = now->kind] {
            flush();
            if (type == ResourceKind::Extension) m_tabs->showMap();
            else if (type == ResourceKind::Computer) m_tabs->openTimeline(path);
            else m_tabs->openTarget(path);
        });
        head->addWidget(flow);
    }
    if (now->kind == ResourceKind::Computer && m_tabs->preview) {
        auto *visit = tool(tr("预览"), tr("在游戏预览中连接到此节点"), "managerPreview");
        visit->setProperty("boxed", true);
        connect(visit, &QToolButton::clicked, this, [this, path = m_path] { flush(); m_tabs->preview(path); });
        head->addWidget(visit);
    }
    auto *source = tool(tr("源码"), tr("打开源码"), "managerSource");
    source->setProperty("boxed", true);
    connect(source, &QToolButton::clicked, this, [this, path = m_path] { flush(); m_tabs->locate({path, 0}); });
    head->addWidget(source);
    layout->addLayout(head);
    const int used = m_tabs->index().callers.count(m_path);
    layout->addWidget(text(now->kind == ResourceKind::Extension ? m_path : m_path + "   ·   " + tr("%1 处引用").arg(used), "muted"));

    const auto all = sections(*now);
    QSet<QString> covered;
    for (const auto &s : all) {
        if (s.container.isEmpty()) covered += QSet<QString>(s.tags.cbegin(), s.tags.cend());
        for (const auto &slot : s.fields)
            if (!slot.path.isEmpty()) covered.insert(slot.path.section('/', 0, 0));
    }
    for (const auto &s : all) {
        layout->addSpacing(12);
        QList<const GameElement *> entries;
        const int container = s.cards ? resolve(*now, s.container) : -1;
        if (container >= 0)
            for (const auto &e : now->elements)
                if (e.parent == container && (s.tags.isEmpty() ? !s.container.isEmpty() || !covered.contains(e.tag) : s.tags.contains(e.tag)))
                    entries.append(&e);
        auto *bar = new QHBoxLayout;
        auto *name = new QLabel(entries.isEmpty() ? s.title : s.title + "  " + QString::number(entries.size()));
        name->setObjectName("sectionTitle");
        name->setFont(theme::font(14, QFont::DemiBold));
        bar->addWidget(name);
        bar->addStretch();
        if (!s.add.isEmpty()) {
            auto *add = tool(s.add, s.add, "managerAdd");
            add->setProperty("boxed", true);
            add->setProperty("section", s.title);
            connect(add, &QToolButton::clicked, this, [this, s, add] { addEntry(s, add); });
            bar->addWidget(add);
        }
        layout->addLayout(bar);
        if (!s.hint.isEmpty()) layout->addWidget(text(s.hint, "muted"));
        if (!s.fields.isEmpty()) {
            auto *grid = new QGridLayout;
            grid->setHorizontalSpacing(14);
            grid->setVerticalSpacing(8);
            grid->setColumnStretch(1, 1);
            if (m_columns > 1) grid->setColumnStretch(3, 1);
            const int span = m_columns * 2 - 1;
            int at = 0;
            for (const auto &slot : s.fields) {
                const auto key = slot.path + "@" + slot.attribute;
                auto *f = field(key, slot.label, slot.kind);
                f->setHint(slot.hint);
                f->read = [this, slot] {
                    const auto *d = doc();
                    const int id = d ? resolve(*d, slot.path) : -1;
                    if (id < 0) return QString();
                    const auto &e = d->elements.at(id);
                    return slot.attribute.isEmpty() ? slot.kind == "body" ? e.text : e.text.trimmed() : e.attributes.value(slot.attribute);
                };
                f->write = [this, slot](const QString &value) { writeSlot(slot, value); };
                f->refresh();
                auto *label = text(slot.label, "muted");
                label->setWordWrap(false);
                label->setToolTip(slot.path.isEmpty() ? slot.attribute : slot.path + (slot.attribute.isEmpty() ? QString() : " " + slot.attribute));
                // 长文本独占一行，其余两列并排。
                if (slot.kind == "body") {
                    if (at % m_columns) ++at;
                    grid->addWidget(label, at / m_columns, 0, Qt::AlignTop);
                    grid->addWidget(f, at / m_columns, 1, 1, span);
                    at += m_columns;
                } else {
                    grid->addWidget(label, at / m_columns, at % m_columns * 2);
                    grid->addWidget(f, at / m_columns, at % m_columns * 2 + 1);
                    ++at;
                }
            }
            layout->addLayout(grid);
        }
        // 条目较多时先折叠，展开过的保持展开。
        for (const auto *e : std::as_const(entries)) {
            if (entries.size() > 4 && !m_open.contains(e->uuid)) m_closed.insert(e->uuid);
            layout->addWidget(card(*e, form));
        }
        if (s.cards && entries.isEmpty() && s.fields.isEmpty()) layout->addWidget(text(tr("没有条目"), "muted"));
    }
    layout->addStretch();
    m_area->setProperty("path", m_path);
    m_area->setWidget(form);
    if (same) {
        form->adjustSize();
        QTimer::singleShot(0, m_area, [this, scroll] { m_area->verticalScrollBar()->setValue(scroll); });
        if (auto *f = m_fields.value(m_focus)) f->setFocus();
    }
}

QWidget *ManagerPage::card(const GameElement &e, QWidget *)
{
    auto *box = new QFrame;
    box->setObjectName("card");
    box->setProperty("tag", e.tag);
    auto *layout = new QVBoxLayout(box);
    layout->setContentsMargins(10, 6, 8, 8);
    layout->setSpacing(6);
    auto *head = new QHBoxLayout;
    head->setSpacing(4);
    const auto uuid = e.uuid;
    const bool closed = m_closed.contains(uuid);
    auto *fold = new QToolButton;
    fold->setObjectName("cardFold");
    fold->setArrowType(closed ? Qt::RightArrow : Qt::DownArrow);
    fold->setAutoRaise(true);
    fold->setAccessibleName(tr("展开或收起"));
    head->addWidget(fold);
    auto *name = new QLabel(e.tag);
    name->setFont(theme::font(12, QFont::DemiBold));
    name->setTextFormat(Qt::PlainText);
    name->setToolTip(m_tabs->index().disk->definitions.get(Definitions::scope(*doc(), e), e.tag, e.attributes.value("type")).description);
    head->addWidget(name);
    auto *brief = new QLabel(summary(e));
    brief->setProperty("role", "muted");
    brief->setTextFormat(Qt::PlainText);
    brief->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    head->addWidget(brief, 1);
    auto act = [&](const QString &label, const QString &tip, auto call) {
        auto *button = tool(label, tip);
        button->setAutoRaise(true);
        connect(button, &QToolButton::clicked, this, [this, uuid, call] {
            flush();
            edit([this, uuid, call]() -> Change {
                const auto *d = doc();
                const int id = d ? find(*d, uuid) : -1;
                return id < 0 ? Change() : call(*d, id);
            });
        });
        head->addWidget(button);
        return button;
    };
    // 与前后同级条目交换位置。
    auto shift = [this](int by) {
        return [this, by](const GameResource &d, int id) -> Change {
            QList<int> peers;
            for (const auto &other : d.elements) if (other.parent == d.elements.at(id).parent) peers.append(other.ordinal);
            const int at = peers.indexOf(id);
            if (at + by < 0 || at + by >= peers.size()) return {};
            return EditService(m_tabs->index()).transfer({{m_path, id}}, {m_path, d.elements.at(id).parent}, by < 0 ? peers.at(at - 1) : peers.value(at + 2, -1), false);
        };
    };
    act("↑", tr("上移"), shift(-1));
    act("↓", tr("下移"), shift(1));
    act("⧉", tr("创建副本"), [this](const GameResource &d, int id) -> Change {
        const int parent = d.elements.at(id).parent;
        int before = -1;
        for (const auto &other : d.elements) if (other.parent == parent && other.ordinal > id) { before = other.ordinal; break; }
        return EditService(m_tabs->index()).transfer({{m_path, id}}, {m_path, parent}, before, true);
    });
    act("✕", tr("删除"), [this](const GameResource &, int id) { return EditService(m_tabs->index()).transfer({{m_path, id}}, {}, -1, false); })->setObjectName("cardDelete");
    layout->addLayout(head);
    auto *body = new QWidget;
    auto *inner = new QVBoxLayout(body);
    inner->setContentsMargins(24, 0, 4, 2);
    inner->setSpacing(6);
    layout->addWidget(body);
    body->setVisible(!closed);
    if (!closed) fillCard(inner, uuid);
    connect(fold, &QToolButton::clicked, body, [this, fold, body, inner, uuid] {
        const bool show = body->isHidden();
        if (show) {
            m_open.insert(uuid);
            m_closed.remove(uuid);
            if (!inner->count()) fillCard(inner, uuid);
        } else {
            m_open.remove(uuid);
            m_closed.insert(uuid);
        }
        body->setVisible(show);
        fold->setArrowType(show ? Qt::DownArrow : Qt::RightArrow);
    });
    return box;
}

void ManagerPage::fillCard(QVBoxLayout *layout, const QString &uuid)
{
    const auto *d = doc();
    const int id = d ? find(*d, uuid) : -1;
    if (id < 0) return;
    const auto &e = d->elements.at(id);
    const auto &defs = m_tabs->index().disk->definitions;
    const auto known = defs.get(Definitions::scope(*d, e), e.tag, e.attributes.value("type"));
    const EditService service(m_tabs->index());
    const auto table = service.tableType({m_path, id});
    const bool nested = id + 1 < d->elements.size() && d->elements.at(id + 1).parent == id;
    auto *grid = new QGridLayout;
    grid->setHorizontalSpacing(12);
    grid->setVerticalSpacing(6);
    grid->setColumnStretch(1, 1);
    if (m_columns > 1) grid->setColumnStretch(3, 1);
    int at = 0;
    auto place = [&](const QString &label, const QString &attribute, const QString &kind) {
        auto *f = field(uuid + "@" + attribute, label, kind);
        f->read = [this, uuid, attribute] {
            const auto *now = doc();
            const int own = now ? find(*now, uuid) : -1;
            return own < 0 ? QString() : attribute.isEmpty() ? now->elements.at(own).text : now->elements.at(own).attributes.value(attribute);
        };
        const bool keep = known.required.contains(attribute);
        f->write = [this, uuid, attribute, keep](const QString &value) {
            edit([this, uuid, attribute, value, keep]() -> Change {
                const auto *now = doc();
                const int own = now ? find(*now, uuid) : -1;
                if (own < 0) return {};
                return EditService(m_tabs->index()).field({m_path, own}, attribute, value, !attribute.isEmpty() && value.isEmpty() && !keep);
            });
        };
        f->refresh();
        auto *name = new QLabel(label);
        name->setTextFormat(Qt::PlainText);
        name->setProperty("role", "muted");
        if (kind == "body") {
            if (at % m_columns) ++at;
            grid->addWidget(name, at / m_columns, 0, Qt::AlignTop);
            grid->addWidget(f, at / m_columns, 1, 1, m_columns * 2 - 1);
            at += m_columns;
        } else {
            grid->addWidget(name, at / m_columns, at % m_columns * 2);
            grid->addWidget(f, at / m_columns, at % m_columns * 2 + 1);
            ++at;
        }
    };
    for (const auto &key : ordered(known.attributes.keys() + e.attributes.keys() + e.customFields))
        place(key, key, known.attributes.value(key));
    // 没有子元素的条目可以带正文。只作容器的标签不显示正文。
    const bool leaf = !nested && (table.isEmpty() || !e.text.trimmed().isEmpty() || !known.value.isEmpty());
    if (leaf) {
        const bool large = known.value.isEmpty() || known.value == "body" || known.value == "executable" || e.text.contains('\n');
        place(tr("正文"), {}, large ? "body" : known.value);
    }
    layout->addLayout(grid);
    if (table.isEmpty()) return;
    int count = 0;
    for (const auto &child : d->elements) count += child.parent == id;
    for (const auto &child : d->elements) {
        if (child.parent != id) continue;
        if (count > 4 && !m_open.contains(child.uuid)) m_closed.insert(child.uuid);
        layout->addWidget(card(child, nullptr));
    }
    auto *add = tool(tr("+ 添加条目"), tr("在 %1 中添加").arg(e.tag), "cardAdd");
    add->setProperty("boxed", true);
    connect(add, &QToolButton::clicked, this, [this, uuid, add] {
        flush();
        const auto *now = doc();
        if (const int own = now ? find(*now, uuid) : -1; own >= 0) addTo(own, add);
    });
    layout->addWidget(add, 0, Qt::AlignLeft);
}

void ManagerPage::writeSlot(const Slot &slot, const QString &value)
{
    edit([this, slot, value]() -> Change {
        const auto *d = doc();
        if (!d) return {};
        const auto index = m_tabs->index();
        const EditService service(index);
        const int id = resolve(*d, slot.path);
        if (id >= 0) {
            const auto &e = d->elements.at(id);
            const bool nested = id + 1 < d->elements.size() && d->elements.at(id + 1).parent == id;
            // 清空后没有其他内容的元素整个移除，恢复游戏默认值。
            const bool bare = !nested && (slot.attribute.isEmpty() ? e.attributes.isEmpty()
                : e.text.trimmed().isEmpty() && std::all_of(e.attributes.keyBegin(), e.attributes.keyEnd(), [&](const QString &key) { return key == slot.attribute; }));
            if (value.isEmpty() && id > 0 && bare && !slot.path.startsWith("email/")) return service.transfer({{m_path, id}}, {}, -1, false);
            const bool keep = id == 0 && index.disk->definitions.get("root", e.tag).required.contains(slot.attribute);
            return service.field({m_path, id}, slot.attribute, value, !slot.attribute.isEmpty() && value.isEmpty() && !keep);
        }
        if (value.isEmpty()) return {};
        // 从最近的已有祖先开始补齐元素。
        auto tags = slot.path.split('/');
        const auto leaf = tags.last();
        const auto text = value.toHtmlEscaped();
        QString xml = slot.attribute.isEmpty() ? "<" + leaf + ">" + text + "</" + leaf + ">" : "<" + leaf + " " + slot.attribute + "=\"" + QString(text).replace('\n', "&#10;") + "\" />";
        tags.removeLast();
        int parent = resolve(*d, tags.join('/'));
        auto first = leaf;
        while (parent < 0) {
            first = tags.takeLast();
            xml = "<" + first + ">" + QChar(2) + "    " + xml + QChar(2) + "</" + first + ">";
            parent = resolve(*d, tags.join('/'));
        }
        return m_editor->insertChild(index, {m_path, parent}, first, xml);
    });
}

QString ManagerPage::blank(const QString &table, const QString &tag) const
{
    const auto d = m_tabs->index().disk->definitions.get(table, tag);
    QString out = "<" + tag;
    // 列出常用属性，便于对照填写。
    static const QMap<QString, QString> usual{{"account", " username=\"user\" password=\"\" type=\"ADMIN\""}, {"file", " path=\"home\" name=\"new.txt\""},
        {"encryptedFile", " path=\"home\" name=\"new.dec\" header=\"\" ip=\"\" pass=\"\" extension=\".txt\""}, {"dlink", " target=\"\""}, {"link", " target=\"\""},
        {"Degree", " uni=\"\" gpa=\"3.0\""}, {"IRCDaemon", " name=\"IRC\""}, {"DHSDaemon", " groupName=\"Group\""}, {"Action", " ValueRequired=\"1\""},
        {"mailServer", " name=\"Mail Server\""}, {"messageBoard", " name=\"Message Board\""}, {"addWebServer", " name=\"Web Server\" url=\"\""},
        {"missionHubServer", " groupName=\"Group\" serviceName=\"Contracts\" missionFolderPath=\"Missions\""}};
    if (usual.contains(tag)) out += usual.value(tag);
    else for (const auto &key : d.required) out += " " + key + "=\"\"";
    return out + ">" + d.content + "</" + tag + ">";
}

void ManagerPage::addEntry(const Section &section, QWidget *at)
{
    flush();
    const auto *d = doc();
    if (!d) return;
    const auto root = [&](const QString &path) { return resolve(*d, path); };
    const int container = root(section.container);
    const auto &defs = m_tabs->index().disk->definitions;
    auto insert = [this, section](const QString &tag, const QString &xml) {
        edit([this, section, tag, xml]() -> Change {
            const auto *now = doc();
            if (!now) return {};
            const auto index = m_tabs->index();
            const int parent = resolve(*now, section.container);
            if (parent >= 0) return m_editor->insertChild(index, {m_path, parent}, tag, xml);
            // 容器还不存在，与第一个条目一起创建。
            auto tags = section.container.split('/');
            auto text = xml;
            int above = -1;
            QString first;
            while (above < 0) {
                first = tags.takeLast();
                text = "<" + first + ">" + QChar(2) + "    " + text + QChar(2) + "</" + first + ">";
                above = resolve(*now, tags.join('/'));
            }
            return m_editor->insertChild(index, {m_path, above}, first, text);
        });
    };
    if (section.tags.size() == 1) return insert(section.tags.first(), blank(section.container.isEmpty() ? EditService(m_tabs->index()).tableType({m_path, 0}) : QString(), section.tags.first()));
    if (!section.container.isEmpty()) {
        // 目标、附件和分支的字段随类型变化，用新建对话框填写。
        if (container >= 0) return addTo(container, at);
        const auto tag = section.container.section('/', -1);
        edit([this, section, tag]() -> Change {
            const auto *now = doc();
            const auto above = section.container.section('/', 0, -2);
            const int parent = now ? resolve(*now, above) : -1;
            return parent < 0 ? Change{{}, tr("请先填写 %1。").arg(above)} : m_editor->insertChild(m_tabs->index(), {m_path, parent}, tag, "<" + tag + "></" + tag + ">");
        });
        return;
    }
    const auto table = EditService(m_tabs->index()).tableType({m_path, 0});
    QSet<QString> covered;
    for (const auto &s : sections(*d)) {
        covered += QSet<QString>(s.tags.cbegin(), s.tags.cend());
        for (const auto &slot : s.fields) covered.insert(slot.path.section('/', 0, 0));
    }
    QMenu menu(this);
    menu.setObjectName("managerMenu");
    menu.setToolTipsVisible(true);
    const auto names = section.tags.isEmpty() ? defs.tables.value(table).keys() : section.tags;
    for (const auto &tag : names) {
        if (section.tags.isEmpty() && covered.contains(tag)) continue;
        const auto about = defs.get(table, tag).description;
        menu.addAction(about.isEmpty() ? tag : tag + "   " + about.left(46), this, [insert, tag, xml = blank(table, tag)] { insert(tag, xml); })->setToolTip(about);
    }
    if (section.tags.isEmpty() && m_tabs->index().disk->pathfinder)
        for (const auto &entry : m_tabs->index().disk->mods.entries)
            if (entry.table == table) menu.addAction(entry.name + "   " + QFileInfo(entry.dll).completeBaseName(), this,
                [insert, entry] { insert(entry.tag, "<" + entry.initial() + "></" + entry.tag + ">"); });
    if (menu.actions().size() == 1) return menu.actions().first()->trigger();
    menu.exec(at->mapToGlobal(QPoint(0, at->height())));
}

void ManagerPage::addTo(int parent, QWidget *at)
{
    CanvasEdit edit{CanvasEdit::Add, {}, {m_path, parent}};
    edit.at = at->mapToGlobal(QPoint(0, at->height()));
    m_editor->run(edit, nullptr);
}

void ManagerPage::create()
{
    flush();
    static const QMap<ResourceKind, QPair<QString, QString>> types{{ResourceKind::Computer, {"Computer", "Nodes"}}, {ResourceKind::Mission, {"Mission", "Missions"}},
        {ResourceKind::Faction, {"Faction", "Factions"}}, {ResourceKind::Person, {"Person", "People"}}};
    const auto [type, folder] = types.value(kind());
    if (type.isEmpty() || !m_tabs->index().disk) return;
    const QMap<QString, QString> titles{{"Computer", tr("新建节点")}, {"Mission", tr("新建任务")}, {"Faction", tr("新建阵营")}, {"Person", tr("新建人物")}};
    const QMap<QString, QString> names{{"Computer", "node01"}, {"Mission", "Mission"}, {"Faction", "faction"}, {"Person", "person"}};
    Change change;
    const auto path = m_editor->createFile(type, folder, titles.value(type), names.value(type), change);
    if (path.isEmpty()) return;
    // 阵营需要在扩展信息中登记才会载入。
    if (kind() == ResourceKind::Faction)
        for (const auto &[file, d] : m_tabs->index().files.asKeyValueRange())
            if (d.kind == ResourceKind::Extension && !d.malformed && m_tabs->current(file)) {
                const auto add = m_editor->insertChild(m_tabs->index(), {file, 0}, "Faction", "<Faction>" + path.toHtmlEscaped() + "</Faction>");
                if (add.error.isEmpty()) change.replacements = add.replacements;
                break;
            }
    m_wanted = path;
    if (!m_editor->submit(change)) m_wanted.clear();
}

void ManagerPage::duplicate()
{
    flush();
    const auto *d = doc();
    if (!d) return;
    if (!m_tabs->current(m_path)) return m_editor->report(tr("源码已变化，请重新操作。"));
    const auto index = m_tabs->index();
    Change change;
    const auto folder = QFileInfo(m_path).path();
    const auto path = m_editor->createFile("Computer", folder, tr("创建副本"), QFileInfo(m_path).completeBaseName() + "_copy", change);
    if (path.isEmpty()) return;
    auto text = d->source;
    if (const auto id = d->elements.first().attributes.value("id"); !id.isEmpty())
        text = EditService(index).field({m_path, 0}, "id", QFileInfo(path).completeBaseName()).replacements.value(m_path, text);
    change.created[path] = text;
    m_wanted = path;
    if (!m_editor->submit(change)) m_wanted.clear();
}

void ManagerPage::erase()
{
    flush();
    if (m_path.isEmpty()) return;
    DeleteDialog(m_tabs, m_path, {}, this).choose();
}
}
