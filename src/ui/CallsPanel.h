#pragma once
#include "editor/EditService.h"
#include <QTreeWidget>

class QTableWidget;
class QTabWidget;

namespace hefw {
class FileTabs;

class CallsPanel final : public QTreeWidget
{
    Q_OBJECT
public:
    CallsPanel(FileTabs *tabs, QTabWidget *inspector, QTabWidget *output);
    void selectElement(ElementRef ref, bool reveal);
    void menuFor(QMenu *menu, ElementRef ref);
    QTableWidget *properties() const { return m_grid; }

protected:
    void dropEvent(QDropEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    FileTabs *m_tabs;
    QTabWidget *m_inspector;
    QTabWidget *m_output;
    QTableWidget *m_grid;
    ElementRef m_selected, m_start;
    QString m_selectedUuid;
    QString m_startSource, m_selectedSource, m_clipSource, m_clipType;
    QList<ElementRef> m_cut;
    QStringList m_copies;
    bool m_refreshing = false;
    QMap<QString, QList<QTreeWidgetItem *>> m_items;

    void refresh();
    void fillProperties();
    void copyRows(bool cut);
    void pasteRows(ElementRef ref);
    void removeRows();
    void addRow(ElementRef parent);
    void editAttribute();
    void submit(const Change &change);
    void report(const QString &error);
    ElementRef refOf(QTreeWidgetItem *item) const;
    ElementRef container(ElementRef ref) const;
    QList<ElementRef> selection() const;
};
}
