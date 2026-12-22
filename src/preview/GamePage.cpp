#include "GamePage.h"
#include "SystemPanel.h"
#include "NetMapView.h"
#include "SimulationHost.h"
#include "ui/FileTabs.h"
#include "ui/Theme.h"
#include <QCheckBox>
#include <QComboBox>
#include <QFileInfo>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QScrollArea>
#include <QSplitter>
#include <QStackedWidget>
#include <QTabBar>
#include <QToolButton>
#include <QVBoxLayout>

namespace hefw {
namespace {
QToolButton *button(const QString &text, const char *id, const QString &tip = {})
{
    auto *b = new QToolButton;
    b->setObjectName(id);
    b->setText(text);
    b->setAccessibleName(tip.isEmpty() ? text : tip);
    b->setToolTip(tip);
    b->setToolButtonStyle(Qt::ToolButtonTextOnly);
    return b;
}
QLabel *label(const QString &text, const char *role = nullptr)
{
    auto *l = new QLabel(text);
    l->setTextFormat(Qt::PlainText);
    l->setWordWrap(true);
    if (role) l->setProperty("role", role);
    return l;
}
QString clock(double s)
{
    const int t = int(s * 10 + .001);
    return QString("%1:%2.%3").arg(t / 600, 2, 10, QChar('0')).arg(t / 10 % 60, 2, 10, QChar('0')).arg(t % 10);
}
QString lines(const QString &text) { return gameText(text.trimmed()).toHtmlEscaped().replace("\n", "<br>"); }
}

GamePage::GamePage(FileTabs *tabs, SimulationHost *host) : m_tabs(tabs), m_host(host)
{
    setObjectName("gamePage");
    setAttribute(Qt::WA_StyledBackground);
    theme::style(this, "#gamePage{background:@panel}#gameBar{background:@chrome;border-bottom:1px solid @line}");
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    auto *bar = new QWidget;
    bar->setObjectName("gameBar");
    bar->setAttribute(Qt::WA_StyledBackground);
    auto *row = new QHBoxLayout(bar);
    row->setContentsMargins(10, 6, 10, 6);
    row->setSpacing(6);
    m_play = button(tr("播放"), "gamePlay", tr("按实际时间运行延迟动作"));
    m_step = button(tr("下一刻"), "gameStep", tr("直接跳到下一个延迟动作"));
    auto *reset = button(tr("重置"), "gameReset", tr("回到开局状态"));
    auto *speed = new QComboBox;
    speed->setObjectName("gameSpeed");
    speed->setAccessibleName(tr("播放速度"));
    for (double v : {1., 2., 5., 10., 60.}) speed->addItem(QString::number(v) + " ×", v);
    speed->setCurrentIndex(qMax(0, speed->findData(host->speed())));
    m_clock = label({}, "time");
    m_clock->setFont(theme::mono(13));
    m_clock->setWordWrap(false);
    m_next = label({}, "muted");
    m_next->setWordWrap(false);
    m_next->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    for (auto *b : {m_play, m_step, reset}) {
        b->setProperty("boxed", true);
        row->addWidget(b);
    }
    row->addWidget(speed);
    row->addSpacing(6);
    row->addWidget(m_clock);
    row->addSpacing(6);
    row->addWidget(m_next, 1);
    auto *names = new QCheckBox(tr("名称"));
    names->setChecked(true);
    auto *all = new QCheckBox(tr("未发现的节点"));
    all->setObjectName("gameUndiscovered");
    row->addWidget(names);
    row->addWidget(all);
    layout->addWidget(bar);

    auto *split = new QSplitter;
    split->setChildrenCollapsible(false);
    layout->addWidget(split, 1);
    auto *left = new QSplitter(Qt::Vertical);
    left->setChildrenCollapsible(false);
    m_map = new NetMapView(host);
    left->addWidget(m_map);
    m_log = new QListWidget;
    m_log->setObjectName("gameLog");
    m_log->setAccessibleName(tr("事件记录"));
    m_log->setToolTip(tr("双击定位到源码"));
    m_log->setMinimumHeight(60);
    left->addWidget(m_log);
    left->setStretchFactor(0, 3);
    left->setStretchFactor(1, 1);
    left->setSizes({420, 150});
    split->addWidget(left);

    auto *right = new QWidget;
    auto *side = new QVBoxLayout(right);
    side->setContentsMargins(0, 0, 0, 0);
    side->setSpacing(0);
    m_tabsBar = new QTabBar;
    m_tabsBar->setObjectName("gameTabs");
    m_tabsBar->setDrawBase(false);
    m_tabsBar->setExpanding(false);
    for (const auto &name : {tr("节点"), tr("邮件"), tr("任务")}) m_tabsBar->addTab(name);
    side->addWidget(m_tabsBar);
    m_screen = new QWidget;
    m_screen->setObjectName("gameScreen");
    m_screen->setAttribute(Qt::WA_StyledBackground);
    auto *screen = new QVBoxLayout(m_screen);
    screen->setContentsMargins(0, 0, 0, 0);
    screen->setSpacing(0);
    side->addWidget(m_screen, 1);
    m_pages = new QStackedWidget;
    screen->addWidget(m_pages, 1);
    m_note = label({});
    m_note->setObjectName("gameNote");
    m_note->setMargin(8);
    m_note->hide();
    screen->addWidget(m_note);

    // 节点
    auto *node = new QWidget;
    auto *v = new QVBoxLayout(node);
    v->setContentsMargins(12, 10, 12, 10);
    v->setSpacing(8);
    m_name = label({});
    m_name->setObjectName("gameNodeName");
    m_name->setFont(theme::font(20, QFont::DemiBold));
    m_ip = label({});
    m_ip->setProperty("quiet", true);
    v->addWidget(m_name);
    v->addWidget(m_ip);
    auto *actions = new QHBoxLayout;
    m_admin = button(tr("获得管理员权限"), "gameAdmin");
    m_leave = button(tr("断开连接"), "gameLeave");
    actions->addWidget(m_admin);
    actions->addWidget(m_leave);
    actions->addStretch();
    v->addLayout(actions);
    m_services = new QTabBar;
    m_services->setObjectName("gameServices");
    m_services->setDrawBase(false);
    m_services->setExpanding(false);
    v->addWidget(m_services);
    m_parts = new QTabBar;
    m_parts->setObjectName("gameParts");
    m_parts->setDrawBase(false);
    m_parts->setExpanding(false);
    for (const auto &name : {tr("频道"), tr("可接合约"), tr("进行中")}) m_parts->addTab(name);
    v->addWidget(m_parts);
    m_content = new QStackedWidget;
    v->addWidget(m_content, 1);
    m_info = new QTextBrowser;
    m_info->setObjectName("gameInfo");
    m_info->setOpenLinks(false);
    m_content->addWidget(m_info);
    m_chat = new ChatView;
    m_content->addWidget(m_chat);
    m_cards = new QScrollArea;
    m_cards->setWidgetResizable(true);
    m_cards->setFrameShape(QFrame::NoFrame);
    m_content->addWidget(m_cards);
    auto *active = new QWidget;
    auto *av = new QVBoxLayout(active);
    av->setContentsMargins(0, 0, 0, 0);
    m_contract = new QTextBrowser;
    m_contract->setOpenLinks(false);
    av->addWidget(m_contract, 1);
    auto *ar = new QHBoxLayout;
    m_submit = button(tr("提交完成"), "gameSubmit");
    m_abandon = button(tr("放弃合约"), "gameAbandon");
    ar->addWidget(m_submit);
    ar->addWidget(m_abandon);
    ar->addStretch();
    av->addLayout(ar);
    m_content->addWidget(active);
    // 未连接时没有内容，由空白占满剩余高度。
    v->addStretch(0);
    m_pages->addWidget(node);

    // 邮件
    auto *mail = new QSplitter(Qt::Vertical);
    mail->setChildrenCollapsible(false);
    m_mails = new QListWidget;
    m_mails->setObjectName("gameMails");
    m_mails->setAccessibleName(tr("邮件列表"));
    mail->addWidget(m_mails);
    auto *letter = new QWidget;
    auto *lv = new QVBoxLayout(letter);
    lv->setContentsMargins(12, 8, 12, 10);
    m_mail = new QTextBrowser;
    m_mail->setObjectName("gameMail");
    m_mail->setOpenLinks(false);
    lv->addWidget(m_mail, 1);
    m_reply = button(tr("回复并完成任务"), "gameReply");
    lv->addWidget(m_reply, 0, Qt::AlignLeft);
    mail->addWidget(letter);
    mail->setStretchFactor(1, 1);
    mail->setSizes({130, 380});
    m_pages->addWidget(mail);

    // 任务
    auto *mission = new QWidget;
    auto *mv = new QVBoxLayout(mission);
    mv->setContentsMargins(12, 10, 12, 10);
    mv->setSpacing(8);
    m_mission = label({});
    m_mission->setObjectName("gameMission");
    m_mission->setFont(theme::font(16, QFont::DemiBold));
    m_missionNote = label({});
    m_missionNote->setProperty("quiet", true);
    mv->addWidget(m_mission);
    mv->addWidget(m_missionNote);
    m_goals = new QListWidget;
    m_goals->setObjectName("gameGoals");
    m_goals->setAccessibleName(tr("任务目标"));
    m_goals->setWordWrap(true);
    mv->addWidget(m_goals, 1);
    m_branches = new QWidget;
    new QVBoxLayout(m_branches);
    m_branches->layout()->setContentsMargins(0, 0, 0, 0);
    mv->addWidget(m_branches);
    auto *mr = new QHBoxLayout;
    m_finish = button(tr("完成任务"), "gameFinish", tr("视为全部目标已达成并结束任务"));
    m_drop = button(tr("放弃"), "gameDrop", tr("放弃当前任务"));
    m_missionSource = button(tr("源码"), "gameMissionSource", tr("打开源码"));
    for (auto *b : {m_finish, m_drop, m_missionSource}) mr->addWidget(b);
    mr->addStretch();
    mv->addLayout(mr);
    m_pages->addWidget(mission);
    m_tabsBar->addTab(tr("系统"));
    m_system = new SystemPanel(tabs,host);
    m_pages->addWidget(m_system);
    m_system->openService = [this](int ordinal) {
        if (m_host->sim.connected.isEmpty())
            m_host->act([](Simulation &s){ s.connectTo("playercomp"); });
        m_tabsBar->setCurrentIndex(0);
        const auto list = services(m_host->sim.connected);
        for (int i=0; i<list.size(); ++i)
            if (list.at(i).ordinal==ordinal) { m_services->setCurrentIndex(i); break; }
    };
    auto *scan = button(tr("扫描"),"gameScan");
    actions->insertWidget(0,scan);
    connect(scan,&QToolButton::clicked,this,[this] {
        m_tabsBar->setCurrentIndex(m_pages->indexOf(m_system));
        m_system->run("scan");
    });

    split->addWidget(right);
    split->setStretchFactor(0, 3);
    split->setStretchFactor(1, 2);
    split->setSizes({560, 440});

    connect(m_play, &QToolButton::clicked, this, [this] { m_host->play(!m_host->playing()); });
    connect(m_step, &QToolButton::clicked, host, &SimulationHost::step);
    connect(reset, &QToolButton::clicked, this, [this] { m_seen.clear(); m_read.clear(); m_host->reset(); });
    connect(speed, &QComboBox::currentIndexChanged, this, [this, speed] { m_host->setSpeed(speed->currentData().toDouble()); });
    connect(host, &SimulationHost::playingChanged, this, [this](bool on) { m_play->setText(on ? tr("暂停") : tr("播放")); });
    connect(names, &QCheckBox::toggled, this, [this](bool on) { m_map->labels = on; m_map->update(); });
    connect(all, &QCheckBox::toggled, this, [this](bool on) { m_map->undiscovered = on; m_map->update(); });
    connect(m_map, &NetMapView::activated, this, [this](const QString &id) {
        if (m_pages->currentWidget()!=m_system) m_tabsBar->setCurrentIndex(0);
        m_host->act([id](Simulation &s) { s.connectTo(id); });
    });
    connect(m_map, &NetMapView::menuRequested, this, &GamePage::nodeMenu);
    connect(m_admin, &QToolButton::clicked, this, [this] { m_host->act([id = m_host->sim.connected](Simulation &s) { s.gainAdmin(id); }); });
    connect(m_leave, &QToolButton::clicked, this, [this] { m_host->act([](Simulation &s) { s.connectTo({}); }); });
    connect(m_tabsBar, &QTabBar::currentChanged, this, [this](int i) { say({}); m_pages->setCurrentIndex(i); refresh(); });
    connect(m_services, &QTabBar::currentChanged, this, [this] { if (!m_filling) { say({}); showService(); } });
    connect(m_parts, &QTabBar::currentChanged, this, [this] { if (!m_filling) { say({}); showService(); } });
    for (auto *view : std::initializer_list<QTextBrowser *>{m_info, m_chat, m_mail, m_contract}) connect(view, &QTextBrowser::anchorClicked, this, &GamePage::link);
    connect(m_mails, &QListWidget::currentRowChanged, this, [this] { if (!m_filling) showMail(); });
    connect(m_log, &QListWidget::itemActivated, this, [this](QListWidgetItem *item) {
        const auto path = item->data(Qt::UserRole).toString();
        if (!path.isEmpty()) m_tabs->locate({path, item->data(Qt::UserRole + 1).toInt()});
    });
    connect(m_goals, &QListWidget::itemChanged, this, [this](QListWidgetItem *item) {
        if (m_filling) return;
        m_host->act([goal = item->data(Qt::UserRole).toInt(), on = item->checkState() == Qt::Checked](Simulation &s) { s.tick(goal, on); });
    });
    auto complete = [this] { m_host->act([](Simulation &s) { s.complete(); }); };
    auto attempt = [this, complete] {
        if (!m_host->sim.ready()) return say(tr("任务目标还没有全部达成。可在「任务」中勾选目标，或直接完成任务。"));
        say({});
        complete();
    };
    connect(m_finish, &QToolButton::clicked, this, complete);
    connect(m_submit, &QToolButton::clicked, this, attempt);
    connect(m_reply, &QToolButton::clicked, this, attempt);
    for (auto *b : {m_drop, m_abandon}) connect(b, &QToolButton::clicked, this, [this] { m_host->act([](Simulation &s) { s.abandon(); }); });
    connect(m_missionSource, &QToolButton::clicked, this, [this] { m_tabs->locate({m_host->sim.mission, 0}); });
    connect(host, &SimulationHost::reloaded, this, [this] {
        m_chatKey.clear();
        m_cardKey.clear();
        m_missionKey.clear();
        m_serviceKey.clear();
        m_logged = -1;
        m_map->rebuild(m_tabs->projectRoot());
    });
    connect(host, &SimulationHost::changed, this, &GamePage::refresh);
    connect(host, &SimulationHost::ticked, this, [this] {
        m_clock->setText(clock(m_host->sim.now));
        if (m_host->sim.sorting == "chaos") m_map->update();
        if (m_host->sim.scheduled()) m_next->setText(tr("%1 个事件等待中，下一个在 %2 秒后").arg(m_host->sim.pending.size()+m_host->sim.processes.size()).arg(qMax(0.,m_host->sim.nextTime()-m_host->sim.now),0,'f',1));
    });
    m_map->rebuild(m_tabs->projectRoot());
    refresh();
}

void GamePage::say(const QString &text)
{
    m_note->setText(text);
    m_note->setVisible(!text.isEmpty());
}

void GamePage::visit(const QString &path)
{
    for (const auto &[id, file] : m_host->sim.index.computers.asKeyValueRange())
        if (file == path) {
            m_tabsBar->setCurrentIndex(0);
            m_host->act([id = id](Simulation &s) { s.connectTo(id); });
            return;
        }
}

QString GamePage::field(const QString &mission, const QString &tag, const QString &attribute) const
{
    const auto doc = m_host->sim.index.files.constFind(mission);
    if (doc == m_host->sim.index.files.cend()) return {};
    for (const auto &e : doc->elements) if (e.tag == tag) return gameText(attribute.isEmpty() ? e.text : e.attributes.value(attribute));
    return {};
}

QString GamePage::titleOf(const QString &mission) const
{
    for (const auto &text : {field(mission, "subject").trimmed(), field(mission, "posting", "title")}) if (!text.isEmpty()) return text;
    return QFileInfo(mission).completeBaseName();
}

QString GamePage::attachments(const QString &mission) const
{
    QString out;
    const auto &doc = m_host->sim.index.files.value(mission);
    const auto color = m_look.highlight.lighter(150).name();
    for (const auto &e : doc.elements) {
        if (e.parent < 0 || doc.elements.at(e.parent).tag != "attachments") continue;
        const auto &a = e.attributes;
        if (e.tag == "note") out += QString("<p><b style='color:%1'>%2</b><br>%3</p>").arg(color, gameText(a.value("title")).toHtmlEscaped(), lines(e.text));
        else if (e.tag == "link" || e.tag == "account") {
            const auto id = m_host->sim.nodeId(a.value("comp"));
            const auto &node = m_map->layoutOf().nodes.value(id);
            out += QString("<p><a href='node:%1' style='color:%2;text-decoration:none'><b>[+]</b> %3</a>%4</p>").arg(QString::fromLatin1(QUrl::toPercentEncoding(id)), color,
                (node.name.isEmpty() ? a.value("comp") : node.name).toHtmlEscaped(), e.tag == "account" ? " &nbsp; " + (a.value("user") + " / " + a.value("pass")).toHtmlEscaped() : QString());
        } else out += "<p>" + e.tag.toHtmlEscaped() + "</p>";
    }
    return out.isEmpty() ? out : "<hr><p style='color:" + m_look.muted.name() + "'>" + tr("附件") + "</p>" + out;
}

void GamePage::link(const QUrl &url)
{
    if (url.scheme() == "node") {
        const auto id = url.path(QUrl::FullyDecoded);
        say(m_host->sim.index.computers.contains(id) || id == "playercomp" || id == "jmail" ? tr("已在地图上显示 %1，点击节点即可连接。").arg(id) : tr("找不到节点 %1。").arg(id));
        m_host->act([id](Simulation &s) { s.discover(id); });
    } else if (url.scheme() == "src") {
        const auto text = url.path(QUrl::FullyDecoded);
        const auto path = text.section('|', 0, -2);
        if (!path.isEmpty()) m_tabs->locate({path, text.section('|', -1).toInt()});
    }
}

void GamePage::nodeMenu(const QString &id, const QPoint &at)
{
    const auto &sim = m_host->sim;
    QMenu menu(this);
    menu.setObjectName("gameNodeMenu");
    auto act = [&](const QString &text, bool enabled, std::function<void(Simulation &)> run) {
        menu.addAction(text, this, [this, run] { m_host->act(run); })->setEnabled(enabled && !sim.stopped);
    };
    act(tr("连接"), sim.connected != id, [id](Simulation &s) { s.connectTo(id); });
    act(tr("断开连接"), sim.connected == id, [](Simulation &s) { s.connectTo({}); });
    act(tr("获得管理员权限"), id != "playercomp" && !sim.admins.contains(id), [id](Simulation &s) { s.gainAdmin(id); });
    if (id != "playercomp") {
        const bool visible = sim.shown.contains(id);
        act(visible ? tr("从地图隐藏") : tr("在地图上显示"), true, [id, visible](Simulation &s) { s.setVisible(id, !visible); });
    }
    if (const auto path = sim.index.computers.value(id); !path.isEmpty()) {
        menu.addSeparator();
        if (m_tabs->manage) menu.addAction(tr("在管理器中打开"), this, [this, path] { m_tabs->manage(path); });
        menu.addAction(tr("打开源码"), this, [this, path] { m_tabs->locate({path, 0}); });
    }
    menu.exec(at);
}

void GamePage::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    refresh();
}

