#pragma once
#include "Simulation.h"
#include <QWidget>

class QComboBox;
class QTreeWidget;
class QTabWidget;
class QStackedWidget;
class QTextBrowser;
class QToolButton;
class QLabel;

namespace hefw {
class FileTabs;
class NodeGraph;

class PreviewPanel final : public QWidget
{
    Q_OBJECT
public:
    PreviewPanel(FileTabs *tabs, QTabWidget *inspector, QTreeWidget *delays);
    QTabWidget *statePanel() const { return m_state; }
private:
    void select(ElementRef ref);
    void refresh();
    void paintPreview();
    void paintState();
    void applySelection();
    void modify();
    FileTabs *m_tabs;
    QTabWidget *m_inspector;
    QTabWidget *m_state;
    QTreeWidget *m_tree;
    QComboBox *m_mode, *m_source;
    QStackedWidget *m_pages;
    QTextBrowser *m_text;
    NodeGraph *m_graph;
    QLabel *m_clock;
    QToolButton *m_next, *m_complete;
    QWidget *m_media = nullptr;
    QString m_root, m_mediaPath;
    Simulation m_sim;
    ElementRef m_ref;
};
}
