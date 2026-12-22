#pragma once

#include <QMainWindow>

class QSettings;
class QTreeView;
class QLabel;

namespace hefw {
class FileTabs;

class MainWindow final : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QSettings &workspace, QWidget *parent = nullptr);
    void openProject(const QString &file);
    void openFile(const QString &path);

protected:
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    bool eventFilter(QObject *object, QEvent *event) override;
    void closeEvent(QCloseEvent *event) override;

private:
    FileTabs *m_tabs = nullptr;
    void initializeProject(bool create);
    void setProject(const QString &file, bool pf = false);
    QString m_projectFile;
    QAction *m_switchTarget = nullptr;
    QTreeView *m_tree = nullptr;
    QLabel *m_target = nullptr;
    QAction *m_closeProject = nullptr;
    QDockWidget *addPanel(const QString &id, const QString &title, QWidget *content,
                          Qt::DockWidgetArea area);
    QSettings &m_workspace;
    QByteArray m_defaultLayout;
};

}
