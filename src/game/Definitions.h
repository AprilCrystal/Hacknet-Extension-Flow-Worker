#pragma once
#include <QMap>
#include <QStringList>

namespace hefw {
struct ProjectSnapshot;
struct GameIndex;
struct GameResource;
struct GameElement;

struct Definition {
    QString tag, initial, value, description, source;
    QMap<QString,QString> attributes;
    QStringList required;
    QString help() const;
};
struct Definitions {
    QMap<QString,QMap<QString,Definition>> tables;
    QStringList warnings;
    void load(const QString &root, const ProjectSnapshot &disk);
    QStringList choices(const QString &table) const;
    Definition get(const QString &table, const QString &tag, const QString &type = {}) const;
    static QString scope(QStringList parents);
    static QString scope(const GameResource &doc, const GameElement &e);
};

struct XmlCursor {
    enum Part { None, Tag, Closing, Attribute, Value, Body } part = None;
    QString table, tag, key, type, prefix, token;
    int start = 0, end = 0, opening = -1;
    QStringList used;
    static XmlCursor read(const QString &text, int pos);
    QString kind(const Definitions &defs) const;
    QStringList candidates(const GameIndex &index) const;
};
QString resolveValue(const GameIndex &index, QString kind, QString value);
void indexDefinitions(GameIndex &index);
}
