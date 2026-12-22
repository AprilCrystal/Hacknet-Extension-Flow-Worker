#pragma once
#include "editor/EditService.h"
#include <QDialog>

class QComboBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QScrollArea;

namespace hefw {
// 从定义库选择条目类型并填写字段，生成可直接插入的 XML。
class EntryDialog final : public QDialog
{
public:
    // presets 为新建时预先填写的属性。给出 edit 时改为编辑该条目，类型不可更换。
    EntryDialog(const GameIndex &index, ElementRef parent, const QString &table, QWidget *owner,
                const QMap<QString, QString> &presets = {}, ElementRef edit = {});
    QString xml() const;
    // 按定义的先后要求给出插入位置，-1 表示放在末尾。
    int before() const;
    // 编辑模式下的结果。没有可编辑的正文时 hasBody 为 false。
    QMap<QString, QString> attributes() const;
    bool hasBody() const { return m_body; }
    QString body() const;

private:
    struct Choice { QString tag, type; };
    struct Field { QString name, kind; bool required; QComboBox *input; };
    void filter();
    void choose();
    void update();
    QString build(const QString &separator) const;
    const GameIndex &m_index;
    ElementRef m_parent, m_edit;
    QString m_table;
    QMap<QString, QString> m_values;
    QStringList m_present;
    Choice m_choice;
    Definition m_definition;
    QList<Field> m_fields;
    QWidget *m_body = nullptr;
    QLineEdit *m_search;
    QListWidget *m_list;
    QWidget *m_form = nullptr;
    QScrollArea *m_area;
    QLabel *m_help, *m_note;
    QPlainTextEdit *m_preview;
    QPushButton *m_insert;
};
}
