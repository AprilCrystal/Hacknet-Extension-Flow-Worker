#pragma once
#include "editor/EditService.h"
#include <QWidget>
#include <functional>

class QLabel;
class QLineEdit;
class QListWidget;
class QScrollArea;
class QTabBar;
class QToolButton;
class QVBoxLayout;

namespace hefw {
class FieldEdit;
class FileTabs;
class FlowEditor;

// 节点、任务、阵营、人物和扩展信息的表单式管理。左侧为资源列表，右侧按用途分节，所有修改写回 XML。
class ManagerPage final : public QWidget
{
    Q_OBJECT
public:
    ManagerPage(FileTabs *tabs, FlowEditor *editor);
    // 切换到资源所在的分类并选中。不属于任何分类时返回 false。
    bool open(const QString &path);
    void setKind(ResourceKind kind);
    ResourceKind kind() const;
    QString path() const { return m_path; }
    // 提交正在编辑的字段。
    void flush();

protected:
    bool eventFilter(QObject *object, QEvent *event) override;

private:
    int columns() const;
    struct Slot { QString label, path, attribute, kind, hint; };
    struct Section {
        QString title, hint;
        QList<Slot> fields;
        // 条目卡片：container 为相对根元素的标签路径，tags 为接受的标签，空表示其余全部。
        QString container;
        QStringList tags;
        bool cards = false;
        QString add;
    };
    QList<Section> sections(const GameResource &doc) const;
    void fillList();
    void refresh();
    void build();
    QByteArray signature(const GameResource &doc) const;
    QWidget *card(const GameElement &e, QWidget *parent);
    void fillCard(QVBoxLayout *layout, const QString &uuid);
    FieldEdit *field(const QString &key, const QString &label, const QString &kind);
    const GameResource *doc() const;
    int resolve(const GameResource &doc, const QString &path) const;
    int find(const GameResource &doc, const QString &uuid) const;
    void writeSlot(const Slot &slot, const QString &value);
    void addEntry(const Section &section, QWidget *at);
    void addTo(int parent, QWidget *at);
    QString blank(const QString &table, const QString &tag) const;
    // 源码已解析为最新时立即执行，否则等解析完成。
    void edit(std::function<Change()> action);
    void create();
    void duplicate();
    void erase();
    FileTabs *m_tabs;
    FlowEditor *m_editor;
    QTabBar *m_kinds;
    QLineEdit *m_search;
    QListWidget *m_list;
    QWidget *m_side;
    QScrollArea *m_area;
    QToolButton *m_copy, *m_delete;
    QString m_path, m_wanted, m_focus;
    QByteArray m_signature;
    QHash<QString, FieldEdit *> m_fields;
    QSet<QString> m_open, m_closed;
    QList<std::function<Change()>> m_waiting;
    bool m_filling = false;
    int m_columns = 2;
};
}
