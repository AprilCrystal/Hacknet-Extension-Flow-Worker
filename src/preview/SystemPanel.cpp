#include "SystemPanel.h"
#include "SimulationHost.h"
#include "ui/FileTabs.h"
#include "GameLook.h"
#include <QPainter>
#include <QTabWidget>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QSplitter>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QFontDatabase>
#include <QKeyEvent>
#include <QScrollBar>
#include <QStyle>

namespace hefw {
namespace {
// 进度与 RAM 条只读模拟时钟。暂停、重放与切换标签时不启动独立计时器。
class Meter final : public QWidget
{
    SimulationHost *host;
public:
    explicit Meter(SimulationHost *h) : host(h)
    {
        setObjectName("nodeRam");
        setFixedHeight(48);
        connect(h,&SimulationHost::ticked,this,[this]{ if (!host->sim.processes.isEmpty()) update(); });
    }
    void paintEvent(QPaintEvent *) override
    {
        const auto &sim = host->sim;
        const auto look = GameLook::of(sim);
        QPainter p(this);
        p.fillRect(rect(),look.panel);
        auto font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
        font.setPixelSize(13);
        font.setWeight(QFont::DemiBold);
        p.setFont(font);
        const auto &jobs = sim.processes;
        const int room = qMax(0,width()-16);
        p.setPen(look.text);
        const auto total = QString("RAM %1 / %2 MB").arg(sim.usedRam()).arg(sim.ramCapacity);
        p.drawText(QRect(8,1,room,23),Qt::AlignVCenter,total);
        if (!jobs.isEmpty()) {
            const auto &j = jobs.first();
            const auto task = j.name + QString(" %1%").arg(int(100*(sim.now-j.start)/(j.end-j.start)));
            const int rest = room-p.fontMetrics().horizontalAdvance(total)-8;
            p.drawText(QRect(8,1,room,23),Qt::AlignRight|Qt::AlignVCenter,
                       p.fontMetrics().elidedText(task,Qt::ElideMiddle,qMax(0,rest)));
        }
        p.fillRect(8,28,room,12,look.solid);
        double x = 8;
        for (const auto &job : jobs) {
            const auto color = (job.pid%2) ? look.highlight.lighter(135) : look.self;
            const double w = double(room)*job.ram/sim.ramCapacity;
            const double ratio = qBound(0.,(sim.now-job.start)/(job.end-job.start),1.);
            p.fillRect(QRectF(x,28,w-1,12),color.darker(210));
            p.fillRect(QRectF(x,28,(w-1)*ratio,12),color);
            p.fillRect(QRectF(x+(w-2)*ratio,26,2,16),look.text);
            x += w;
        }
        for (int i=1;i<32;++i) p.fillRect(8+room*i/32,28,1,12,look.panel);
    }
};

class Prompt final : public QLineEdit
{
public:
    SimulationHost *source = nullptr;
    QStringList candidates;
    int selected = 0;
    bool event(QEvent *e) override
    {
        if (e->type() == QEvent::KeyPress) {
            auto *key = static_cast<QKeyEvent *>(e);
            if ((key->key()==Qt::Key_Tab || key->key()==Qt::Key_Backtab)
                && !(key->modifiers() & ~Qt::ShiftModifier) && source && !text().isEmpty()
                && cursorPosition()==text().size() && !hasSelectedText()) {
                const bool back = key->key()==Qt::Key_Backtab || key->modifiers().testFlag(Qt::ShiftModifier);
                if (candidates.isEmpty() || candidates.at(selected)!=text()) {
                    candidates = source->sim.completions(text());
                    selected = back ? candidates.size()-1 : 0;
                } else {
                    selected = (selected + (back ? -1 : 1) + candidates.size()) % candidates.size();
                }
                if (!candidates.isEmpty()) {
                    setText(candidates.at(selected));
                    return true;
                }
            } else if (key->key()!=Qt::Key_Shift) {
                candidates.clear();
            }
        }
        return QLineEdit::event(e);
    }

