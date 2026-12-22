#include "PreviewPanel.h"
#include "SimulationHost.h"
#include "game/Text.h"
#include "ui/FileTabs.h"
#include "ui/Theme.h"

#include <QComboBox>
#include <QDir>
#include <QFileInfo>
#include <QGraphicsView>
#include <QGraphicsSimpleTextItem>
#include <QInputDialog>
#include <QLabel>
#include <QMenu>
#include <QMimeDatabase>
#include <QMouseEvent>
#include <QRegularExpression>
#include <QStackedWidget>
#include <QTabWidget>
#include <QTextBrowser>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <cmath>

namespace hefw {
namespace {
QString safe(QString s) { return s.left(4000).toHtmlEscaped().replace("\n","<br>"); }
QString title(QString s) { return "<p style='color:" + theme::kAccent.name() + "'><b>" + safe(s) + "</b></p>"; }
QString row(QString a, QString b) {
    return "<p style='margin:4px 0'><span style='color:" + theme::kBlue.name() + "'>" + safe(a) + "</span>  " + safe(b) + "</p>";
}
QString timeText(double s) { return QString("%1 s").arg(s,0,'g',7); }
QToolButton *button(QHBoxLayout *bar, QString label, QString name)
{
    auto *b = new QToolButton;
    b->setText(label);
    b->setAccessibleName(label);
    b->setObjectName(name);
    bar->addWidget(b);
    return b;
}
QComboBox *combo(QVBoxLayout *layout, QString name)
{
    auto *box = new QComboBox;
    box->setObjectName(name);
    box->setMinimumContentsLength(6);
    box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    box->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
    layout->addWidget(box);
    return box;
}
}

// A neighbourhood view, not a guessed game-world position.
class NodeGraph final : public QGraphicsView
{
public:
    FileTabs *tabs;
    explicit NodeGraph(FileTabs *files) : tabs(files) {
        setScene(new QGraphicsScene(this));
        setBackgroundBrush(theme::kCanvas);
        connect(theme::notifier(),&theme::Notifier::changed,this,[this]{ setBackgroundBrush(theme::kCanvas); });
        setRenderHint(QPainter::Antialiasing);
        setDragMode(ScrollHandDrag);
        setTransformationAnchor(AnchorUnderMouse);
        setMinimumSize(32,32);
    }
    void display(const Simulation &sim, QString path) {
        scene()->clear();
        resetTransform();
        const auto &idx = sim.index;
        auto it = idx.files.constFind(path);
        if (it == idx.files.end()) return;
        QMap<QString,QString> peers;
        for (const auto &e : it->elements)
            if (e.tag == "link" || e.tag == "dlink" || e.tag == "positionNear")
                if (auto dst = e.links.value("target"); !dst.isEmpty()) peers[dst] = e.tag == "positionNear" ? tr("邻近") : "→";
        for (const auto &src : idx.callers.values(path)) {
            auto from = idx.files.constFind(src);
            if (from == idx.files.end() || from->kind != ResourceKind::Computer) continue;
            for (const auto &e : from->elements)
                if ((e.tag == "link" || e.tag == "dlink") && e.links.value("target") == path)
                    peers[src] = peers.value(src) == "→" || peers.value(src) == "↔" ? "↔" : "←";
        }
        auto node = [&](QString target, QPointF pos, bool center) {
            const auto &root = idx.files.constFind(target)->elements.first();
            auto id = root.attributes.value("id");
            auto color = sim.hidden.contains(id.toCaseFolded()) ? theme::kDisabled :
                sim.shown.contains(id.toCaseFolded()) ? theme::kGreen :
                (center ? theme::kAccent : theme::kBlue);
            auto *circle = scene()->addEllipse(QRectF(pos-QPointF(8,8),QSizeF(16,16)), QPen(color,2), theme::kRaised);
            auto *label = scene()->addSimpleText(id.left(20));
            label->setBrush(color);
            label->setPos(pos.x()-label->boundingRect().width()/2,pos.y()+10);
            for (QGraphicsItem *item : QList<QGraphicsItem*>{circle,label}) {
                item->setData(0,target);
                item->setToolTip((id+" · "+root.attributes.value("name")+"\n"+target).toHtmlEscaped());
                item->setZValue(1);
            }
        };
        int n = 0;
        for (auto [dst,relation] : peers.asKeyValueRange()) {
            const double angle = 6.2831853*n++/peers.size();
            const double radius = qMax(83.,peers.size()*16.);
            QPointF pos(radius*std::cos(angle),radius*std::sin(angle));
            scene()->addLine(QLineF({},pos),QPen(theme::kOutline,1,relation==tr("邻近")? Qt::DotLine:Qt::SolidLine));
            auto *mark = scene()->addSimpleText(relation);
            mark->setBrush(theme::kMuted);
            mark->setPos(pos*0.56);
            if (relation != tr("邻近")) mark->setRotation(angle*180/3.14159265);
            node(dst,pos,false);
        }
        node(path,{},true);
        scene()->setSceneRect(scene()->itemsBoundingRect().adjusted(-60,-60,60,60));
        centerOn(0,0);
    }
    void mouseDoubleClickEvent(QMouseEvent *e) override {
        if (auto *item = itemAt(e->pos()); item && item->data(0).isValid()) {
            tabs->locate({item->data(0).toString(),0});
            return;
        }
        QGraphicsView::mouseDoubleClickEvent(e);
    }
    void wheelEvent(QWheelEvent *e) override {
        if (!e->angleDelta().y()) return;
        const double factor = e->angleDelta().y() > 0 ? 1.2 : 1/1.2;
        auto level = transform().m11()*factor;
        if (level > .08 && level < 4) scale(factor,factor);
    }
};

PreviewPanel::PreviewPanel(FileTabs *tabs, SimulationHost *host, QTabWidget *inspector, QTreeWidget *delays)
    : m_tabs(tabs), m_host(host), m_sim(host->sim), m_inspector(inspector)
{
    setObjectName("resourcePreview");
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(8,8,8,8);
    layout->setSpacing(6);
    m_mode = combo(layout,"previewMode");
    m_mode->addItems({tr("跟随选中项"),"IRC / DHS",tr("节点地图"),tr("主题"),tr("BGM / 图片"),"PF / Mod"});
    m_source = combo(layout,"previewResource");
    m_pages = new QStackedWidget;
    layout->addWidget(m_pages);
    m_text = new QTextBrowser;
    m_text->setOpenLinks(false);
    m_text->setObjectName("resourceDetail");
    m_text->setMinimumSize(20,20);
    m_pages->addWidget(m_text);
    m_graph = new NodeGraph(tabs);
    m_graph->setToolTip(tr("节点邻域 · 滚轮缩放，拖动平移，双击定位源码"));
    m_pages->addWidget(m_graph);
    connect(m_mode,&QComboBox::currentIndexChanged,this,&PreviewPanel::refresh);
    connect(m_source,&QComboBox::currentIndexChanged,this,&PreviewPanel::paintPreview);
    m_state = new QTabWidget;
    auto *state = new QWidget;
    auto *v = new QVBoxLayout(state);
    v->setContentsMargins(8,8,8,4);
    v->setSpacing(8);
    auto *bar = new QHBoxLayout;
    bar->setSpacing(4);
    v->addLayout(bar);
    m_clock = new QLabel;
    m_clock->setMinimumWidth(40);
    m_clock->setProperty("role","time");
    m_clock->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    bar->addWidget(m_clock,1);
    m_next = button(bar,tr("下一刻"),"simulationNext");
    m_complete = button(bar,tr("完成任务"),"simulationComplete");
    auto *adjust = button(bar,tr("调整"),"simulationAdjust");
    auto *reset = button(bar,tr("重置"),"simulationReset");
    for (auto *b : {m_next,m_complete,adjust,reset})
        b->setProperty("boxed",true);
    m_tree = new QTreeWidget;
    m_tree->setObjectName("simulationState");
    m_tree->setHeaderHidden(true);
    m_tree->setIndentation(12);
    m_tree->setMinimumSize(20,20);
    m_tree->setToolTip(tr("双击待触发条件可手动满足，双击事件可定位源码。"));
    v->addWidget(m_tree,1);
    m_state->addTab(state,tr("模拟"));
    m_state->addTab(delays,tr("延迟动作"));
    connect(m_next,&QToolButton::clicked,this,[this]{m_host->step();});
    connect(m_complete,&QToolButton::clicked,this,[this]{m_host->act([](Simulation &s) { s.complete(); });});
    connect(adjust,&QToolButton::clicked,this,&PreviewPanel::modify);
    connect(reset,&QToolButton::clicked,this,[this]{m_host->reset();});
    connect(m_tree,&QTreeWidget::itemActivated,this,[this](QTreeWidgetItem *item){
        if (item->data(0,Qt::UserRole+2).isValid()) {
            m_host->fire(item->data(0,Qt::UserRole+2).toInt());
        } else if (item->data(0,Qt::UserRole).isValid()) {
            m_tabs->locate({item->data(0,Qt::UserRole).toString(),item->data(0,Qt::UserRole+1).toInt()});
        }
    });
    connect(tabs,&FileTabs::rootChanged,this,[this](QString root){
        if (m_media) {
            m_pages->removeWidget(m_media);
            m_media->deleteLater();
            m_media = nullptr;
            m_mediaPath.clear();
        }
        m_root = root;
        m_ref = {};
        m_mode->setCurrentIndex(0);
    });
    connect(theme::notifier(),&theme::Notifier::changed,this,&PreviewPanel::paintPreview);
    connect(host,&SimulationHost::reloaded,this,&PreviewPanel::refresh);
    connect(host,&SimulationHost::changed,this,&PreviewPanel::paintState);
    connect(host,&SimulationHost::ticked,this,[this]{ m_clock->setText(timeText(std::floor(m_sim.now*10)/10)); });
    connect(tabs,&FileTabs::elementPicked,this,&PreviewPanel::select);
    connect(tabs,&FileTabs::caretMoved,this,&PreviewPanel::select);
    connect(tabs,&FileTabs::nodeMenu,this,[this](QMenu *menu,ElementRef ref){
        const auto *e = m_sim.element(ref);
        if (!e) return;
        menu->addAction(tr("预览此项"),this,[this,ref] {
            m_ref = ref;
            m_mode->setCurrentIndex(0);
            m_inspector->setCurrentWidget(this);
            paintPreview();
        });
        if (!ref.id || e->role == Role::Condition || e->role == Role::Action ||
            e->role == Role::Command || e->role == Role::Trigger || ref == m_sim.sequencer())
            menu->addAction(tr("在模拟中触发"),this,[this,ref]{
                select(ref);
                applySelection();
            });
    });
    paintState();
}

void PreviewPanel::select(ElementRef ref)
{
    if (ref == m_ref) return;
    m_ref = ref;
    if (m_mode->currentIndex() == 0) paintPreview();
}

void PreviewPanel::applySelection()
{
    m_state->setCurrentIndex(0);
    m_host->act([ref = m_ref](Simulation &s) { s.simulate(ref); });
}

void PreviewPanel::modify()
{
    QMenu menu(this);
    menu.addAction(tr("触发选中项"),this,&PreviewPanel::applySelection);
    if (m_tabs->pathfinder())
        menu.addAction(tr("PF · 重置并跳过 StartingActions（模拟读档）"),this,[this]{
            m_host->reset(true);
        });
    if (m_sim.sequencer().id >= 0) {
        const auto missing = m_sim.sequencerFlag();
        menu.addAction(missing.isEmpty() ? tr("启动 Sequencer") : tr("启动 Sequencer（需要 Flag ") + missing + "）",this,[this]{
            m_host->act([](Simulation &s) { s.runSequencer(); });
        })->setEnabled(missing.isEmpty() && !m_sim.stopped);
    }
    auto *conditions = menu.addMenu(tr("手动满足条件"));
    conditions->setEnabled(!m_sim.waiting.isEmpty());
    for (int i=0;i<m_sim.waiting.size();++i) {
        auto ref = m_sim.waiting.at(i);
        auto e = m_sim.element(ref);
        if (e) conditions->addAction(e->tag + " · " + e->attributes.values().join(" ") + " · " +
                                     QFileInfo(ref.path).fileName(),this,[this,i]{m_host->fire(i);});
    }
    for (bool add : {true,false}) {
        auto text = add ? tr("添加 Flags") : tr("移除 Flags");
        menu.addAction(text,this,[this,text,add]{
            bool ok;
            auto value = QInputDialog::getText(this,text,tr("多个标记用逗号分隔"),QLineEdit::Normal,{},&ok);
            if (ok) m_host->act([value,add](Simulation &s) { s.changeFlags(value,add); });
        });
    }
    auto *ranks = menu.addMenu(tr("切换阵营 / 调整 Rank"));
    ranks->setEnabled(!m_sim.ranks.isEmpty());
    for (auto [path,value] : std::as_const(m_sim.ranks).asKeyValueRange())
        ranks->addAction(path + " · " + QString::number(value),this,[this,id=path]{
            bool ok;
            int delta = QInputDialog::getInt(this,tr("切换到 ") + id,tr("Rank 增减值（可为负数）"),0,-100000,100000,1,&ok);
            if (ok) m_host->act([id,delta](Simulation &s) { s.faction = id; s.changeRank(id,delta); });
        });
    menu.exec(QCursor::pos());
}

void PreviewPanel::paintState()
{
    m_next->setEnabled(m_sim.scheduled() && !m_sim.stopped);
    m_complete->setEnabled(!m_sim.mission.isEmpty() && !m_sim.stopped);
    m_clock->setText(m_sim.stopped ? tr("暂停") : timeText(m_sim.now));
    m_clock->setToolTip(m_clock->text());
    m_tree->clear();
    auto add = [&](QTreeWidgetItem *parent,QString text,ElementRef ref=ElementRef{}) {
        auto *item = new QTreeWidgetItem(parent ? parent : m_tree->invisibleRootItem(),{text.simplified()});
        item->setToolTip(0,(text+"\n"+ref.path).toHtmlEscaped());
        if (ref.id >= 0) {
            item->setData(0,Qt::UserRole,ref.path);
            item->setData(0,Qt::UserRole+1,ref.id);
        }
        return item;
    };
    auto group = [&](QString text) {
        auto *item = add(nullptr,text);
        item->setForeground(0,theme::kAccent);
        return item;
    };
    if (!m_sim.index.disk) {add(nullptr,tr("未打开项目")); paintPreview(); return;}
    if (m_sim.stopped && !m_sim.history.isEmpty()) add(nullptr,m_sim.history.last().message);
    if (!m_sim.mission.isEmpty()) add(nullptr,tr("任务   ") + QFileInfo(m_sim.mission).fileName(),{m_sim.mission,0});
    if (!m_sim.music.isEmpty()) add(nullptr,"BGM   " + m_sim.music);
    if (!m_sim.theme.isEmpty()) add(nullptr,tr("主题   ") + m_sim.theme);
    auto flags = m_sim.flags.values();
    flags.sort();
    add(nullptr,"Flags   " + (flags.isEmpty() ? QString("—") : flags.join(", ")));
    if (!m_sim.ranks.isEmpty()) {
        auto *ranks = group(tr("阵营 / Rank"));
        for (auto [id,value] : std::as_const(m_sim.ranks).asKeyValueRange())
            add(ranks,(m_sim.faction == id ? "●  " : "    ") + QFileInfo(id).baseName()+"   "+QString::number(value),{id,0});
        ranks->setExpanded(true);
    }
    if (!m_sim.chat.isEmpty() || !m_sim.contracts.isEmpty()) {
        auto *channels = group("IRC / DHS");
        for (auto [node,msg] : std::as_const(m_sim.chat).asKeyValueRange())
            add(channels,node + "  ·  " + QString::number(msg.size()) + tr(" 条消息"));
        for (auto [node,list] : std::as_const(m_sim.contracts).asKeyValueRange())
            add(channels,node + "  ·  " + QString::number(list.size()) + tr(" 份合约"));
    }
    if (!m_sim.processes.isEmpty()) {
        auto *jobs = group(QString("RAM   %1 / %2 MB").arg(m_sim.usedRam()).arg(m_sim.ramCapacity));
        for (const auto &job : std::as_const(m_sim.processes))
            add(jobs,timeText(job.end)+"   "+job.name+" · "+job.node,job.origin);
        jobs->setExpanded(true);
    }
    auto *delays = group(tr("已挂载   %1").arg(m_sim.pending.size()));
    int i=0;
    for (auto [due,ref] : std::as_const(m_sim.pending).asKeyValueRange()) {
        if (++i > 100) break;
        const auto *e = m_sim.element(ref);
        auto host = e->attributes.value("DelayHost");
        add(delays,timeText(due.first)+"   "+e->tag+(host.isEmpty() ? "" : " · " + host),ref);
    }
    delays->setExpanded(true);
    auto *waiting = group(tr("待触发   %1").arg(m_sim.waiting.size()));
    i=0;
    for (auto ref : std::as_const(m_sim.waiting)) {
        auto *e = m_sim.element(ref);
        add(waiting,e->tag + "  " + e->attributes.values().join(" "),ref)->setData(0,Qt::UserRole+2,i++);
    }
    auto *log = group(tr("事件记录"));
    for (auto it=m_sim.history.crbegin();it!=m_sim.history.crend();++it)
        add(log,timeText(it->time)+"   "+it->message,it->ref);
    log->setExpanded(true);
    paintPreview();
}

void PreviewPanel::refresh()
{
    const int mode = m_mode->currentIndex();
    const auto &idx = m_sim.index;
    const auto last = m_source->currentData().toString();
    m_source->blockSignals(true);
    m_source->clear();
    m_source->setVisible(mode != 0);
    for (auto [path,doc] : idx.files.asKeyValueRange()) {
        if (doc.elements.isEmpty()) continue;
        if ((mode == 1 || mode == 2) && doc.kind == ResourceKind::Computer) {
            bool channel = false;
            for (const auto &e : doc.elements)
                if (e.tag == "IRCDaemon" || e.tag == "DHSDaemon" || e.tag == "missionHubServer" || e.role == Role::Daemon && !e.plugin.isEmpty())
                    channel = true;
            if (mode == 2 || channel) m_source->addItem(doc.elements.first().attributes.value("id") + " · " + path,path);
        } else if (mode == 3 && doc.kind == ResourceKind::Theme) m_source->addItem(path,path);
    }
    if (mode == 4 && idx.disk)
        for (const auto &path : idx.disk->names)
            if (QStringList{"mp3","ogg","wav","flac","png","jpg","jpeg","webp"}.contains(QFileInfo(path).suffix().toLower()))
                m_source->addItem(path,path);
    if (mode == 5 && idx.disk)
        for (const auto &dll : idx.disk->mods.plugins.keys()) m_source->addItem(QFileInfo(dll).fileName(),dll);
    auto position = m_source->findData(last);
    if (position < 0) position = m_source->findData(mode == 4 ? m_sim.music : m_ref.path);
    if (position >= 0) m_source->setCurrentIndex(position);
    m_source->blockSignals(false);
    paintPreview();
}

void PreviewPanel::paintPreview()
{
    const int mode = m_mode->currentIndex();
    const auto &idx = m_sim.index;
    auto path = mode ? m_source->currentData().toString() : m_ref.path;
    auto doc = idx.files.constFind(path);
    const auto *e = m_sim.element({path,mode ? 0 : m_ref.id});
    auto show = [&](QString html){
        m_pages->setCurrentWidget(m_text);
        m_text->setHtml("<body style='font-size:13px;color:" + theme::kText.name() + "'>" + html + "</body>");
    };
    if (!idx.disk) { show(title(tr("未打开项目"))); return; }
    if (mode == 5 && !path.isEmpty()) {
        const auto &mods = idx.disk->mods;
        QString html = title(QFileInfo(path).fileName()) + safe(mods.plugins.value(path));
        for (const auto &entry : mods.entries)
            if (entry.dll == path)
                html += row(entry.kind,entry.name) + "<small style='color:" + theme::kMuted.name() + "'>" +
                    safe((entry.fields.isEmpty() ? entry.type : entry.fields.join(" · ")) + (entry.content.isEmpty() ? QString() : tr(" · 正文 ") + entry.content)) + "</small>";
        show(html);
        return;
    }
    if (mode == 2 && e) {
        m_pages->setCurrentWidget(m_graph);
        m_graph->display(m_sim,path);
        return;
    }
    QString media = mode == 4 ? path : QString();
    if (!mode && e) {
        media = e->links.value("BGM");
        if (media.isEmpty())
            for (const auto &dest : e->links)
                if (dest.endsWith(".png",Qt::CaseInsensitive) || dest.endsWith(".jpg",Qt::CaseInsensitive)) {media=dest; break;}
        if (e->links.contains("ThemePathOrName") || e->links.contains("themePath") || e->tag == "StartingTheme") {
            auto target = e->links.value("ThemePathOrName", e->links.value("themePath",idx.disk->names.value(e->text.toCaseFolded())));
            if (idx.files.contains(target)) {path=target; doc=idx.files.constFind(path); e=m_sim.element({path,0});}
        }
    }
    if (!media.isEmpty() && idx.disk->names.value(media.toCaseFolded()) == media) {
        const auto full = QDir(m_root).filePath(media);
        if (m_mediaPath != full || !m_media) {
            if (m_media) {m_pages->removeWidget(m_media); m_media->deleteLater();}
            m_mediaPath = full;
            const auto mime = media.endsWith(".ogg",Qt::CaseInsensitive) ? QString("audio/ogg") :
                QMimeDatabase().mimeTypeForFile(full,QMimeDatabase::MatchExtension).name();
            m_media = makePreview(full,{},mime);
            m_pages->addWidget(m_media);
        }
        m_pages->setCurrentWidget(m_media);
        return;
    }
    if (!e || doc == idx.files.end()) {
        show(title(mode ? tr("没有匹配的资源") : tr("资源预览")) + (mode ? "" : tr("选中画布节点、调用表条目或源码元素，也可从上方切换预览类型。")));
        return;
    }
    QString html = title(e->tag) + safe(path);
    if (!e->plugin.isEmpty()) {
        html += row("PF",e->plugin);
        if (!e->customFields.isEmpty()) html += row(tr("声明字段"),e->customFields.join(" · "));
    }
    for (auto [key,v] : e->attributes.asKeyValueRange()) html += row(key,v);
    if (!e->text.isEmpty()) html += row(e->contentField.isEmpty() ? tr("内容") : tr("正文 · ") + e->contentField,e->text);
    if (!e->portSummary.isEmpty()) html += title(tr("PF 端口")) + safe(e->portSummary.join("  /  "));
    if (doc->kind == ResourceKind::Theme) {
        html += title(tr("主题配色"));
        static const QRegularExpression rgb(R"(^\s*(\d{1,3})[, ]+\s*(\d{1,3})[, ]+\s*(\d{1,3}))");
        for (const auto &color : doc->elements) {
            if (color.parent < 0) continue;
            auto match = rgb.match(color.text);
            QColor value;
            if (match.hasMatch()) {
                int r=match.captured(1).toInt(),g=match.captured(2).toInt(),b=match.captured(3).toInt();
                if (qMax(r,qMax(g,b))<=255) value=QColor(r,g,b);
            } else if (color.text.startsWith('#')) value=QColor(color.text);
            if (value.isValid())
                html += "<p style='margin:4px'><span style='background-color:" + value.name() + "'>&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;</span>  " +
                    safe(color.tag) + "  " + value.name() + "</p>";
            else if (!color.text.isEmpty()) html += row(color.tag,color.text);
        }
    }
    auto channel = doc;
    if (e->tag == "AddIRCMessage" || e->tag == "AddMissionToHubServer")
        channel = idx.files.constFind(e->links.value("TargetComp"));
    if (channel != idx.files.end() && channel->kind == ResourceKind::Computer && !channel->elements.isEmpty()) {
        const auto id = channel->elements.first().attributes.value("id").toCaseFolded();
        for (const auto &event : channel->elements) {
            const auto &a = event.attributes;
            if (event.tag == "IRCDaemon" || event.tag == "DHSDaemon" || event.tag == "missionHubServer")
                html += title(a.value("name",a.value("groupName",event.tag)));
            else if (event.tag == "user" || event.tag == "agent")
                html += row(event.tag,a.value("name"));
            else if (event.tag == "post") html += row(a.value("user"),event.text);
            else if (!event.plugin.isEmpty()) html += row("PF · " + event.tag,event.plugin);
            for (auto [attr,target] : event.links.asKeyValueRange())
                if (attr.startsWith("missionFolderPath")) html += row(tr("任务"),target);
        }
        if (m_sim.chat.contains(id) || m_sim.contracts.contains(id)) html += title(tr("模拟变更"));
        for (const auto &message : m_sim.chat.value(id)) html += row("IRC",message);
        for (const auto &contract : m_sim.contracts.value(id)) html += row("DHS",contract);
    }
    if (doc->kind == ResourceKind::Faction) {
        html += row(tr("当前 Rank"),QString::number(m_sim.ranks.value(path)));
        for (const auto &item : doc->elements)
            if (item.role == Role::Trigger)
                html += row("Rank ≥ " + item.attributes.value("ValueRequired"),item.attributes.value("Flags"));
    }
    if (doc->kind == ResourceKind::HackScript) {
        double t=0;
        for (const auto &step : doc->elements) {
            if (step.role != Role::Script) continue;
            html += row(timeText(t),step.tag+" "+step.text);
            t+=step.delay;
            if (html.size()>32000) break;
        }
    }
    if (!e->target.isEmpty()) {
        html += title("→ " + e->target);
        auto target = idx.files.constFind(e->target);
        if (target != idx.files.end())
            html += "<pre>" + target->source.left(1600).toHtmlEscaped() + "</pre>";
    }
    for (auto [field,dest] : e->links.asKeyValueRange()) html += row(field,dest);
    show(html);
}
}
