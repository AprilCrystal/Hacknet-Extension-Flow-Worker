#pragma once
#include "game/VanillaAdapter.h"
#include <QJsonObject>

namespace hefw {
struct Change;
class IdentityBook {
public:
    void open(const QString &root);
    void prepare(const Change &change, const GameIndex &before);
    void reconcile(GameIndex &index);
    // 应用内移动文件或文件夹。不依赖内容匹配，内容相同的文件也能对应。
    void move(const QString &from, const QString &to);
    QString publish(const QSet<QString> &dirty);
    QMap<QString,QString> renamed;
private:
    struct Insertion { QString digest; int start, end; QStringList moved; };
    QMap<QString,Insertion> pending;
    QJsonObject saved, heads;
    QMap<QString,QJsonObject> revisions;
    QString fileName;
    QByteArray raw;
    bool writable = true;
};
}
