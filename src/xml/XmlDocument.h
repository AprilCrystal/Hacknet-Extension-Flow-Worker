#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <memory>

struct TSTree;

namespace hefw {

struct Diagnostic
{
    QString message;
    int line = 0;
    int column = 0;
    int offset = 0;
    int length = 0;
};

struct XmlDocument
{
    enum Style : char { Plain, Tag, Attribute, Value, Comment, CData, Entity };

    QByteArray source;
    std::shared_ptr<const TSTree> tree;
    QByteArray styles;
    QList<QPair<int, int>> folds;
    Diagnostic error;
    bool incremental = false;

    static XmlDocument parse(const QByteArray &utf8, const XmlDocument &previous);
    static int byteOffset(QByteArrayView data, int utf16);
    static int utf16Offset(QByteArrayView data, int byte);
};

}
