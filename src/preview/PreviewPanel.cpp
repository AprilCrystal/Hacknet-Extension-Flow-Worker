#include "PreviewPanel.h"
#include "ui/FileTabs.h"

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
QString title(QString s) { return "<p style='color:#e5ad63'><b>" + safe(s) + "</b></p>"; }
QString row(QString a, QString b) {
    return "<p style='margin:4px 0'><span style='color:#91b9d2'>" + safe(a) + "</span>  " + safe(b) + "</p>";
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
        setBackgroundBrush(QColor("#191b1e"));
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
                if (auto dst = e.links.value("target"); !dst.isEmpty()) peers[dst] = e.tag == "positionNear" ? "邻近" : "→";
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
            auto color = sim.hidden.contains(id.toCaseFolded()) ? QColor("#8a8b8c") :
                sim.shown.contains(id.toCaseFolded()) ? QColor("#89d2a0") :
                QColor(center ? "#e5ad63" : "#85bde1");
            auto *circle = scene()->addEllipse(QRectF(pos-QPointF(8,8),QSizeF(16,16)), QPen(color,2), QColor("#20262d"));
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
            scene()->addLine(QLineF({},pos),QPen(QColor("#536779"),1,relation=="邻近"? Qt::DotLine:Qt::SolidLine));
            auto *mark = scene()->addSimpleText(relation);
            mark->setBrush(QColor("#9cbdce"));
            mark->setPos(pos*0.56);
            if (relation != "邻近") mark->setRotation(angle*180/3.14159265);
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

PreviewPanel::PreviewPanel(FileTabs *tabs, QTabWidget *inspector, QTreeWidget *delays)
    : m_tabs(tabs), m_inspector(inspector)
{
    setObjectName("resourcePreview");
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(8,8,8,8);
    layout->setSpacing(6);
    m_mode = combo(layout,"previewMode");
    m_mode->addItems({"跟随选中项","IRC / DHS","节点地图","主题","BGM / 图片","PF / Mod"});
    m_source = combo(layout,"previewResource");
    m_pages = new QStackedWidget;
    layout->addWidget(m_pages);
    m_text = new QTextBrowser;
    m_text->setOpenLinks(false);
    m_text->setObjectName("resourceDetail");
    m_text->setMinimumSize(20,20);
    m_pages->addWidget(m_text);
    m_graph = new NodeGraph(tabs);
    m_graph->setToolTip("节点邻域 · 滚轮缩放，拖动平移，双击定位源码");
    m_pages->addWidget(m_graph);
    connect(m_mode,&QComboBox::currentIndexChanged,this,&PreviewPanel::refresh);
    connect(m_source,&QComboBox::currentIndexChanged,this,&PreviewPanel::paintPreview);
    m_state = new QTabWidget;
    auto *state = new QWidget;
    auto *v = new QVBoxLayout(state);
    v->setContentsMargins(6,4,6,4);
    v->setSpacing(4);
    auto *bar = new QHBoxLayout;
    bar->setSpacing(4);
    v->addLayout(bar);
    m_clock = new QLabel;
    m_clock->setMinimumWidth(40);
    m_clock->setStyleSheet("color:#e9bb80; padding-left:2px;");
    m_clock->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    bar->addWidget(m_clock,1);
    m_next = button(bar,"下一刻","simulationNext");
    m_complete = button(bar,"完成任务","simulationComplete");
    auto *adjust = button(bar,"调整","simulationAdjust");
    auto *reset = button(bar,"重置","simulationReset");
    for (auto *b : {m_next,m_complete,adjust,reset})
        b->setStyleSheet("QToolButton { background:#303337; border:1px solid #42464c; padding:3px 4px; }"
                         "QToolButton:hover { background:#40464e; } QToolButton:focus { border-color:#e5ad63; }"
                         "QToolButton:disabled { background:#27292d; color:#898f97; border-color:#32353b; }");
    m_tree = new QTreeWidget;
    m_tree->setObjectName("simulationState");
    m_tree->setHeaderHidden(true);
    m_tree->setIndentation(12);
    m_tree->setMinimumSize(20,20);
    m_tree->setToolTip("双击待触发条件可手动满足，双击事件可定位源码。");
    v->addWidget(m_tree,1);
    m_state->addTab(state,"模拟");
    m_state->addTab(delays,"延迟动作");
    connect(m_next,&QToolButton::clicked,this,[this]{m_sim.advance(); paintState();});
    connect(m_complete,&QToolButton::clicked,this,[this]{m_sim.complete(); paintState();});
    connect(adjust,&QToolButton::clicked,this,&PreviewPanel::modify);
    connect(reset,&QToolButton::clicked,this,[this]{m_sim.reset(m_tabs->index()); paintState();});
    connect(m_tree,&QTreeWidget::itemActivated,this,[this](QTreeWidgetItem *item){
        if (item->data(0,Qt::UserRole+2).isValid()) {
            m_sim.fire(item->data(0,Qt::UserRole+2).toInt());
            paintState();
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
        m_sim.reset({});
        refresh();
        paintState();
    });
    connect(tabs,&FileTabs::indexChanged,this,[this]{
        const auto &idx = m_tabs->index();
        bool changed = idx.disk != m_sim.index.disk || idx.files.size() != m_sim.index.files.size();
        if (!changed) {
            for (auto [path,doc] : idx.files.asKeyValueRange()) {
                auto old = m_sim.index.files.constFind(path);
                if (old == m_sim.index.files.end() || old->source != doc.source || old->malformed != doc.malformed) {
                    changed = true;
                    break;
                }
            }
        }
        if (changed) {
            m_sim.reset(idx);
            refresh();
            paintState();
        }
    });
    connect(tabs,&FileTabs::elementPicked,this,&PreviewPanel::select);
    connect(tabs,&FileTabs::caretMoved,this,&PreviewPanel::select);
    connect(tabs,&FileTabs::nodeMenu,this,[this](QMenu *menu,ElementRef ref){
        const auto *e = m_sim.element(ref);
        if (!e) return;
        menu->addAction("预览此项",this,[this,ref] {
            m_ref = ref;
            m_mode->setCurrentIndex(0);
            m_inspector->setCurrentWidget(this);
            paintPreview();
        });
        if (!ref.id || e->role == Role::Condition || e->role == Role::Action ||
            e->role == Role::Command || e->role == Role::Trigger)
            menu->addAction("在模拟中触发",this,[this,ref]{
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
    m_sim.simulate(m_ref);
    paintState();
}

void PreviewPanel::modify()
{
    QMenu menu(this);
    menu.addAction("触发选中项",this,&PreviewPanel::applySelection);
    if (m_tabs->pathfinder())
        menu.addAction("PF · 重置并跳过 StartingActions（模拟读档）",this,[this]{
            m_sim.reset(m_tabs->index(),true);
            paintState();
        });
    auto *conditions = menu.addMenu("手动满足条件");
    conditions->setEnabled(!m_sim.waiting.isEmpty());
    for (int i=0;i<m_sim.waiting.size();++i) {
        auto ref = m_sim.waiting.at(i);
        auto e = m_sim.element(ref);
        if (e) conditions->addAction(e->tag + " · " + e->attributes.values().join(" ") + " · " +
                                     QFileInfo(ref.path).fileName(),this,[this,i]{m_sim.fire(i); paintState();});
    }
    for (bool add : {true,false}) {
        auto text = add ? "添加 Flags" : "移除 Flags";
        menu.addAction(text,this,[this,text,add]{
            bool ok;
            auto value = QInputDialog::getText(this,text,"多个标记用逗号分隔",QLineEdit::Normal,{},&ok);
            if (ok) {m_sim.changeFlags(value,add); paintState();}
        });
    }
    auto *ranks = menu.addMenu("切换阵营 / 调整 Rank");
    ranks->setEnabled(!m_sim.ranks.isEmpty());
    for (auto [path,value] : std::as_const(m_sim.ranks).asKeyValueRange())
        ranks->addAction(path + " · " + QString::number(value),this,[this,id=path]{
            bool ok;
            int delta = QInputDialog::getInt(this,"切换到 " + id,"Rank 增减值（可为负数）",0,-100000,100000,1,&ok);
            if (ok) { m_sim.faction = id; m_sim.changeRank(id,delta); paintState(); }
        });
    menu.exec(QCursor::pos());
}

void PreviewPanel::paintState()
{
    m_next->setEnabled(!m_sim.pending.isEmpty() && !m_sim.stopped);
    m_complete->setEnabled(!m_sim.mission.isEmpty() && !m_sim.stopped);
    m_clock->setText(m_sim.stopped ? "暂停" : timeText(m_sim.now));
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
        item->setForeground(0,QColor("#e5ad63"));
        return item;
    };
    if (!m_sim.index.disk) {add(nullptr,"未打开项目"); paintPreview(); return;}
    if (m_sim.stopped && !m_sim.history.isEmpty()) add(nullptr,m_sim.history.last().message);
    if (!m_sim.mission.isEmpty()) add(nullptr,"任务   " + QFileInfo(m_sim.mission).fileName(),{m_sim.mission,0});
    if (!m_sim.music.isEmpty()) add(nullptr,"BGM   " + m_sim.music);
    if (!m_sim.theme.isEmpty()) add(nullptr,"主题   " + m_sim.theme);
    auto flags = m_sim.flags.values();
    flags.sort();
    add(nullptr,"Flags   " + (flags.isEmpty() ? QString("—") : flags.join(", ")));
    if (!m_sim.ranks.isEmpty()) {
        auto *ranks = group("阵营 / Rank");
        for (auto [id,value] : std::as_const(m_sim.ranks).asKeyValueRange())
            add(ranks,(m_sim.faction == id ? "●  " : "    ") + QFileInfo(id).baseName()+"   "+QString::number(value),{id,0});
        ranks->setExpanded(true);
    }
    if (!m_sim.chat.isEmpty() || !m_sim.contracts.isEmpty()) {
        auto *channels = group("IRC / DHS");
        for (auto [node,msg] : std::as_const(m_sim.chat).asKeyValueRange())
            add(channels,node + "  ·  " + QString::number(msg.size()) + " 条消息");
        for (auto [node,list] : std::as_const(m_sim.contracts).asKeyValueRange())
            add(channels,node + "  ·  " + QString::number(list.size()) + " 份合约");
    }
    auto *delays = group(QString("已挂载   %1").arg(m_sim.pending.size()));
    int i=0;
    for (auto [due,ref] : std::as_const(m_sim.pending).asKeyValueRange()) {
        if (++i > 100) break;
        const auto *e = m_sim.element(ref);
        auto host = e->attributes.value("DelayHost");
        add(delays,timeText(due.first)+"   "+e->tag+(host.isEmpty() ? "" : " · " + host),ref);
    }
    delays->setExpanded(true);
    auto *waiting = group(QString("待触发   %1").arg(m_sim.waiting.size()));
    i=0;
    for (auto ref : std::as_const(m_sim.waiting)) {
        auto *e = m_sim.element(ref);
        add(waiting,e->tag + "  " + e->attributes.values().join(" "),ref)->setData(0,Qt::UserRole+2,i++);
    }
    auto *log = group("事件记录");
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
        m_text->setHtml("<body style='font-size:13px;color:#d5d7da'>" + html + "</body>");
    };
    if (!idx.disk) { show(title("未打开项目")); return; }
    if (mode == 5 && !path.isEmpty()) {
        const auto &mods = idx.disk->mods;
        QString html = title(QFileInfo(path).fileName()) + safe(mods.plugins.value(path));
        for (const auto &entry : mods.entries)
            if (entry.dll == path)
                html += row(entry.kind,entry.name) + "<small style='color:#a3a8ad'>" +
                    safe((entry.fields.isEmpty() ? entry.type : entry.fields.join(" · ")) + (entry.content.isEmpty() ? QString() : " · 正文 " + entry.content)) + "</small>";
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
        show(title(mode ? "没有匹配的资源" : "资源预览") + (mode ? "" : "选中画布节点、调用表条目或源码元素，也可从上方切换预览类型。"));
        return;
    }
    QString html = title(e->tag) + safe(path);
    if (!e->plugin.isEmpty()) {
        html += row("PF",e->plugin);
        if (!e->customFields.isEmpty()) html += row("声明字段",e->customFields.join(" · "));
    }
    for (auto [key,v] : e->attributes.asKeyValueRange()) html += row(key,v);
    if (!e->text.isEmpty()) html += row(e->contentField.isEmpty() ? QString("内容") : "正文 · " + e->contentField,e->text);
    if (!e->portSummary.isEmpty()) html += title("PF 端口") + safe(e->portSummary.join("  /  "));
    if (doc->kind == ResourceKind::Theme) {
        html += title("主题配色");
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
                if (attr.startsWith("missionFolderPath")) html += row("任务",target);
        }
        if (m_sim.chat.contains(id) || m_sim.contracts.contains(id)) html += title("模拟变更");
        for (const auto &message : m_sim.chat.value(id)) html += row("IRC",message);
        for (const auto &contract : m_sim.contracts.value(id)) html += row("DHS",contract);
    }
    if (doc->kind == ResourceKind::Faction) {
        html += row("当前 Rank",QString::number(m_sim.ranks.value(path)));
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