    QStringList history;
    int cursor = 0;
    void keyPressEvent(QKeyEvent *event) override
    {
        if (event->key() == Qt::Key_Up || event->key() == Qt::Key_Down) {
            cursor = qBound(0, cursor + (event->key()==Qt::Key_Up ? -1 : 1), int(history.size()));
            setText(history.value(cursor));
        } else QLineEdit::keyPressEvent(event);
    }
};
}

SystemPanel::SystemPanel(FileTabs *tabs, SimulationHost *session) : host(session)
{
    setObjectName("gameSystem");
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(8,8,8,8);
    layout->setSpacing(6);
    auto *tools = new QHBoxLayout;
    title = new QLabel;
    title->setTextFormat(Qt::PlainText);
    title->setMinimumWidth(0);
    title->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    tools->addWidget(title,1);
    auto button = [&](QString text, QString name) {
        auto *b = new QToolButton;
        b->setText(text);
        b->setObjectName(name);
        tools->addWidget(b);
        return b;
    };
    connect(button(tr("扫描"),"nodeScan"),&QToolButton::clicked,this,[this]{ run("scan"); });
    connect(button(tr("端口"),"nodeProbe"),&QToolButton::clicked,this,[this]{ run("probe"); });
    analyse = button(tr("分析"),"nodeAnalyse");
    connect(analyse,&QToolButton::clicked,this,[this] {
        const auto path = selected();
        if (path.isEmpty()) return;
        run(path.startsWith("/bin/") && path.endsWith(".exe",Qt::CaseInsensitive)
            ? path.section('/',-1) : "TraceFile.exe " + path);
    });
    source = button(tr("源码"),"nodeFileSource");
    connect(source,&QToolButton::clicked,this,[this,tabs] {
        const auto ref = host->sim.volumes.value(node).value(selected()).origin;
        if (ref.id >= 0) tabs->locate(ref);
    });
    layout->addLayout(tools);
    meter = new Meter(host);
    layout->addWidget(meter);
    auto *split = new QSplitter(Qt::Vertical);
    split->setChildrenCollapsible(false);
    layout->addWidget(split,1);
    auto *files = new QSplitter;
    tree = new QTreeWidget;
    tree->setObjectName("nodeFiles");
    tree->setHeaderHidden(true);
    tree->setMinimumWidth(64);
    tree->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    tree->header()->setStretchLastSection(false);
    tree->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    tree->setIndentation(13);
    tree->setUniformRowHeights(true);
    tree->setAccessibleName(tr("虚拟文件系统"));
    files->addWidget(tree);
    const auto mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    auto editor = [&](const QString &name) {
        auto *text = new QPlainTextEdit;
        text->setReadOnly(true);
        text->setFont(mono);
        text->setObjectName(name);
        text->setMinimumSize(60,60);
        text->setFrameShape(QFrame::NoFrame);
        return text;
    };
    body = editor("nodeFileText");
    files->addWidget(body);
    files->setSizes({160,270});
    views = new QTabWidget;
    views->setObjectName("nodeViews");
    views->setDocumentMode(true);
    views->addTab(files,tr("文件"));
    auto table = [&](QString name,QStringList columns) {
        auto *items = new QTreeWidget;
        items->setObjectName(name);
        items->setHeaderLabels(columns);
        items->setRootIsDecorated(false);
        items->setAlternatingRowColors(false);
        items->header()->setSectionResizeMode(0,QHeaderView::ResizeToContents);
        return items;
    };
    services = table("nodeDaemons",{tr("服务"),tr("名称")});
    services->setIconSize({28,28});
    services->setToolTip(tr("双击打开节点服务"));
    views->addTab(services,"Daemon");
    connect(services,&QTreeWidget::itemActivated,this,[this](QTreeWidgetItem *item) {
        if (openService) openService(item->data(0,Qt::UserRole).toInt());
    });
    auto *processPage = new QWidget;
    auto *pv = new QVBoxLayout(processPage);
    pv->setContentsMargins(2,4,2,2);
    jobs = table("nodeProcesses",{"PID",tr("程序"),"MB",tr("剩余")});
    jobs->setColumnWidth(1,130);
    jobs->setColumnWidth(2,50);
    pv->addWidget(jobs);
    auto *row = new QHBoxLayout;
    auto control = [&](QString label,QString cmd) {
        auto *b = new QToolButton;
        b->setText(label);
        row->addWidget(b);
        connect(b,&QToolButton::clicked,this,[this,cmd] {
            if (cmd=="kill") {
                if (jobs->currentItem()) run("kill "+jobs->currentItem()->text(0));
            } else run(cmd);
        });
    };
    control(tr("内存分析"),"MemView.exe");
    control(tr("链路"),"LinkScan.exe");
    control(tr("停止"),"kill");
    row->addStretch();
    pv->addLayout(row);
    views->addTab(processPage,tr("进程"));
    clues = table("nodeClues",{tr("节点"),tr("线索来源")});
    clues->setToolTip(tr("双击连接线索指向的节点"));
    views->addTab(clues,tr("线索"));
    connect(clues,&QTreeWidget::itemActivated,this,[this](QTreeWidgetItem *item) {
        run("connect "+item->text(0));
        views->setCurrentIndex(0);
    });
    connect(views,&QTabWidget::currentChanged,this,[this](int page) {
        analyse->setVisible(page==0);
        source->setVisible(page==0);
    });
    connect(host,&SimulationHost::ticked,this,[this] {
        if (jobs->isVisible() && !host->sim.processes.isEmpty()) showProcesses();
    });
    split->addWidget(views);
    output = editor("nodeConsole");
    output->setMaximumBlockCount(1500);
    output->setPlaceholderText(tr("模拟终端 · 输入 help 查看命令，不访问本机"));
    split->addWidget(output);
    split->setSizes({260,160});
    auto *prompt = new Prompt;
    prompt->source = host;
    input = prompt;
    input->setObjectName("nodeCommand");
    input->setFont(mono);
    input->setClearButtonEnabled(true);
    layout->addWidget(input);
    connect(input,&QLineEdit::returnPressed,this,[this,prompt] {
        const auto line = input->text().trimmed();
        if (line.isEmpty()) return;
        if (prompt->history.isEmpty() || prompt->history.last()!=line) prompt->history << line;
        if (prompt->history.size()>100) prompt->history.removeFirst();
        prompt->cursor = prompt->history.size();
        input->clear();
        run(line);
    });
    connect(tree,&QTreeWidget::currentItemChanged,this,[this]{ showFile(); });
    connect(host,&SimulationHost::reloaded,this,[this,prompt] {
        generation = -1;
        if (!host->sim.index.disk) {
            prompt->history.clear();
            prompt->cursor = 0;
            input->clear();
        }
    });
}

void SystemPanel::run(const QString &line)
{
    host->command(line);
    input->setFocus();
}

QString SystemPanel::selected() const
{
    return tree->currentItem() ? tree->currentItem()->data(0,Qt::UserRole).toString() : QString();
}

void SystemPanel::showFile()
{
    const auto path = selected();
    const auto file = host->sim.volumes.value(node).value(path);
    source->setEnabled(file.origin.id >= 0);
    analyse->setEnabled(!path.isEmpty() && !file.sealed && !host->sim.stopped);
    analyse->setText(path.startsWith("/bin/") && path.endsWith(".exe",Qt::CaseInsensitive) ? tr("运行") : tr("分析"));
    body->setToolTip(path);
    body->setPlainText(path.isEmpty() ? QString() : file.sealed ? tr("加密文件") : file.text);
    body->setPlaceholderText(path.isEmpty() ? tr("选择文件查看内容") : tr("没有文本内容"));
}

void SystemPanel::showProcesses()
{
    const auto &sim = host->sim;
    while (jobs->topLevelItemCount()>sim.processes.size()) delete jobs->takeTopLevelItem(jobs->topLevelItemCount()-1);
    for (int i=0;i<sim.processes.size();++i) {
        const auto &job = sim.processes.at(i);
        auto *item = jobs->topLevelItem(i);
        if (!item) item = new QTreeWidgetItem(jobs);
        item->setText(0,QString::number(job.pid));
        item->setText(1,job.name);
        item->setText(2,QString::number(job.ram));
        item->setText(3,QString::number(qMax(0.,job.end-sim.now),'f',1)+" s");
        item->setToolTip(1,(job.node+" · "+job.input).toHtmlEscaped());
    }
    views->setTabText(2,tr("进程")+" "+QString::number(sim.processes.size()));
}

void SystemPanel::showServices()
{
    services->clear();
    const auto &sim = host->sim;
    const auto look = GameLook::of(sim);
    const auto doc = sim.index.files.value(sim.index.computers.value(node));
    for (const auto &e : doc.elements) {
        if (e.parent!=0 || !(e.role==Role::Daemon || e.tag.endsWith("Daemon") || e.tag.endsWith("Server") ||
            e.tag=="messageBoard" || e.tag=="PorthackHeart")) continue;
        auto name = e.attributes.value("name",e.attributes.value("groupName",e.attributes.value("Name",e.attributes.value("serviceName"))));
        if (!e.plugin.isEmpty()) name += " · " + e.plugin;
        auto *item = new QTreeWidgetItem(services,QStringList{e.tag,name});
        item->setData(0,Qt::UserRole,e.ordinal);
        QPixmap icon(56,56);
        icon.setDevicePixelRatio(2);
        icon.fill(Qt::transparent);
        QPainter p(&icon);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(e.plugin.isEmpty()?look.highlight.lighter(140):look.self,1.5));
        if (e.tag.contains("IRC") || e.tag.contains("DHS")) {
            p.drawRoundedRect(3,4,22,16,3,3);
            p.drawPolyline(QPolygonF{{7,20},{7,24},{12,20}});
            for (int x:{9,14,19}) p.drawEllipse(QPoint(x,12),1,1);
        } else if (e.tag.contains("Web")) {
            p.drawEllipse(3,3,22,22);
            p.drawEllipse(9,3,10,22);
            p.drawLine(3,14,25,14);
        } else {
            for (int y:{5,15}) {
                p.drawRoundedRect(3,y,22,8,2,2);
                p.drawLine(7,y+4,11,y+4);
                p.drawPoint(21,y+4);
            }
        }
        p.end();
        item->setIcon(0,icon);
    }
    views->setTabText(1,"Daemon "+QString::number(services->topLevelItemCount()));
}

