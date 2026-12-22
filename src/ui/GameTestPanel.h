#pragma once
#include "FileTabs.h"
#include "gametest/GameTest.h"
#include <QWidget>

class QLabel;
class QToolButton;
class QTreeWidget;

namespace hefw {

// 深度测试的进展，以及游戏内的真实状态。
class GameTestPanel final : public QWidget
{
    Q_OBJECT
public:
    GameTestPanel(FileTabs *tabs, GameTest *test, QWidget *parent = nullptr);
    // 游戏当前所在任务在项目中的路径，不在当前项目中时为空。
    QString mission() const;

private:
    void refresh();
    void showProgram();
    FileTabs *m_tabs;
    GameTest *m_test;
    QLabel *m_program, *m_status, *m_problem;
    QToolButton *m_locate, *m_stop, *m_log;
    QTreeWidget *m_tree;
};
}
