#include "SystemPanel.h"
#include "SimulationHost.h"
#include "ui/FileTabs.h"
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
class Prompt final : public QLineEdit
{
public:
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
    source = button(tr("源码"),"nodeFileSource");
    connect(source,&QToolButton::clicked,this,[this,tabs] {
        const auto ref = host->sim.volumes.value(node).value(selected()).origin;
        if (ref.id >= 0) tabs->locate(ref);
    });
    layout->addLayout(tools);
    auto *split = new QSplitter(Qt::Vertical);
    split->setChildrenCollapsible(false);
    layout->addWidget(split,1);
    auto *files = new QSplitter;
    tree = new QTreeWidget;
    tree->setObjectName("nodeFiles");
    tree->setHeaderHidden(true);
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
    split->addWidget(files);
    output = editor("nodeConsole");
    output->setMaximumBlockCount(1500);
    output->setPlaceholderText(tr("模拟终端 · 输入 help 查看命令，不访问本机"));
    split->addWidget(output);
    split->setSizes({260,160});
    auto *prompt = new Prompt;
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
    host->act([line](Simulation &s){s.command(line);});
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
    body->setToolTip(path);
    body->setPlainText(path.isEmpty() ? QString() : file.sealed ? tr("加密文件") : file.text);
    body->setPlaceholderText(path.isEmpty() ? tr("选择文件查看内容") : tr("没有文本内容"));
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
    if (node == id && generation == sim.filesRevision) return;
    const auto keep = node == id ? selected() : QString();
    node = id;
    generation = sim.filesRevision;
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
