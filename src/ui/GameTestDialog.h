#pragma once
#include "FileTabs.h"
#include "gametest/GameTest.h"
#include <QDialog>
#include <QFutureWatcher>
#include <atomic>
#include <memory>

class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;

namespace hefw {

// 启动测试前的确认：选择游戏位置，查看会怎样走到所选任务。
class GameTestDialog final : public QDialog
{
    Q_OBJECT
public:
    // target 为空时从扩展开头开始。
    GameTestDialog(FileTabs *tabs, GameTest *test, const QString &target, QWidget *parent = nullptr);
    ~GameTestDialog() override;
    const Route &route() const { return m_route; }
    // 让使用者选择 HacknetPathfinder.exe。选择了不可用的文件时说明原因并保留原来的设置。
    static bool choose(GameTest *test, QWidget *parent);

private:
    void search();
    void showRoute();
    void showProgram();
    FileTabs *m_tabs;
    GameTest *m_test;
    Route m_route;
    QString m_target;
    bool m_known = false, m_clears = false;
    std::shared_ptr<std::atomic_bool> m_stop;
    QFutureWatcher<Route> m_search;
    QLineEdit *m_program;
    QLabel *m_check, *m_summary, *m_notes;
    QListWidget *m_missions;
    QPushButton *m_start;
};
}
