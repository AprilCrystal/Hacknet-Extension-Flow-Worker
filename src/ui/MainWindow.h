#pragma once

#include "Theme.h"
#include <QMainWindow>
#include <QSet>

class QSettings;
class QTreeView;
class QLabel;

namespace hefw {
class FileTabs;
class TerminalPanel;

class MainWindow final : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QSettings &workspace, QWidget *parent = nullptr);
    void openProject(const QString &file);
    void openFile(const QString &path);
    // 打开重命名对话框，path 为项目内文件或文件夹的绝对路径。
    void renameResource(const QString &path);
    void deleteResource(const QString &path);
    void setAppearance(const QString &name, const theme::Colors &colors);
    bool applyGameTheme(const QString &path, const QString &name);

protected:
    void resizeEvent(QResizeEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    bool eventFilter(QObject *object, QEvent *event) override;
    void closeEvent(QCloseEvent *event) override;

private:
    FileTabs *m_tabs = nullptr;
    TerminalPanel *m_terminal = nullptr;
    void initializeProject(bool create);
    void setProject(const QString &file, bool pf = false);
    QString m_projectFile;
    QAction *m_switchTarget = nullptr;
    QTreeView *m_tree = nullptr;
    QLabel *m_target = nullptr;
    void publishExtension();
    QAction *m_publish = nullptr;
    QAction *m_closeProject = nullptr;
    QDockWidget *addPanel(const QString &id, const QString &title, QWidget *content,
                          Qt::DockWidgetArea area);
    QSettings &m_workspace;
    QByteArray m_defaultLayout;
    QSet<QDockWidget *> m_collapsed;
    void adaptPanels();
    void updateLocation(const QString &path);
    QLabel *m_location = nullptr;
    QWidget *m_start = nullptr;
    bool m_ready = false;
};

}
