#include "GameTestDialog.h"
#include "Theme.h"
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

namespace hefw {

bool GameTestDialog::choose(GameTest *test, QWidget *parent)
{
    auto at = test->program();
    if (at.isEmpty()) at = GameTest::detect();
    const auto exe = QFileDialog::getOpenFileName(parent,tr("选择 HacknetPathfinder.exe"),at,tr("Hacknet Pathfinder (*.exe)"));
    if (exe.isEmpty()) return false;
    if (const auto error = GameTest::check(exe); !error.isEmpty()) {
        QMessageBox::warning(parent,tr("不能使用这个程序"),error);
        return false;
    }
    test->setProgram(exe);
    return true;
}

GameTestDialog::GameTestDialog(FileTabs *tabs, GameTest *test, const QString &target, QWidget *parent)
    : QDialog(parent), m_tabs(tabs), m_test(test), m_target(target)
{
    setObjectName("gameTestDialog");
    setWindowTitle(tr("在游戏中测试"));
    resize(620,470);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(20,18,20,16);
    layout->setSpacing(8);
    auto label = [&](const QString &text, const char *role, const char *name) {
        auto *item = new QLabel(text);
        item->setObjectName(name);
        item->setTextFormat(Qt::PlainText);
        item->setWordWrap(true);
        item->setProperty("role",role);
        layout->addWidget(item);
        return item;
    };
    label(target.isEmpty() ? tr("从扩展开头开始") : target,"heading","gameTestTarget");
    m_summary = label({},"body","gameTestSummary");
    m_missions = new QListWidget;
    m_missions->setObjectName("gameTestMissions");
    m_missions->setAccessibleName(tr("途中的任务"));
    m_missions->setSelectionMode(QAbstractItemView::NoSelection);
    m_missions->setFocusPolicy(Qt::NoFocus);
    m_missions->hide();
    layout->addWidget(m_missions,1);
    m_notes = label({},"muted","gameTestNotes");
    m_notes->hide();
    layout->addStretch(0);

    auto *title = label(tr("游戏位置"),"body","gameTestProgramTitle");
    title->setFont(theme::font(13,QFont::DemiBold));
    auto *row = new QHBoxLayout;
    row->setSpacing(8);
    m_program = new QLineEdit;
    m_program->setObjectName("gameTestProgram");
    m_program->setAccessibleName(tr("游戏位置"));
    m_program->setReadOnly(true);
    m_program->setPlaceholderText(tr("选择装有 Pathfinder 的 HacknetPathfinder.exe"));
    auto *browse = new QPushButton(tr("浏览…"));
    browse->setObjectName("gameTestBrowse");
    row->addWidget(m_program,1);
    row->addWidget(browse);
    layout->addLayout(row);
    m_check = label({},"muted","gameTestCheck");
    if (const int unsaved = int(tabs->dirtyPaths().size()))
        label(tr("有 %1 个文件未保存，启动前会先保存。").arg(unsaved),"muted","gameTestUnsaved");
    if (test->running()) label(tr("上一次测试还在运行，会先关闭它。"),"muted","gameTestRunning");

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Cancel)->setText(tr("取消"));
    m_start = buttons->addButton(tr("启动游戏"),QDialogButtonBox::AcceptRole);
    m_start->setObjectName("gameTestStart");
    m_start->setProperty("primary",true);
    m_start->setDefault(true);
    layout->addWidget(buttons);
    connect(buttons,&QDialogButtonBox::accepted,this,&QDialog::accept);
    connect(buttons,&QDialogButtonBox::rejected,this,&QDialog::reject);
    connect(browse,&QPushButton::clicked,this,[this] { choose(m_test,this); });
    connect(test,&GameTest::programChanged,this,&GameTestDialog::showProgram);
    // 首次使用时先找一遍 Steam 库。
    if (test->program().isEmpty())
        if (const auto found = GameTest::detect(); !found.isEmpty()) test->setProgram(found);
    connect(&m_search,&QFutureWatcher<Route>::finished,this,&GameTestDialog::showRoute);
    showProgram();
}

GameTestDialog::~GameTestDialog() { *m_stop = true; }

void GameTestDialog::search()
{
    if (m_stop) *m_stop = true;
    m_stop = std::make_shared<std::atomic_bool>(false);
    m_known = false;
    m_summary->setText(tr("正在推算怎样走到这个任务…"));
    m_search.setFuture(QtConcurrent::run([index = m_tabs->index(),target = m_target,stop = m_stop,clears = m_clears] {
        return Route::find(index,target,stop.get(),clears);
    }));
}

void GameTestDialog::showProgram()
{
    const auto exe = m_test->program(), error = GameTest::check(exe);
    // 不同版本的 Pathfinder 对分支任务的处理不同，路线也随之不同。
    if (const bool clears = GameTest::clearsBranches(exe); !m_stop || clears != m_clears) {
        m_clears = clears;
        search();
    }
    m_program->setText(QDir::toNativeSeparators(exe));
    m_program->setToolTip(m_program->text());
    m_check->setText(error.isEmpty() ? tr("启动时会在 BepInEx/plugins/HEFW 安装测试插件，它只在从 HEFW 启动游戏时工作。") : error);
    m_check->setStyleSheet(error.isEmpty() ? QString() : QString("color:%1").arg(theme::kRed.name()));
    m_start->setEnabled(m_known && error.isEmpty());
}

void GameTestDialog::showRoute()
{
    m_route = m_search.result();
    m_known = true;
    QStringList notes;
    if (m_route.target.isEmpty()) m_summary->setText(tr("扩展没有可用的起始任务，会直接从开头进入。"));
    else if (!m_route.found)
        m_summary->setText(tr("按剧情推算不出走到这里的路线，会直接载入这个任务。前面应有的 Flag、阵营进度和节点都不会有。"));
    else if (!m_route.jump()) m_summary->setText(tr("会从扩展开头开始，保留片头和教程。"));
    else if (m_route.missions.isEmpty()) m_summary->setText(tr("会先由游戏触发需要的条件，再停在这个任务。"));
    else m_summary->setText(tr("会先由游戏依次完成下面 %1 个任务，再停在这里。危险动作会跳过。").arg(m_route.missions.size()));
    m_missions->clear();
    for (int i = 0; i < m_route.missions.size(); ++i)
        m_missions->addItem(QString("%1   %2").arg(i+1,2).arg(m_route.missions.at(i)));
    m_missions->setVisible(m_route.found && !m_route.missions.isEmpty());
    if (m_route.passing) notes << tr("这个任务没有目标并且自动检查，游戏一进入就会完成它。");
    else if (m_route.arrive != m_route.target) notes << tr("这是分支任务，会停在 %1，届时两边都可以完成。").arg(m_route.arrive);
    if (!m_route.assumed.isEmpty())
        notes << tr("找不到下列 Flag 的来源，会直接补上：%1").arg(m_route.assumed.join(", "));
    m_notes->setText(notes.join('\n'));
    m_notes->setVisible(!notes.isEmpty());
    showProgram();
}
}