void GamePage::refresh()
{
    // 切到其他标签时不更新，重新显示时一次补上。
    if (!isVisible()) return;
    const auto &sim = m_host->sim;
    m_look = GameLook::of(sim);
    if (const auto sheet = m_look.sheet(); m_screen->property("sheet").toString() != sheet) {
        m_screen->setProperty("sheet", sheet);
        m_screen->setStyleSheet(sheet);
        m_chatKey.clear();
    }
    m_clock->setText(clock(sim.now));
    m_step->setEnabled(sim.scheduled() && !sim.stopped);
    m_play->setEnabled(sim.index.disk && !sim.stopped);
    m_play->setText(m_host->playing() ? tr("暂停") : tr("播放"));
    m_next->setText(!sim.index.disk ? tr("未打开项目") : sim.stopped && !sim.history.isEmpty() ? sim.history.last().message : !sim.scheduled() ? tr("没有等待中的延迟动作")
        : tr("%1 个事件等待中，下一个在 %2 秒后").arg(sim.pending.size()+sim.processes.size()).arg(qMax(0.,sim.nextTime()-sim.now),0,'f',1));
    if (m_logged != sim.revision) {
        m_logged = sim.revision;
        m_log->clear();
        for (int i = sim.history.size() - 1, n = 0; i >= 0 && n < 200; --i, ++n) {
            const auto &e = sim.history.at(i);
            auto *item = new QListWidgetItem(clock(e.time) + "   " + e.message, m_log);
            item->setData(Qt::UserRole, e.ref.path);
            item->setData(Qt::UserRole + 1, e.ref.id);
            item->setToolTip(e.ref.path);
        }
    }
    showNode();
    if (m_pages->currentWidget()==m_system) m_system->refresh();
    int fresh = 0;
    for (int i = 0; i < sim.mails.size(); ++i) fresh += !m_read.contains(i);
    if (m_mails->count() != sim.mails.size() || m_missionKey.isEmpty()) {
        m_filling = true;
        const int keep = m_mails->currentRow();
        m_mails->clear();
        for (const auto &mail : sim.mails) m_mails->addItem(titleOf(mail.mission) + "\n" + field(mail.mission, "sender") + "  ·  " + m_host->began().addMSecs(qint64(mail.time * 1000)).toString("HH:mm"));
        m_mails->setCurrentRow(keep >= 0 && keep < m_mails->count() ? keep : m_mails->count() - 1);
        m_filling = false;
    }
    showMail();
    showMission();
    // 查看邮件会改变未读数量。
    fresh = 0;
    for (int i = 0; i < sim.mails.size(); ++i) fresh += !m_read.contains(i);
    m_tabsBar->setTabText(1, fresh ? tr("邮件") + QString("  %1").arg(fresh) : tr("邮件"));
    m_map->unread.clear();
    for (const auto &[id, list] : sim.lines.asKeyValueRange())
        if (list.size() > m_seen.value(id) && list.last().time > 0) m_map->unread.insert(id);
    m_map->refresh();
}

