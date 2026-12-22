#pragma once
#include "editor/EditService.h"
#include "NetLayout.h"
#include <QSet>

namespace hefw {

class Simulation
{
public:
    struct Event { ElementRef ref; QString message; double time; };
    GameIndex index;
    // 仅在预览内存中存在。键为节点 ID、从虚拟根目录开始的路径。
    struct VirtualFile {
        QString text;
        ElementRef origin;
        bool sealed = false;
    };
    using Volume = QMap<QString,VirtualFile>;
    QMap<QString,Volume> volumes;
    NetLayout network;
    QStringList console;
    QString cwd = "/";
    int filesRevision = 0;
    QString currentNode() const { return connected.isEmpty() ? QStringLiteral("playercomp") : connected; }
    QStringList ports(const QString &id) const;
    QStringList completions(QString line) const;
    void command(QString line);
    void scan();
    struct Process {
        int pid, ram;
        double start, end;
        QString name, node, input, data;
        ElementRef origin;
        enum Kind { Analyse, Memory, Links, Preview } kind;
    };
    struct Clue { QString node, from, path; ElementRef origin; };
    QList<Process> processes;
    QList<Clue> clues;
    static constexpr int ramCapacity = 512;
    int usedRam() const;
    double nextTime() const;
    bool scheduled() const { return !pending.isEmpty() || !processes.isEmpty(); }
    double now = 0;
    QString mission, faction, theme, music;
    QMap<QString,qint64> ranks;
    QSet<QString> flags, shown, hidden;
    QMap<QString,QStringList> chat, contracts;
    QList<Event> history;
    QList<ElementRef> waiting;
    QMap<QPair<double,int>,ElementRef> pending;
    // 频道中的一条消息，正文保留 !ATTACHMENT: 等前缀。
    struct Message { double time; QString author, text; ElementRef ref; };
    // 任务板上的一份合约。agent 为接取者，player 表示由玩家接取。
    struct Contract { QString mission, agent; bool done = false, preset = false; };
    struct Mail { double time; QString mission; };
    QMap<QString,QList<Message>> lines;
    QMap<QString,QList<Contract>> board;
    QList<Mail> mails;
    // 按发现先后排列的可见节点，不含玩家的计算机。
    QStringList order;
    QString connected, latest, sorting = "scatter";
    // 当前任务来自 DHS 合约时，为该 DHS 所在的节点。
    QString contractHost;
    QSet<QString> admins;
    // 已完成的任务数，用来区分任务是完成了还是被替换。
    int missionsDone = 0;
    // 手动勾选为已达成的目标。
    QSet<int> ticked;
    // 每次状态变化后递增，界面据此判断是否需要刷新。
    int revision = 0;
    static QString player() { return "@player"; }
    void reset(const GameIndex &source, bool skipStartingActions = false);
    void simulate(ElementRef ref);
    // Sequencer 启动时运行的条件动作，未配置时 id 为 -1。
    ElementRef sequencer() const;
    // 启动所需但尚未具有的 Flag。
    QString sequencerFlag() const;
    void runSequencer();
    void advance();
    // 推进到指定时刻，依次处理途中的事件。
    void advanceTo(double time);
    // 完成当前任务。传入分支任务的路径时改为完成该分支。来自 DHS 的合约视为在频道内提交。
    void complete(const QString &branch = {});
    // 结束任务，不经过合约板。自动检查的任务达成目标后由游戏这样结束，DHS 合约也不例外。
    void finish(const QString &branch = {});
    bool goalDone(const GameElement &goal) const;
    // 当前任务的目标是否全部达成。
    bool ready() const;
    void tick(int goal, bool done);
    // 当前任务的分支。
    QStringList branches() const;
    void discover(const QString &id);
    // id 为空时断开连接。
    void connectTo(const QString &id);
    void gainAdmin(const QString &id);
    void setVisible(const QString &id, bool visible);
    // 接取合约，无法接取时返回原因。
    QString accept(const QString &id, int position);
    void abandon();
    // 接受 ID、名称或 IP，返回统一写法的 ID。
    QString nodeId(const QString &text) const;
    // 元素所指节点的 ID，没有时返回空。
    QString targetOf(const GameElement &e) const;
    // 计算机文件中指定标签的元素，没有时返回空。
    const GameElement *daemon(const QString &id, const QString &tag) const;
    void changeFlags(QString values, bool add);
    void changeRank(QString id, int delta);
    void fire(int position);
    const GameElement *element(const ElementRef &ref) const;
    bool stopped = false;
    // 末尾任务的终点时刻，未到终点时为负。
    double finished = -1;
private:
    QSet<QString> fired;
    int serial = 0;
    QPair<double,int> screenEnd{-1,-1};
    bool completed = false, running = false;
    // 结束命令直接或间接触发的事件与条件。
    QString lastMission;
    QSet<int> closing;
    QSet<QString> closingWaits;
    bool closingScope = false;
    // 刚断开的节点，只对下一次条件检查有效。
    QString left;
    double entered = 0;
    QHash<QString,QString> aliases;
    int lastPid = 0;
    void launch(QString program, QString argument);
    void finishProcess(const Process &job);
    void print(QString text);
    void mount(const QString &id, const QString &path, const GameResource &doc);
    bool fileAction(ElementRef ref, const GameElement &e, const QString &target);
    bool fileGoal(const GameElement &e) const;
    void reveal(const QString &id);
    void finishContract();
    void say(const QString &id, const QString &author, const QString &text, ElementRef ref = {}, double time = -1);
    void syncContracts(const QString &id);
    void settle();
    void record(ElementRef ref, QString text);
    void enqueue(ElementRef ref);
    void load(QString path);
    void enter(QString path, bool send = true);
    void dispatch(ElementRef ref);
    void drain();
    void check();
    void children(ElementRef ref);
};

// 检查单个文件，结果记在 notes 和 instant 中。
void diagnose(const GameIndex &index, const QString &path, GameResource &doc);
// 检查文件之间的关系，并按固定顺序汇总全部结果。
void diagnose(GameIndex &index);
}
