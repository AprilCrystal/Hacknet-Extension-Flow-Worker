#pragma once
#include "GameLook.h"
#include "NetLayout.h"
#include <QPixmap>
#include <QWidget>

namespace hefw {
class SimulationHost;

// 与游戏一致的实时节点地图。
class NetMapView final : public QWidget
{
    Q_OBJECT
public:
    explicit NetMapView(SimulationHost *host);
    // 项目内容变化后重新推算位置。
    void rebuild(const QString &root);
    void refresh();
    // 节点中心在控件中的位置，不可见时返回空点。
    QPointF center(const QString &id) const;
    const NetLayout &layoutOf() const { return m_layout; }
    bool labels = true, undiscovered = false;
    // 有未读消息的节点。
    QSet<QString> unread;

signals:
    void activated(const QString &id);
    void menuRequested(const QString &id, const QPoint &at);

protected:
    void paintEvent(QPaintEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void focusInEvent(QFocusEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;

private:
    QStringList drawn() const;
    QString at(const QPointF &pos) const;
    SimulationHost *m_host;
    NetLayout m_layout;
    GameLook m_look;
    QPixmap m_wallpaper;
    QString m_root, m_hover, m_current;
};
}
