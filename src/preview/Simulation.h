#pragma once
#include "editor/EditService.h"
#include <QSet>

namespace hefw {

class Simulation
{
public:
    struct Event { ElementRef ref; QString message; double time; };
    GameIndex index;
    double now = 0;
    QString mission, faction, theme, music;
    QMap<QString,qint64> ranks;
    QSet<QString> flags, shown, hidden;
    QMap<QString,QStringList> chat, contracts;
    QList<Event> history;
    QList<ElementRef> waiting;
    QMap<QPair<double,int>,ElementRef> pending;
    void reset(const GameIndex &source, bool skipStartingActions = false);
    void simulate(ElementRef ref);
    void advance();
    void complete();
    void changeFlags(QString values, bool add);
    void changeRank(QString id, int delta);
    void fire(int position);
    const GameElement *element(const ElementRef &ref) const;
    bool stopped = false;
private:
    QSet<QString> fired;
    int serial = 0;
    QPair<double,int> screenEnd{-1,-1};
    bool completed = false, running = false;
    void record(ElementRef ref, QString text);
    void enqueue(ElementRef ref);
    void load(QString path);
    void enter(QString path);
    void dispatch(ElementRef ref);
    void drain();
    void check();
    void children(ElementRef ref);
};

void diagnose(GameIndex &index);
}