QList<GamePage::Service> GamePage::services(const QString &id) const
{
    static const QMap<QString, QString> names{{"mailServer", "name"}, {"messageBoard", "name"}, {"addWebServer", "name"}, {"addOnlineWebServer", "name"}, {"uploadServerDaemon", "name"},
        {"IRCDaemon", "name"}, {"DHSDaemon", "groupName"}, {"missionHubServer", "groupName"}, {"missionListingServer", "name"}, {"variableMissionListingServer", "name"}, {"DatabaseDaemon", "Name"}};
    QList<Service> out;
    const auto &sim = m_host->sim;
    const auto doc = sim.index.files.constFind(sim.index.computers.value(id));
    if (doc != sim.index.files.cend())
        for (const auto &e : doc->elements)
            if (e.parent == 0 && (names.contains(e.tag) || e.tag == "PorthackHeart" || e.role == Role::Daemon || e.tag.endsWith("Daemon") || e.tag.endsWith("Server"))) {
                const auto name = gameText(e.attributes.value(names.value(e.tag)));
                out.append({e.tag, name.isEmpty() ? e.tag : name, e.ordinal});
            }
    out.append({{}, tr("节点信息"), -1});
    return out;
}

void GamePage::showNode()
{
    const auto &sim = m_host->sim;
    const auto id = sim.connected;
    const auto &node = m_map->layoutOf().nodes.value(id);
    const bool here = !id.isEmpty();
    m_name->setText(!sim.index.disk ? tr("未打开项目") : !here ? tr("未连接") : id == "playercomp" ? tr("你的计算机") : node.name.isEmpty() ? id : node.name);
    m_ip->setText(!here ? tr("点击地图上的节点进行连接。还没有节点时，可从邮件附件或延迟动作中发现。") : (node.ip.isEmpty() ? tr("随机 IP") : node.ip) + "   ·   " + id + (sim.admins.contains(id) ? "   ·   " + tr("已有管理员权限") : QString()));
    m_admin->setVisible(here && id != "playercomp" && !sim.admins.contains(id));
    m_leave->setVisible(here);
    const auto list = here ? services(id) : QList<Service>();
    QString key = id;
    for (const auto &s : list) key += "|" + s.tag + s.title;
    if (key != m_serviceKey) {
        const bool same = m_node == id;
        const int keep = m_services->currentIndex();
        m_serviceKey = key;
        m_node = id;
        m_filling = true;
        while (m_services->count()) m_services->removeTab(0);
        for (const auto &s : list) m_services->setTabToolTip(m_services->addTab(s.title), s.tag);
        if (same && keep >= 0 && keep < m_services->count()) m_services->setCurrentIndex(keep);
        if (!same) m_parts->setCurrentIndex(0);
        m_filling = false;
    }
    m_services->setVisible(here);
    showService();
}

