#include "NetMapView.h"
#include "SimulationHost.h"
#include "ui/Theme.h"
#include <QContextMenuEvent>
#include <QDir>
#include <QKeyEvent>
#include <QPainter>
#include <QPainterPath>

namespace hefw {
namespace {
// 游戏中的节点尺寸。
constexpr double kNode = 26;
}

NetMapView::NetMapView(SimulationHost *host) : m_host(host)
{
    setObjectName("netMap");
    setAccessibleName(tr("节点地图"));
    setMinimumSize(200, 140);
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
}

void NetMapView::rebuild(const QString &root)
{
    m_root = root;
    m_layout = NetLayout::build(m_host->sim.index);
    refresh();
}

void NetMapView::refresh()
{
    const auto look = GameLook::of(m_host->sim);
    if (look.wallpaper != m_look.wallpaper) m_wallpaper = look.wallpaper.isEmpty() ? QPixmap() : QPixmap(QDir(m_root).filePath(look.wallpaper));
    m_look = look;
    update();
}

QStringList NetMapView::drawn() const
{
    if (!m_host->sim.index.disk) return {};
    QStringList out{"playercomp"};
    for (const auto &id : m_host->sim.order) if (m_layout.nodes.contains(id) && id != "playercomp") out << id;
    if (undiscovered) for (const auto &id : m_layout.order) if (!out.contains(id)) out << id;
    return out;
}

QPointF NetMapView::center(const QString &id) const
{
    if (!m_layout.nodes.contains(id)) return {};
    const auto spot = m_layout.position(id, m_host->sim.sorting, m_host->sim.order, int(m_host->sim.now * 10));
    // 底部留出名称的位置。
    return {8 + spot.x() * (width() - kNode - 16) + kNode / 2, 8 + spot.y() * (height() - kNode - 34) + kNode / 2};
}

QString NetMapView::at(const QPointF &pos) const
{
    QString best;
    double near = kNode / 2 + 4;
    for (const auto &id : drawn())
        if (const double d = QLineF(center(id), pos).length(); d < near) {
            near = d;
            best = id;
        }
    return best;
}

void NetMapView::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), m_look.back);
    const auto &sim = m_host->sim;
    if (!m_wallpaper.isNull()) {
        const auto size = m_wallpaper.size().scaled(this->size(), Qt::KeepAspectRatioByExpanding);
        p.setOpacity(.35);
        p.drawPixmap(QRect(QPoint((width() - size.width()) / 2, (height() - size.height()) / 2), size), m_wallpaper);
        p.setOpacity(1);
    }
    p.setFont(theme::font(11));
    const auto list = drawn();
    if (list.isEmpty()) return;
    QMap<QString, QPointF> spots;
    for (const auto &id : list) spots.insert(id, center(id));
    const auto known = [&](const QString &id) { return id == "playercomp" || sim.shown.contains(id); };
    p.setPen(QPen(theme::mix(m_look.outline, Qt::white, .85), 1.2));
    for (const auto &id : list)
        for (const auto &to : m_layout.nodes.value(id).links)
            if (spots.contains(to) && known(id) && known(to)) p.drawLine(spots.value(id), spots.value(to));
    const auto connected = sim.connected.isEmpty() ? QString("playercomp") : sim.connected;
    QList<QRectF> taken;
    for (const auto &id : list) {
        const auto c = spots.value(id);
        const bool own = id == "playercomp", here = id == connected && !sim.connected.isEmpty(), admin = own || sim.admins.contains(id);
        auto color = own ? m_look.self : here ? QColor(Qt::white) : m_look.highlight;
        if (!known(id)) {
            p.setPen(QPen(m_look.muted, 1, Qt::DotLine));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(c, 8, 8);
        } else {
            if (admin || id == m_hover) {
                QRadialGradient glow(c, 24);
                auto light = color;
                light.setAlpha(id == m_hover ? 150 : 90);
                glow.setColorAt(0, light);
                light.setAlpha(0);
                glow.setColorAt(1, light);
                p.setPen(Qt::NoPen);
                p.setBrush(glow);
                p.drawEllipse(c, 24, 24);
            }
            p.setPen(QPen(color, 2));
            p.setBrush(m_look.back);
            p.drawEllipse(c, 11, 11);
            p.setPen(Qt::NoPen);
            p.setBrush(color);
            // 已有管理员权限的节点为实心。
            p.drawEllipse(c, admin ? 8 : 4, admin ? 8 : 4);
            if (here) {
                p.setPen(QPen(Qt::white, 1.4));
                p.setBrush(Qt::NoBrush);
                p.drawEllipse(c, 15, 15);
            }
            if (id == sim.latest && !here) {
                p.setPen(QPen(theme::mix(color, Qt::white, .4), 1, Qt::DashLine));
                p.setBrush(Qt::NoBrush);
                p.drawEllipse(c, 16, 16);
            }
            if (unread.contains(id)) {
                p.setPen(QPen(m_look.back, 1.5));
                p.setBrush(QColor(255, 110, 90));
                p.drawEllipse(c + QPointF(10, -10), 5, 5);
            }
        }
        if (hasFocus() && id == m_current) {
            p.setPen(QPen(Qt::white, 1, Qt::DotLine));
            p.setBrush(Qt::NoBrush);
            p.drawRect(QRectF(c - QPointF(18, 18), QSizeF(36, 36)));
        }
        const auto &node = m_layout.nodes.value(id);
        if (labels) {
            const auto name = p.fontMetrics().elidedText(own && node.name.isEmpty() ? tr("你的计算机") : node.name.isEmpty() ? id : node.name, Qt::ElideRight, 130);
            const double w = p.fontMetrics().horizontalAdvance(name) + 4;
            QRectF box(qBound(2., c.x() - w / 2, qMax(2., width() - w - 2)), c.y() + 16, w, 15);
            // 名称相互重叠时只保留先出现的，悬停仍可查看。
            const bool clash = std::any_of(taken.cbegin(), taken.cend(), [&](const QRectF &r) { return r.intersects(box); });
            if (!clash || id == m_hover) {
                taken.append(box);
                p.setPen(known(id) ? m_look.text : m_look.muted);
                p.drawText(box, Qt::AlignCenter, name);
            }
        }
    }
    if (const auto node = m_layout.nodes.value(m_hover); !m_hover.isEmpty() && spots.contains(m_hover)) {
        const auto c = spots.value(m_hover);
        const auto text = (node.name.isEmpty() ? m_hover : node.name) + "\n" + (node.ip.isEmpty() ? tr("随机 IP") : node.ip) + "\nID " + m_hover;
        auto box = p.fontMetrics().boundingRect(QRect(0, 0, 260, 90), Qt::AlignLeft, text).adjusted(-7, -5, 7, 5);
        box.moveTo(int(c.x() + 20 + box.width() > width() ? c.x() - 20 - box.width() : c.x() + 20), qBound(4, int(c.y()) - 10, qMax(4, height() - box.height() - 4)));
        p.setPen(m_look.outline);
        p.setBrush(QColor(0, 0, 0, 220));
        p.drawRect(box);
        p.setPen(m_look.text);
        p.drawText(box.adjusted(7, 5, -7, -5), Qt::AlignLeft, text);
    }
}

