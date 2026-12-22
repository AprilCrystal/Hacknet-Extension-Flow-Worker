#pragma once
#include "canvas/CanvasEdit.h"
#include <QObject>
#include <QPointer>

class QMenu;

namespace hefw {
class FileTabs;
class MapView;

// 执行画布上的编辑意图。所有修改都落在 XML 源码，并合并为一步撤销。
class FlowEditor final : public QObject
{
    Q_OBJECT
public:
    explicit FlowEditor(FileTabs *tabs);
    void run(const CanvasEdit &edit, MapView *map);
    // 在 folder 下新建一个指定类型的文件并放入 change。返回相对路径，取消时为空。
    QString createFile(const QString &type, const QString &folder, const QString &title, const QString &suggest, Change &change);
    // 提交一次修改并在完成解析后选中新条目。
    bool submit(const Change &change, MapView *map = nullptr);
    void report(const QString &error);
    // 按定义库要求的先后插入 parent 的子元素。
    Change insertChild(const GameIndex &index, ElementRef parent, const QString &tag, const QString &xml) const;

private:
    struct Waiting {
        CanvasEdit edit;
        QPointer<MapView> map;
        QStringList items;
        QString parent, before;
    };
    bool fresh(const CanvasEdit &edit) const;
    void resume();
    void perform(const CanvasEdit &edit, MapView *map);
    void add(const CanvasEdit &edit, MapView *map);
    void addMenu(const CanvasEdit &edit, MapView *map);
    void edit(ElementRef ref, MapView *map);
    void move(const CanvasEdit &edit, MapView *map);
    void paste(const CanvasEdit &edit, MapView *map);
    void remove(const CanvasEdit &edit, MapView *map);
    void menuFor(QMenu *menu, ElementRef ref);
    void script(ElementRef parent, ElementRef old, MapView *map);
    void announce(const QString &text);
    // 把延迟写入 draft 中的条目。没有可用宿主时询问是否新建。
    bool setDelay(Draft &draft, ElementRef ref, double delay);
    FileTabs *m_tabs;
    QList<Waiting> m_waiting;
    QString m_path;
    int m_from = 0, m_to = 0;
};
}
