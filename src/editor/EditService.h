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
    // 一并新建的文件，相对路径对应内容。
    QMap<QString, QString> created;
    // 修改所依据的内容。未列出的文件以索引中的源码为准。
    QMap<QString, QString> bases;
};

// 源码中写着某个路径的一处位置。
struct Mention
{
    ElementRef ref;
    int line = 1;
    QString field;
    // UTF-16 范围。为 -1 时无法自动修改，原因见 note。
    int from = -1, to = -1;
    QString before, after, note;
    // 编辑器已按引用解析到该文件。否则只是文字相同。
    bool certain = false;
};

// 删除某个资源时，一处引用的处理方式。
struct Removal
{
    // Clear 把正文改为 NONE，Attribute 移除属性，Entry 移除整个条目及其注释。
    enum Kind { Clear, Attribute, Entry, Manual } kind = Manual;
    ElementRef ref;
    int line = 1;
    // Attribute 时为要移除的属性。
    QStringList fields;
    QString before, note;
    // 处理后可能改变玩法，默认不勾选。
    bool careful = false;
};

class EditService
{
public:
    explicit EditService(const GameIndex &index) : m_index(index) {}
    const GameResource *document(const QString &path) const;
    const GameElement *element(const ElementRef &ref) const;
    QString tableType(const ElementRef &ref) const;
    Change field(ElementRef ref, QString key, QString value, bool remove = false) const;
    // 可以指向目标的属性，按定义库判断。DelayHost 排在最后。
    QStringList connectFields(ElementRef source, const QString &target) const;
    // key 为空时按条目类型选择默认属性。
    Change connectTo(ElementRef source, QString target, const QString &key = {}) const;
    Change transfer(QList<ElementRef> items, ElementRef destination, int before,
                    bool copy, QString insertion = {}) const;
    QString fragment(ElementRef ref) const;
    // 把条目的属性改为 attributes，保留原有顺序和引号。body 为空指针时不改正文。
    Change rewrite(ElementRef ref, const QMap<QString, QString> &attributes, const QString *body = nullptr) const;
    // 能承载延迟动作的计算机 ID，以及为某个调用表建议的一个。
    QStringList delayHosts() const;
    QString suggestHost(ElementRef container) const;
    // 写入、替换或清除（text 为空）紧贴条目的注释。
    Change comment(ElementRef ref, QString text) const;
    // 把 from（文件或文件夹，相对路径）移到 to 时需要改写的位置，按文件和先后排列。
    QList<Mention> mentions(const QString &from, const QString &to) const;
    // 删除 path（文件或文件夹，相对路径）后会断开的引用，包括按 ID 指向其中计算机和阵营的条目。
    QList<Removal> removals(const QString &path) const;
    // 一次处理多处引用。跳过 Manual。
    Change detach(const QList<Removal> &items) const;
    // 移动后游戏可能不再识别的情况。
    QStringList moveWarnings(const QString &from, const QString &to) const;
private:
    QPair<int, int> extent(const ElementRef &ref) const;
    const GameIndex &m_index;
};

// 把一串编辑合并为一次修改。每一步都在上一步的结果上重新解析。
class Draft
{
public:
    explicit Draft(const GameIndex &index) : m_index(index) {}
    const GameIndex &index() const { return m_index; }
    EditService service() const { return EditService(m_index); }
    // 失败时返回 false 并记录 error，之前的步骤不受影响。
    bool apply(const Change &change);
    // 上一次插入的元素，按出现顺序排列。
    QList<ElementRef> inserted(ElementRef parent) const;
    Change total() const { return m_total; }
    QString error;
private:
    GameIndex m_index;
    Change m_total;
};

}