void GamePage::showService()
{
    const auto &sim = m_host->sim;
    const auto id = sim.connected;
    const auto service = services(id).value(m_services->currentIndex());
    const bool dhs = service.tag == "DHSDaemon";
    m_parts->setVisible(!id.isEmpty() && dhs);
    m_content->setVisible(!id.isEmpty());
    if (id.isEmpty()) return;
    const bool chat = service.tag == "IRCDaemon" || (dhs && m_parts->currentIndex() == 0);
    if (dhs) {
        int open = 0;
        for (const auto &c : sim.board.value(id)) open += c.agent.isEmpty() && !c.done;
        m_parts->setTabText(1, open ? tr("可接合约") + QString("  %1").arg(open) : tr("可接合约"));
    }
    if (chat) {
        m_content->setCurrentIndex(1);
        const auto &log = sim.lines.value(id);
        const auto color = gameColor(sim.index.files.value(sim.index.computers.value(id)).elements.value(service.ordinal).attributes.value("themeColor"), dhs ? QColor(38, 201, 155) : QColor(184, 2, 141));
        const auto key = id + "|" + QString::number(log.size()) + "|" + (log.isEmpty() ? QString() : QString::number(log.last().time) + log.last().text) + color.name();
        if (key != m_chatKey) {
            m_chatKey = key;
            m_chat->setStyleSheet("#gameChat{border-left:18px solid " + color.name() + "}");
            m_chat->display(sim, id, m_look, m_host->began());
        }
        // 页面显示时才算读过。
        if (isVisible() && m_tabsBar->currentIndex() == 0) m_seen[id] = log.size();
        return;
    }
    if ((dhs && m_parts->currentIndex() == 1) || service.tag == "missionHubServer" || service.tag == "missionListingServer" || service.tag == "variableMissionListingServer") return showContracts();
    if (dhs) return showContract();
    m_content->setCurrentIndex(0);
    const auto &doc = sim.index.files.value(sim.index.computers.value(id));
    QString html;
    auto row = [&](const QString &a, const QString &b) { html += QString("<tr><td style='color:%1' width='130'>%2</td><td>%3</td></tr>").arg(m_look.muted.name(), a.toHtmlEscaped(), lines(b)); };
    html = "<table cellpadding='4' width='100%'>";
    if (service.ordinal < 0) {
        for (const auto &e : doc.elements) {
            if (e.parent != 0) continue;
            if (e.tag == "ports") row(tr("端口"), e.text);
            else if (e.tag == "account") row(tr("账户"), e.attributes.value("username") + " / " + e.attributes.value("password"));
            else if (e.tag == "file") row(tr("文件"), e.attributes.value("path") + "/" + e.attributes.value("name"));
            else if (e.tag == "trace") row(tr("追踪时间"), e.attributes.value("time") + " s");
            else if (e.tag == "firewall") row(tr("防火墙等级"), e.attributes.value("level"));
        }
    } else {
        const auto &e = doc.elements.at(service.ordinal);
        for (const auto &[k, value] : e.attributes.asKeyValueRange()) row(k, value);
        for (const auto &child : doc.elements) if (child.parent == service.ordinal) row(child.tag, (child.attributes.values().join("   ") + "\n" + child.text).trimmed().left(600));
    }
    html += "</table>";
    if (m_info->property("html").toString() != html) {
        m_info->setProperty("html", html);
        m_info->setHtml(html);
    }
}

