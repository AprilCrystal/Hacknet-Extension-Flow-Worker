#pragma once
#include "Route.h"
#include <QElapsedTimer>
#include <QObject>
#include <QTimer>
#include <memory>
#include <optional>

class QProcess;
class QSettings;
class QTemporaryDir;

namespace hefw {

// 深度测试：启动真实的 Hacknet Pathfinder，由使用者自己操作。
// 游戏内的插件按路线走到所选任务，之后只读取状态，不干预游戏。
class GameTest final : public QObject
{
    Q_OBJECT
public:
    enum Phase { Idle, Preparing, Starting, Loading, Confirm, Jumping, Ready, Menu, Failed, Ended };
    struct Item { QString code, target; };
    struct Faction { QString id, name; int value; };
    struct Node { QString id, name, ip; bool admin; };
    struct State
    {
        Phase phase = Idle;
        int step = 0, steps = 0;
        QString mission, faction;
        QStringList branches, flags;
        QList<Faction> factions;
        QList<Node> nodes;
        // 跳转途中没有执行的危险动作，和其他需要留意的情况。
        QList<Item> skipped, notes;
        // 失败或偏离路线的原因。
        QString error, expected, actual, detail;
    };

    explicit GameTest(QSettings &settings, QObject *parent = nullptr);
    ~GameTest() override;

    QString program() const;
    void setProgram(const QString &exe);
    // 所选程序不能使用的原因，可用时为空。
    static QString check(const QString &exe);
    // 在 Steam 库中查找已安装的游戏，找不到时为空。
    static QString detect();
    static QStringList libraries(const QString &vdf);
    // 编译并安装插件，已是最新时直接返回。返回失败原因。
    static QString install(const QString &exe);
    static QString pluginFolder(const QString &exe);
    static QString logFile(const QString &exe);
    // 原版在回信完成分支任务后，会清空后续任务自带的分支。较新的 Pathfinder 去掉了这一行为。
    static bool clearsBranches(const QString &exe);

    // 安装插件后启动游戏。已有测试在运行时先结束它。
    void start(const Route &route, const QString &root);
    void launch(const QString &exe, const QStringList &arguments, const Route &route, const QString &root);
    void stop();
    bool running() const;
    const State &state() const { return m_state; }
    const Route &route() const { return m_route; }
    const QString &root() const { return m_root; }
    // 当前进展和问题的说明。没有问题时 problem 为空。
    QString summary() const;
    QString problem() const;

signals:
    void changed();
    void programChanged();

private:
    void poll();
    void fail(const QString &code, const QString &detail = {});
    void finished();
    QSettings &m_settings;
    std::unique_ptr<QProcess> m_process;
    std::unique_ptr<QTemporaryDir> m_folder;
    QTimer m_poll, m_kill;
    QElapsedTimer m_clock;
    Route m_route;
    QString m_root, m_id;
    State m_state;
    QByteArray m_last;
    std::optional<std::pair<Route,QString>> m_next;
    int m_serial = 0;
    bool m_seen = false, m_slow = false, m_stopping = false;
};
}
