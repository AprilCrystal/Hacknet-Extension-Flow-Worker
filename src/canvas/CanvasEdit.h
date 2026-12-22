#pragma once
#include "editor/EditService.h"
#include <QPoint>

namespace hefw {
// 画布上的一次编辑意图。画布不改写文件，由界面层对照源码执行。
struct CanvasEdit
{
    enum Kind {
        Add,        // 在 parent 中新建条目，delay 不小于零时预先填写延迟
        AddMenu,    // 在 at 处列出 parent 能新建的内容
        Edit,       // 打开条目的编辑表单
        Move,       // 把 items 移到 parent 的 before 之前，delays 为各自的新延迟
        Remove, Copy, Cut, Duplicate,
        Paste,      // 粘贴到 parent，delay 不小于零时作为第一条的延迟
        Source,     // 定位源码
        Open        // 打开条目引用的资源
    };
    Kind kind;
    QList<ElementRef> items;
    ElementRef parent;
    int before = -1;
    double delay = -1;
    // 与 items 对应，小于零表示保持不变。
    QList<double> delays;
    QPoint at;
};
}