void GamePage::showContracts()
{
    m_content->setCurrentIndex(2);
    const auto &sim = m_host->sim;
    const auto id = sim.connected;
    const auto &list = sim.board.value(id);
    auto flags = sim.flags.values();
    flags.sort();
    QString key = id + "|" + flags.join(',') + "|" + sim.mission;
    for (const auto &c : list) key += "|" + c.mission + c.agent + (c.done ? "1" : "0");
    if (key == m_cardKey) return;
    m_cardKey = key;
    auto *box = new QWidget;
    box->setObjectName("gameCards");
    box->setAttribute(Qt::WA_StyledBackground);
    auto *layout = new QVBoxLayout(box);
    layout->setContentsMargins(0, 4, 4, 4);
    layout->setSpacing(10);
    for (int i = 0; i < list.size(); ++i) {
        const auto &c = list.at(i);
        auto *card = new QFrame;
        card->setObjectName("gameCard");
        auto *v = new QVBoxLayout(card);
        const auto name = field(c.mission, "posting", "title");
        auto *title = label(name.isEmpty() ? "UNKNOWN" : name);
        title->setFont(theme::font(14, QFont::DemiBold));
        v->addWidget(title);
        const auto body = field(c.mission, "posting").trimmed();
        v->addWidget(label(body.isEmpty() ? "UNKNOWN" : body));
        QStringList extra;
        for (const auto &[attribute, text] : {std::pair{"client", tr("委托人")}, {"target", tr("目标")}, {"difficulty", tr("难度")}, {"reqs", tr("所需标记")}})
            if (const auto value = field(c.mission, "posting", attribute); !value.isEmpty()) extra << text + " " + value;
        if (!extra.isEmpty()) {
            auto *more = label(extra.join("   ·   "));
            more->setProperty("quiet", true);
            v->addWidget(more);
        }
        auto *row = new QHBoxLayout;
        const bool free = c.agent.isEmpty() && !c.done;
        auto *take = button(c.done ? tr("已完成") : free ? tr("接取合约") : tr("已被 %1 接取").arg(gameText(c.agent)), "gameAccept");
        take->setEnabled(free);
        connect(take, &QToolButton::clicked, this, [this, id, i] {
            // 操作会保留用于重放，结果不能写入局部变量。
            const auto result = std::make_shared<QString>();
            m_host->act([result, id, i](Simulation &s) { *result = s.accept(id, i); });
            const auto reason = *result;
            say(reason);
            if (reason.isEmpty() && !m_host->sim.contractHost.isEmpty()) m_parts->setCurrentIndex(2);
            else if (reason.isEmpty()) say(tr("已接取，任务说明在「邮件」中。"));
        });
        auto *source = button(tr("源码"), "gameContractSource", tr("打开源码"));
        connect(source, &QToolButton::clicked, this, [this, path = c.mission] { m_tabs->locate({path, 0}); });
        row->addWidget(take);
        row->addWidget(source);
        row->addStretch();
        v->addLayout(row);
        layout->addWidget(card);
    }
    if (list.isEmpty()) {
        auto *none = label(tr("没有合约。用 AddMissionToHubServer 动作添加后会显示在这里。"));
        none->setProperty("quiet", true);
        layout->addWidget(none);
    }
    layout->addStretch();
    m_cards->setWidget(box);
}