void SystemPanel::refresh()
{
    const auto &sim = host->sim;
    const auto id = sim.currentNode();
    title->setText(id + "   " + sim.network.nodes.value(id).ip);
    title->setToolTip(title->text());
    input->setPlaceholderText(id + ":" + sim.cwd + " > help");
    input->setEnabled(sim.index.disk && !sim.stopped);
    const auto log = sim.console.join('\n');
    if (output->toPlainText()!=log) {
        output->setPlainText(log);
        output->verticalScrollBar()->setValue(output->verticalScrollBar()->maximum());
    }
    meter->update();
    showProcesses();
    if (generation < 0 || clues->topLevelItemCount()!=sim.clues.size()) {
        clues->clear();
        for (const auto &c : sim.clues) {
            auto *item = new QTreeWidgetItem(clues,QStringList{c.node,c.from+" · "+c.path});
            item->setToolTip(1,c.origin.path.toHtmlEscaped());
        }
        views->setTabText(3,tr("线索")+" "+QString::number(sim.clues.size()));
    }
    if (node == id && generation == sim.filesRevision) return;
    const auto keep = node == id ? selected() : QString();
    node = id;
    generation = sim.filesRevision;
    showServices();
    QSignalBlocker guard(tree);
    tree->clear();
    QMap<QString,QTreeWidgetItem *> dirs;
    auto folder = [&](const QString &dir) {
        auto *parent = tree->invisibleRootItem();
        QString key;
        for (const auto &part : dir.split('/',Qt::SkipEmptyParts)) {
            key += "/" + part;
            if (!dirs.contains(key)) {
                auto *item = new QTreeWidgetItem(parent,QStringList{part});
                item->setIcon(0,style()->standardIcon(QStyle::SP_DirIcon));
                dirs.insert(key,item);
            }
            parent = dirs.value(key);
        }
        return parent;
    };
    for (const auto &dir : {"bin","home","log","sys"}) folder(dir);
    const auto disk = sim.volumes.value(node);
    QTreeWidgetItem *first = nullptr;
    for (const auto &[path,file] : disk.asKeyValueRange()) {
        auto *item = new QTreeWidgetItem(folder(path.section('/',0,-2)),QStringList{path.section('/',-1)});
        item->setData(0,Qt::UserRole,path);
        item->setToolTip(0,path.toHtmlEscaped());
        item->setIcon(0,style()->standardIcon(QStyle::SP_FileIcon));
        if (!first || path == keep) first = item;
    }
    if (first) {
        for (auto *p = first->parent(); p; p=p->parent()) p->setExpanded(true);
        tree->setCurrentItem(first);
    }
    showFile();
}
}