void NetMapView::mouseMoveEvent(QMouseEvent *event)
{
    const auto id = at(event->position());
    if (id == m_hover) return;
    m_hover = id;
    setCursor(id.isEmpty() ? Qt::ArrowCursor : Qt::PointingHandCursor);
    update();
}

void NetMapView::leaveEvent(QEvent *)
{
    m_hover.clear();
    update();
}

void NetMapView::mousePressEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton) return;
    if (const auto id = at(event->position()); !id.isEmpty()) {
        m_current = id;
        emit activated(id);
    }
}

void NetMapView::contextMenuEvent(QContextMenuEvent *event)
{
    const auto id = event->reason() == QContextMenuEvent::Keyboard ? m_current : at(event->pos());
    if (!id.isEmpty()) emit menuRequested(id, event->reason() == QContextMenuEvent::Keyboard ? mapToGlobal(center(id).toPoint()) : event->globalPos());
}

void NetMapView::keyPressEvent(QKeyEvent *event)
{
    const auto list = drawn();
    const int n = list.size(), i = list.indexOf(m_current);
    const bool next = event->key() == Qt::Key_Right || event->key() == Qt::Key_Down, back = event->key() == Qt::Key_Left || event->key() == Qt::Key_Up;
    if (n && (next || back)) {
        m_current = list.at(((i < 0 ? 0 : i + (next ? 1 : -1)) + n) % n);
        m_hover = m_current;
        const auto &node = m_layout.nodes.value(m_current);
        setAccessibleDescription(node.name + " " + m_current);
        update();
    } else if (!m_current.isEmpty() && (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)) emit activated(m_current);
    else QWidget::keyPressEvent(event);
}

void NetMapView::focusInEvent(QFocusEvent *event) { QWidget::focusInEvent(event); update(); }
void NetMapView::focusOutEvent(QFocusEvent *event) { QWidget::focusOutEvent(event); update(); }
}