void GamePage::showContract()
{
    m_content->setCurrentIndex(3);
    const auto &sim = m_host->sim;
    const bool active = sim.contractHost == sim.connected && !sim.mission.isEmpty();
    m_submit->setVisible(active);
    const auto *hub = sim.daemon(sim.connected, "DHSDaemon");
    m_abandon->setVisible(active && hub && hub->attributes.value("allowContractAbbandon").compare("true", Qt::CaseInsensitive) == 0);
    const auto html = !active ? "<p style='color:" + m_look.muted.name() + "'>" + tr("没有进行中的合约。在「可接合约」中接取后显示。") + "</p>"
        : "<h3>" + titleOf(sim.mission).toHtmlEscaped() + "</h3><p>" + lines(field(sim.mission, "body")) + "</p>" + attachments(sim.mission);
    if (m_contract->property("html").toString() != html) {
        m_contract->setProperty("html", html);
        m_contract->setHtml(html);
    }
}

void GamePage::showMail()
{
    const auto &sim = m_host->sim;
    const int row = m_mails->currentRow();
    const auto mail = sim.mails.value(row, {0, {}});
    m_reply->setVisible(!mail.mission.isEmpty() && mail.mission == sim.mission && sim.contractHost.isEmpty());
    const auto html = mail.mission.isEmpty() ? "<p style='color:" + m_look.muted.name() + "'>" + tr("还没有收到邮件。") + "</p>"
        : "<h3>" + titleOf(mail.mission).toHtmlEscaped() + "</h3><p style='color:" + m_look.muted.name() + "'>" + tr("发件人") + "  " + field(mail.mission, "sender").toHtmlEscaped() +
          "</p><p>" + lines(field(mail.mission, "body")) + "</p>" + attachments(mail.mission);
    if (m_mail->property("html").toString() != html) {
        m_mail->setProperty("html", html);
        m_mail->setHtml(html);
    }
    if (row >= 0 && isVisible() && m_tabsBar->currentIndex() == 1) m_read.insert(row);
}

