#pragma once
#include "game/VanillaAdapter.h"

namespace hefw {

struct ElementRef
{
    QString path;
    int id = -1;
    bool operator==(const ElementRef &) const = default;
};

struct Change
{
    QMap<QString, QString> replacements;
    QString error;
    QString insertPath;
    int insertStart = 0, insertEnd = 0;
    QList<ElementRef> moving;
};

class EditService
{
public:
    explicit EditService(const GameIndex &index) : m_index(index) {}
    const GameResource *document(const QString &path) const;
    const GameElement *element(const ElementRef &ref) const;
    QString tableType(const ElementRef &ref) const;
    Change field(ElementRef ref, QString key, QString value, bool remove = false) const;
    Change connectTo(ElementRef source, QString target) const;
    Change transfer(QList<ElementRef> items, ElementRef destination, int before,
                    bool copy, QString insertion = {}) const;
    QString fragment(ElementRef ref) const;
private:
    const GameIndex &m_index;
};

}
