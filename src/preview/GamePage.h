#pragma once
#include "GameLook.h"
#include <QSet>
#include <QWidget>

class QComboBox;
class QLabel;
class QListWidget;
class QScrollArea;
class QStackedWidget;
class QTabBar;
class QTextBrowser;
class QToolButton;

namespace hefw {
class FileTabs;
class NetMapView;
class SimulationHost;

// 可以操作的游戏预览：节点地图、IRC、DHS、合约中心、邮件和任务。状态来自共用的模拟。
class GamePage final : public QWidget
{
    Q_OBJECT
public:
    GamePage(FileTabs *tabs, SimulationHost *host);
    // 连接到指定文件的节点。
    void visit(const QString &path);
    NetMapView *map() const { return m_map; }

protected:
    void showEvent(QShowEvent *event) override;

private:
    struct Service { QString tag, title; int ordinal; };
    void refresh();
    void showNode();
    void showService();
    void showContracts();
    void showContract();
    void showMail();
    void showMission();
    void link(const QUrl &url);
    void nodeMenu(const QString &id, const QPoint &at);
    void say(const QString &text);
    QList<Service> services(const QString &id) const;
    QString field(const QString &mission, const QString &tag, const QString &attribute = {}) const;
    QString attachments(const QString &mission) const;
    QString titleOf(const QString &mission) const;
    FileTabs *m_tabs;
    SimulationHost *m_host;
    class SystemPanel *m_system;
    NetMapView *m_map;
    QListWidget *m_log, *m_mails, *m_goals;
    QTabBar *m_tabsBar, *m_services, *m_parts;
    QStackedWidget *m_pages, *m_content;
    QWidget *m_screen;
    QLabel *m_clock, *m_next, *m_name, *m_ip, *m_note, *m_mission, *m_missionNote;
    QToolButton *m_play, *m_step, *m_admin, *m_leave, *m_reply, *m_finish, *m_drop, *m_missionSource, *m_submit, *m_abandon;
    QTextBrowser *m_info, *m_mail, *m_contract;
    ChatView *m_chat;
    QScrollArea *m_cards;
    QWidget *m_branches;
    GameLook m_look;
    QString m_node, m_chatKey, m_cardKey, m_missionKey, m_serviceKey;
    QMap<QString, int> m_seen;
    QSet<int> m_read;
    int m_logged = -1;
    bool m_filling = false;
};
}