void GamePage::showMission()
{
    const auto &sim = m_host->sim;
    const auto doc = sim.index.files.constFind(sim.mission);
    const bool active = doc != sim.index.files.cend();
    QString key = sim.mission + "|" + sim.contractHost;
    if (active) for (const auto &e : doc->elements) if (e.role == Role::Goal) key += sim.goalDone(e) ? "1" : "0";
    m_finish->setEnabled(active && !sim.stopped);
    if (key == m_missionKey) return;
    m_missionKey = key;
    m_mission->setText(active ? titleOf(sim.mission) : tr("没有进行中的任务"));
    m_missionNote->setText(!active ? tr("任务来自 ExtensionInfo 的起始任务、LoadMission 动作或合约。") : sim.contractHost.isEmpty() ? sim.mission : sim.mission + "   ·   " + tr("来自 %1 的合约").arg(sim.contractHost));
    m_drop->setVisible(active);
    m_missionSource->setVisible(active);
    m_filling = true;
    m_goals->clear();
    if (active)
        for (const auto &e : doc->elements) {
            if (e.role != Role::Goal) continue;
            QStringList parts;
            for (const auto &[k, value] : e.attributes.asKeyValueRange()) if (k != "type" && !value.isEmpty()) parts << value;
            // 说明以类型名开头，标题行已写明，此处略去。
            const auto type = e.attributes.value("type");
            auto about = sim.index.disk->definitions.get("goals", "goal", type).description;
            if (about.startsWith(type + " · ", Qt::CaseInsensitive)) about.remove(0, type.size() + 3);
            auto *item = new QListWidgetItem(type + "   " + parts.join("   ") + (about.isEmpty() ? QString() : "\n" + about), m_goals);
            const bool done = sim.goalDone(e), manual = !done || sim.ticked.contains(e.ordinal);
            item->setData(Qt::UserRole, e.ordinal);
            item->setFlags(manual ? Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable : Qt::ItemIsSelectable | Qt::ItemIsEnabled);
            item->setCheckState(done ? Qt::Checked : Qt::Unchecked);
        }
    if (active && !m_goals->count()) (new QListWidgetItem(tr("没有目标，回信即可完成"), m_goals))->setFlags(Qt::NoItemFlags);
    m_filling = false;
    while (auto *item = m_branches->layout()->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    for (const auto &path : sim.branches()) {
        auto *b = button(tr("完成分支 %1").arg(titleOf(path)), "gameBranch", path);
        connect(b, &QToolButton::clicked, this, [this, path] { m_host->act([path](Simulation &s) { s.complete(path); }); });
        m_branches->layout()->addWidget(b);
    }
}
}
