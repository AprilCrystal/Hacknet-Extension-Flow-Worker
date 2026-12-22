#pragma once
#include "FileTabs.h"
#include <QDialog>

class QLabel;
class QTreeWidget;

namespace hefw {
// 删除资源前列出引用，由用户决定只解除当前引用，还是删除文件和引用。
class DeleteDialog final : public QDialog
{
public:
    // Detach 只解除 current 这一处，由调用方完成。
    enum Result { Cancelled, Detach, Deleted };
    // current 有效时提供「仅解除当前引用」。
    DeleteDialog(FileTabs *tabs, const QString &path, ElementRef current, QWidget *parent);
    Result choose();

private:
    void remove();
    void summarize();
    FileTabs *m_tabs;
    QString m_path;
    QList<Removal> m_items;
    QTreeWidget *m_list;
    QLabel *m_summary;
    Result m_result = Cancelled;
};
}
