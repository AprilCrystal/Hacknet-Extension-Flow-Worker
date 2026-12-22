#pragma once
#include "FileTabs.h"
#include <QDialog>
#include <QTimer>

class QLabel;
class QLineEdit;
class QPushButton;
class QTreeWidget;

namespace hefw {
// 填写新路径，预览并选择要改写的引用。
class RenameDialog final : public QDialog
{
public:
    RenameDialog(FileTabs *tabs, const QString &path, QWidget *parent);
    void accept() override;

private:
    void refresh();
    FileTabs *m_tabs;
    QString m_from;
    QLineEdit *m_path;
    QLabel *m_summary, *m_notes;
    QTreeWidget *m_list;
    QPushButton *m_apply;
    QTimer m_delay;
    QList<Mention> m_changes;
    // 用户改过的勾选，键为文件和位置。
    QMap<QString, bool> m_choices;
    bool m_filling = false;
};
}
