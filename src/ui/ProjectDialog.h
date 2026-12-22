#pragma once
#include "project/Project.h"
#include <QDialog>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QRadioButton;

namespace hefw {
// 从空文件夹新建扩展。填写基本信息，右侧实时显示将生成的 ExtensionInfo.xml 和文件。
class ProjectDialog final : public QDialog
{
public:
    ProjectDialog(const QString &folder, QWidget *owner);
    ProjectSetup setup() const;

private:
    void refresh();
    QString m_folder;
    QLineEdit *m_name, *m_sender, *m_subject, *m_nodeId, *m_nodeName, *m_factionId, *m_factionName;
    QPlainTextEdit *m_description, *m_body, *m_introText, *m_preview;
    QComboBox *m_language, *m_theme;
    QCheckBox *m_saves, *m_node, *m_faction, *m_actions, *m_intro;
    QRadioButton *m_pathfinder;
    QLabel *m_files, *m_note;
    QPushButton *m_create = nullptr;
};
}
