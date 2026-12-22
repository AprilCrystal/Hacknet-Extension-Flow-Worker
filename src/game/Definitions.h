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
    // 新建时附带的子元素。
    QString content;
    // 同级元素的先后要求，0 表示不限。unique 表示同一父元素下只应出现一次。
    int order = 0;
    bool unique = false;
    QString help() const;
};
struct Definitions {
    QMap<QString,QMap<QString,Definition>> tables;
    QStringList warnings;
    void load(const QString &root, const ProjectSnapshot &disk);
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
// 某类取值的候选项，不含 XML 转义。value 用于判断命令前缀。
QStringList valueChoices(const GameIndex &index, QString kind, QString value, const QString &tag = {});
QString resolveValue(const GameIndex &index, QString kind, QString value);
// 按定义库登记引用，并检查缺少的属性。
void indexDefinitions(const GameIndex &index, const QString &path, GameResource &doc);
}
