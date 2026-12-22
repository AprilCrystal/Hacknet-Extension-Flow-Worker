#include "GameTestPanel.h"
#include "GameTestDialog.h"
#include "Theme.h"
#include <QCursor>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QScrollBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

namespace hefw {

GameTestPanel::GameTestPanel(FileTabs *tabs, GameTest *test, QWidget *parent) : QWidget(parent), m_tabs(tabs), m_test(test)
{
    setObjectName("gameTestPanel");
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(8,6,8,4);
    layout->setSpacing(4);
    auto label = [this](const char *name, const char *role) {
        auto *item = new QLabel;
        item->setObjectName(name);
        item->setTextFormat(Qt::PlainText);
        item->setProperty("role",role);
        // 长文字不撑宽面板。
        item->setMinimumWidth(40);
        return item;
    };
    auto button = [this](const QString &text, const char *name) {
        auto *item = new QToolButton;
        item->setObjectName(name);
        item->setText(text);
        item->setToolButtonStyle(Qt::ToolButtonTextOnly);
        return item;
    };
    m_status = label("gameTestStatus","body");
    m_status->setWordWrap(true);
    m_problem = label("gameTestProblem","body");
    m_problem->setWordWrap(true);
    m_problem->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_locate = button(tr("定位当前任务"),"gameTestLocate");
    m_stop = button(tr("停止测试"),"gameTestStop");
    m_log = button(tr("游戏日志"),"gameTestLog");
    auto *row = new QHBoxLayout;
    row->setSpacing(6);
    row->addWidget(m_status,1);
    row->addWidget(m_locate);
    row->addWidget(m_stop);
    row->addWidget(m_log);
    layout->addLayout(row);
    layout->addWidget(m_problem);
    m_tree = new QTreeWidget;
    m_tree->setObjectName("gameTestState");
    m_tree->setAccessibleName(tr("游戏状态"));
    m_tree->setColumnCount(2);
    m_tree->setHeaderLabels({tr("名称"),tr("内容")});
    m_tree->setUniformRowHeights(true);
    m_tree->setColumnWidth(0,260);
    layout->addWidget(m_tree,1);
    auto *place = new QHBoxLayout;
    place->setSpacing(6);
    m_program = label("gameTestPlace","muted");
    auto *change = button(tr("选择 HNPF 位置…"),"gameTestChoose");
    place->addWidget(m_program,1);
    place->addWidget(change);
    layout->addLayout(place);

    connect(m_locate,&QToolButton::clicked,this,[this] { m_tabs->revealInFlow({mission(),0},QCursor::pos()); });
    connect(m_stop,&QToolButton::clicked,m_test,&GameTest::stop);
    connect(m_log,&QToolButton::clicked,this,[this] { QDesktopServices::openUrl(QUrl::fromLocalFile(GameTest::logFile(m_test->program()))); });
    connect(change,&QToolButton::clicked,this,[this] { GameTestDialog::choose(m_test,this); });
    connect(m_tree,&QTreeWidget::itemActivated,this,[this](QTreeWidgetItem *item) {
        if (const auto path = item->data(0,Qt::UserRole).toString(); !path.isEmpty()) m_tabs->openTarget(path);
    });
    connect(test,&GameTest::changed,this,&GameTestPanel::refresh);
    connect(test,&GameTest::programChanged,this,&GameTestPanel::showProgram);
    connect(tabs,&FileTabs::indexChanged,this,[this] { m_locate->setEnabled(!mission().isEmpty()); });
    connect(theme::notifier(),&theme::Notifier::changed,this,&GameTestPanel::refresh);
    showProgram();
    refresh();
}

QString GameTestPanel::mission() const
{
    const auto &path = m_test->state().mission;
    if (path.isEmpty() || !m_test->running() || QDir(m_test->root()) != QDir(m_tabs->projectRoot())) return {};
    const auto &files = m_tabs->index().files;
    if (files.contains(path)) return path;
    // 游戏按 XML 中的写法报告路径，大小写可能与磁盘不同。
    for (const auto &key : files.keys()) if (!key.compare(path,Qt::CaseInsensitive)) return key;
    return {};
}

void GameTestPanel::showProgram()
{
    const auto exe = m_test->program(), error = GameTest::check(exe);
    m_program->setText(error.isEmpty() ? QDir::toNativeSeparators(exe) : exe.isEmpty() ? error : QDir::toNativeSeparators(exe) + "  ·  " + error);
    m_program->setToolTip(m_program->text());
    m_log->setEnabled(QFileInfo(GameTest::logFile(exe)).isFile());
}

void GameTestPanel::refresh()
{
    const auto &s = m_test->state();
    m_status->setText(m_test->summary());
    const auto problem = m_test->problem();
    m_problem->setText(problem);
    m_problem->setVisible(!problem.isEmpty());
    m_problem->setStyleSheet(QString("color:%1").arg(theme::kRed.name()));
    m_stop->setEnabled(m_test->running());
    m_locate->setEnabled(!mission().isEmpty());
    m_log->setEnabled(QFileInfo(GameTest::logFile(m_test->program())).isFile());

    QSet<QString> closed;
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i)
        if (!m_tree->topLevelItem(i)->isExpanded()) closed.insert(m_tree->topLevelItem(i)->data(0,Qt::UserRole+1).toString());
    const int scroll = m_tree->verticalScrollBar()->value();
    m_tree->setUpdatesEnabled(false);
    m_tree->clear();
    auto group = [&](const char *id, const QString &title, qsizetype count) -> QTreeWidgetItem * {
        if (!count) return nullptr;
        auto *item = new QTreeWidgetItem(m_tree,{QString("%1 (%2)").arg(title).arg(count)});
        item->setData(0,Qt::UserRole+1,id);
        item->setFont(0,theme::font(12,QFont::DemiBold));
        item->setExpanded(!closed.contains(id));
        return item;
    };
    if (auto *top = group("notes",tr("需要留意"),s.notes.size()))
        for (const auto &n : s.notes) {
            const auto text = n.code == "missingNode" ? tr("游戏里没有这个节点，已跳过") : n.code == "refused" ? tr("节点拒绝连接")
                : n.code == "endlessDelays" ? tr("延迟动作一直在重复，没有等它们结束")
                : n.code == "claimed" ? tr("其他插件拦下了接取（例如 HNC 的组队），测试时已直接接取") : n.code;
            (new QTreeWidgetItem(top,{n.target,text}))->setForeground(1,theme::kAccent);
        }
    if (auto *top = group("skipped",tr("跳转时没有执行的动作"),s.skipped.size()))
        for (const auto &n : s.skipped) new QTreeWidgetItem(top,{n.code,n.target});
    if (auto *top = group("flags","Flag",s.flags.size()))
        for (const auto &flag : s.flags) new QTreeWidgetItem(top,{flag});
    if (auto *top = group("factions",tr("阵营"),s.factions.size()))
        for (const auto &f : s.factions) {
            auto *item = new QTreeWidgetItem(top,{f.name,QString::number(f.value) + (f.id == s.faction ? "  ·  " + tr("当前阵营") : QString())});
            item->setData(0,Qt::UserRole,m_tabs->index().factions.value(f.id.toCaseFolded()));
        }
    if (auto *top = group("nodes",tr("可见节点"),s.nodes.size()))
        for (const auto &n : s.nodes) {
            auto *item = new QTreeWidgetItem(top,{n.name,n.id + "  ·  " + n.ip + (n.admin ? "  ·  " + tr("已取得权限") : QString())});
            item->setData(0,Qt::UserRole,m_tabs->index().computers.value(n.id.toCaseFolded()));
        }
    m_tree->setUpdatesEnabled(true);
    m_tree->verticalScrollBar()->setValue(scroll);
}
}
