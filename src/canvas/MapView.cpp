#include "MapView.h"

#include <QContextMenuEvent>
#include <QGraphicsRectItem>
#include <QMenu>
#include <QBuffer>
#include <QGraphicsSceneHoverEvent>
#include <QTimer>
#include <QStyleOptionGraphicsItem>

namespace hefw {
namespace {
using K = FlowKind;

QColor accent(K kind)
{
    switch (kind) {
    case K::Start: return QColor("#e4ad62");
    case K::Branch: return QColor("#bc9ad6");
    case K::Mission: case K::File: return QColor("#83b7db");
    case K::Condition: return QColor("#a99ed7");
    case K::Missing: return QColor("#eb8780");
    case K::Mounted: case K::Trigger: return QColor("#e4ad62");
    default: return QColor("#93bea8");
    }
}

class NodeItem final : public QGraphicsRectItem
{
public:
    FlowNode node;
    QString section;
    bool head, folded, stale;
    int number;

    NodeItem(const FlowNode &source, const QString &path, int order, bool collapsed, bool outdated)
        : QGraphicsRectItem(QRectF({}, source.box.size())), node(source), section(path),
          head(order >= 0), folded(collapsed), stale(outdated), number(order)
    {
        setFlag(ItemIsSelectable);
        setAcceptHoverEvents(true);
        setToolTip("<qt>" + node.tooltip.toHtmlEscaped().replace("\n", "<br>") + "</qt>");
        setData(0, node.path);
        setData(1, int(node.kind));
        setZValue(3);
    }

    void hoverEnterEvent(QGraphicsSceneHoverEvent *event) override
    {
        QGraphicsRectItem::hoverEnterEvent(event);
        const auto dest = data(3).toRectF();
        if (dest.isEmpty() || scene()->views().isEmpty()) return;
        auto *view = scene()->views().first();
        QString html = "<qt>" + node.tooltip.left(800).toHtmlEscaped().replace("\n","<br>");
        if (!view->mapToScene(view->viewport()->rect()).boundingRect().contains(dest)) {
            QImage image(340,148,QImage::Format_RGB32);
            image.fill(QColor("#191a1c"));
            QPainter painter(&image);
            painter.setRenderHint(QPainter::Antialiasing);
            scene()->render(&painter,QRectF(0,0,340,148),
                            QRectF(dest.left()-34,dest.top()-38,425,185));
            painter.end();
            QBuffer buffer;
            buffer.open(QIODevice::WriteOnly);
            image.save(&buffer,"PNG");
            html += "<br><img src='data:image/png;base64," + QString::fromLatin1(buffer.data().toBase64()) + "'>";
        }
        setToolTip(html + "</qt>");
    }

    void paint(QPainter *p, const QStyleOptionGraphicsItem *option, QWidget *) override
    {
        const auto color = stale ? QColor("#f48c79") : accent(node.kind);
        const bool hover = option->state & QStyle::State_MouseOver;
        const auto r = rect();
        p->setPen(QPen(isSelected() ? QColor("#ffffff") : hover || head || node.kind == K::Trigger ||
                       node.kind == K::Mounted ? color : QColor("#46494d"), 1));
        p->setBrush(hover || isSelected() ? QColor("#323539") : QColor("#242629"));
        p->drawRoundedRect(r, 3, 3);
        p->fillRect(QRectF(0, 2, 3, r.height() - 4), color);
        const auto lod = QStyleOptionGraphicsItem::levelOfDetailFromTransform(p->worldTransform());
        auto line = [&](QString text, int y, QColor ink, int size, bool bold = false, int reserve = 0) {
            QFont font("Segoe UI");
            font.setPixelSize(size);
            font.setBold(bold);
            p->setFont(font);
            p->setPen(ink);
            int width = int(r.width()) - 22 - reserve;
            p->drawText(QRect(12, y, width, 21), Qt::AlignVCenter | Qt::AlignLeft,
                        p->fontMetrics().elidedText(text, Qt::ElideMiddle, width));
        };
        if (head) {
            auto label = node.kind == K::Resource ? MapView::tr("资源") : node.kind == K::Floating ? MapView::tr("游离轴  ·  拖动") : node.kind == K::Start ? MapView::tr("扩展入口") :
                (node.kind == K::Branch ? MapView::tr("分支") : MapView::tr("任务")) +
                QString("  %1").arg(number, 2, 10, QChar('0'));
            if (stale)
                label += MapView::tr("  ·  已过期");
            line(label, 5, color, 12, true, 32);
            p->setPen(color);
            p->drawText(QRect(176, 4, 28, 22), Qt::AlignCenter, folded ? "+" : "−");
        }
        const bool mod = node.mod;
        line(node.title, head ? 29 : 3, QColor("#ececec"), head ? 16 : 13, true, mod ? 24 : 0);
        if (mod && lod >= 0.55) {
            p->setPen(QColor("#bc9ad6"));
            p->drawText(QRectF(r.width()-31, 3, 24, 21), Qt::AlignCenter, "PF");
        }
        if (lod >= 0.55)
            line(node.detail, head ? 54 : 24, head ? QColor("#b4b9bf") : color, 12);
    }
};

void arrow(QGraphicsScene *scene, const QList<QPointF> &points, QColor color, bool dashed = false)
{
    QPainterPath path(points.first());
    for (int i = 1; i < points.size(); ++i)
        path.lineTo(points[i]);
    auto *edge = scene->addPath(path, QPen(color, 1.4, dashed ? Qt::DashLine : Qt::SolidLine));
    edge->setAcceptedMouseButtons(Qt::NoButton);
    edge->setZValue(1);
    auto end = points.last();
    const auto unit = QLineF(points[points.size() - 2], end).unitVector();
    const auto d = unit.p2() - unit.p1();
    const auto n = QPointF(-d.y(), d.x());
    auto *tip = scene->addPolygon(QPolygonF{end, end - 10*d + 5*n, end - 10*d - 5*n},
                                  Qt::NoPen, color);
    tip->setZValue(2);
    tip->setAcceptedMouseButtons(Qt::NoButton);
}
}

void MapView::setFlow(const FlowLayout &flow, const QString &only)
{
    const bool newTab = only != m_only;
    if (m_flow.sections.isEmpty() || newTab)
        m_align = true;
    if (flow.sections.isEmpty())
        m_folded.clear();
    if (m_flow.sections.isEmpty() && only.isEmpty()) {
        int total = 0;
        for (const auto &s : flow.sections) {
            if (s.nodes.size() > 45 || total + s.nodes.size() > 600)
                m_folded.insert(s.path);
            else
                total += s.nodes.size();
        }
    }
    m_flow = flow;
    m_only = only;
    setProperty("stale", !flow.stale.isEmpty());
    rebuild();
    if (newTab && m_parts.contains(only))
        focusNode(only, 0);
}

void MapView::arrangeSections()
{
    const auto &sections = m_flow.sections;
    QString only = m_only, phase;
    for (const auto &s : sections)
        if (s.path == only && s.floating())
            only = s.owner;
    for (const auto &s : sections)
        if (s.path == only)
            phase = s.phase;
    double top = 0;
    for (const auto &first : sections) {
        if (first.floating() || m_positions.contains(first.path))
            continue;
        if (!only.isEmpty() && first.path != only && (phase.isEmpty() || first.phase != phase))
            continue;
        if (first.phase.isEmpty()) {
            m_positions[first.path] = {0, top};
            top += m_folded.contains(first.path) ? 132 : first.height + 44;
            continue;
        }
        QMap<int, QList<const FlowSection *>> rows;
        for (const auto &s : sections)
            if (s.phase == first.phase)
                rows[s.upward ? 0 : s.lane].append(&s);
        double y = top + 44, right = 0;
        for (auto [lane, list] : rows.asKeyValueRange()) {
            double height = 112, x = 0;
            for (auto s : list)
                if (!m_folded.contains(s->path))
                    height = qMax(height, s->height);
            if (!lane)
                y += height - 112;
            else {
                for (const auto &edge : m_flow.routes) {
                    const auto &src = sections.at(edge.from);
                    if (&sections.at(edge.to) == list.first() && src.phase == first.phase &&
                        m_positions.contains(src.path) && !edge.loop) {
                        x = m_positions.value(src.path).x() + 120;
                        break;
                    }
                }
            }
            for (auto s : list) {
                m_positions[s->path] = {x, y};
                x += (m_folded.contains(s->path) || s->groups.isEmpty() ? 208 : s->groups.last().right()) + 60;
            }
            right = qMax(right, x - 60);
            y += lane ? height + 76 : 188;
        }
        auto *frame = scene()->addRect(-22, top, right + 44, y - top - 24,
                                        QPen(QColor("#465867")), QColor("#1a1d21"));
        frame->setZValue(-2);
        frame->setAcceptedMouseButtons(Qt::NoButton);
        auto *title = scene()->addSimpleText("PHASE   /   " + first.phaseName, QFont("Segoe UI", 11, QFont::DemiBold));
        title->setPos(0, top + 8);
        title->setBrush(QColor("#99bdd7"));
        title->setAcceptedMouseButtons(Qt::NoButton);
        top = y + 28;
    }
    for (const auto &s : sections) {
        if (s.floating() && (only.isEmpty() || m_positions.contains(s.owner) || s.path == m_only))
            m_positions[s.path] = m_positions.value(s.owner) + s.offset;
    }
}

void MapView::rebuild()
{
    const auto old = mapToScene(viewport()->rect().center());
    m_drag.clear();
    m_parts.clear();
    scene()->clear();
    m_positions.clear();
    setRenderHint(QPainter::Antialiasing);
    arrangeSections();
    for (int i = 0; i < m_flow.sections.size(); ++i) {
        const auto &s = m_flow.sections.at(i);
        if (!m_positions.contains(s.path))
            continue;
        const bool folded = m_folded.contains(s.path);
        const auto origin = m_positions.value(s.path);
        const double y = origin.y();
        QSet<QGraphicsItem *> before;
        if (s.floating()) {
            auto items = scene()->items();
            before = QSet<QGraphicsItem *>(items.begin(), items.end());
        }
        auto collect = [&] {
            if (s.floating()) {
                for (auto *part : scene()->items())
                    if (!before.contains(part)) {
                        part->setZValue(part->zValue() + 10);
                        m_parts[s.path].append(part);
                    }
            }
        };
        QMap<int,QRectF> destinations;
        if (!folded)
            for (const auto &edge : s.edges)
                if (edge.from && !destinations.contains(edge.from))
                    destinations[edge.from] = s.nodes.at(edge.to).box.translated(origin);
        for (const auto &edge : std::as_const(m_flow.routes)) {
            if (edge.from != i) continue;
            const auto &dest = m_flow.sections.at(edge.to);
            if (!m_positions.contains(dest.path)) continue;
            destinations[0] = dest.nodes.at(m_folded.contains(dest.path) ? 0 : edge.targetNode).box.translated(m_positions.value(dest.path));
            if (!edge.branch) break;
        }
        for (int j = 0; j < (folded ? 1 : s.nodes.size()); ++j) {
            const auto &n = s.nodes.at(j);
            auto *item = new NodeItem(n, s.path, j == 0 ? i : -1, folded, m_flow.stale.contains(n.path));
            item->setData(2, j);
            if (destinations.contains(j)) item->setData(3,destinations.value(j));
            if (n.kind == K::Action || n.kind == K::Mounted) {
                for (const auto &axis : std::as_const(m_flow.sections)) {
                    if (axis.floating() && m_positions.contains(axis.path) && axis.nodes.first().path == n.path &&
                        axis.nodes.first().ordinal == n.ordinal && axis.path != s.path) {
                        item->setData(3,axis.nodes.first().box.translated(m_positions.value(axis.path)));
                        break;
                    }
                }
            }
            item->setPos(origin + n.box.topLeft());
            scene()->addItem(item);
        }
        if (folded) {
            collect();
            continue;
        }
        QMap<double, double> times;
        for (const auto &n : s.nodes)
            if (n.seconds > 0)
                times.insert(n.box.left(), n.seconds);
        for (int j = 0; j < s.groups.size(); ++j) {
            const auto box = s.groups.at(j).translated(origin);
            const QColor color(j % 2 ? "#514b62" : "#3b554e");
            auto *frame = scene()->addRect(box, QPen(color), QColor("#1c1e21"));
            frame->setAcceptedMouseButtons(Qt::NoButton);
            auto *label = scene()->addSimpleText(QFontMetrics(QFont("Segoe UI", 10)).elidedText(s.groupNames.value(j), Qt::ElideRight, 146) + "   ·   0 s", QFont("Segoe UI", 10));
            label->setBrush(QColor("#a5abb0"));
            label->setToolTip(s.groupNames.value(j));
            const double axis = s.upward ? box.bottom() - 15 : box.top() + 15;
            label->setPos(box.left() + 16, axis - 10);
            label->setAcceptedMouseButtons(Qt::NoButton);
            if (box.width() > 300) {
                scene()->addLine(box.left() + 220, axis, box.right() - 12, axis, QPen(color));
                for (auto t = times.lowerBound(box.left()); t != times.cend() && t.key() < box.right(); ++t) {
                    const auto x = t.key();
                    scene()->addLine(x, axis, x, s.upward ? box.top() + 5 : box.bottom() - 5, QPen(color, 1, Qt::DotLine));
                    auto *tick = scene()->addSimpleText(QString("+%1 s").arg(t.value(), 0, 'g', 6),
                                                       QFont("Consolas", 10));
                    tick->setPos(x + 6, axis - 10);
                    tick->setBrush(QColor("#e4ad62"));
                    auto *back = scene()->addRect(tick->sceneBoundingRect().adjusted(-4, 0, 4, 0),
                                                  Qt::NoPen, QColor("#1c1e21"));
                    tick->setZValue(1);
                    back->setAcceptedMouseButtons(Qt::NoButton);
                }
            }
            if (j) {
                const auto prev = s.groups.at(j - 1);
                arrow(scene(), {{origin.x() + prev.right(), axis}, {box.left(), axis}}, QColor("#767c82"));
            }
        }
        // Allocate side channels by span. Siblings may share their parent's
        // trunk, but unrelated chains must not look like one continuous line.
        struct Track { int parent; double low, high, x; };
        QList<Track> tracks;
        QMap<int, int> fanout;
        for (const auto &e : s.edges)
            ++fanout[e.from];
        for (const auto &edge : s.edges) {
            const auto &src = s.nodes.at(edge.from);
            const auto &dst = s.nodes.at(edge.to);
            const auto a = src.box.translated(origin);
            const auto b = dst.box.translated(origin);
            QColor ink(edge.loop ? "#c18ddb" : "#89a4ae");
            if (!edge.from) {
                if (edge.to == 1)
                    arrow(scene(), {{a.right(), y + 56}, {b.left(), y + 56}}, ink);
                continue;
            }
            if (!edge.loop && a.top() == b.top() && b.left() > a.right()) {
                arrow(scene(), {{a.right(), a.center().y()}, {b.left(), b.center().y()}}, QColor("#d3a364"));
                continue;
            }
            if (!edge.loop && qAbs(b.top() - a.top()) == 68 && a.x() == b.x() && fanout[edge.from] == 1) {
                arrow(scene(), {{a.center().x(), s.upward ? a.top() : a.bottom()},
                                {b.center().x(), s.upward ? b.bottom() : b.top()}}, ink);
                continue;
            }
            if (a.x() != b.x()) {
                const bool forward = b.left() > a.left();
                const double x1 = forward ? a.right() + 24 : a.left() - 24;
                const double x2 = forward ? b.left() - 24 : b.right() + 24;
                const double track = s.upward ? a.top() - 10 : a.bottom() + 10;
                arrow(scene(), {{forward ? a.right() : a.left(), a.center().y()}, {x1, a.center().y()},
                                {x1, track}, {x2, track}, {x2, b.center().y()},
                                {forward ? b.left() : b.right(), b.center().y()}}, ink, edge.loop);
                continue;
            }
            double low = qMin(a.center().y(), b.center().y()), high = qMax(a.center().y(), b.center().y());
            bool right = edge.loop;
            double x = 0;
            for (int channel = 0; channel < 8; ++channel) {
                right = bool(channel % 2) != edge.loop;
                const double gap = 22 + 10 * (channel / 2);
                x = right ? a.right() + gap : a.left() - gap;
                if (std::none_of(tracks.cbegin(), tracks.cend(), [&](const Track &t) {
                    return t.x == x && t.parent != edge.from && low <= t.high && high >= t.low;
                }))
                    break;
            }
            tracks.append({edge.from, low, high, x});
            if (!edge.loop && right)
                ink = QColor("#91bba9");
            arrow(scene(), {{right ? a.right() : a.left(), a.center().y()}, {x, a.center().y()},
                            {x, b.center().y()}, {right ? b.right() : b.left(), b.center().y()}}, ink, edge.loop);
        }
        if (s.truncated) {
            auto *warning = scene()->addSimpleText(tr("触发链过长，已限制展开"));
            warning->setBrush(QColor("#e4ad62"));
            warning->setPos(origin.x(), y + 90);
        }
        collect();
    }
    int lane = 0;
    QMap<double, int> mergeTracks;
    for (const auto &route : std::as_const(m_flow.routes)) {
        const auto &src = m_flow.sections.at(route.from);
        const auto &dst = m_flow.sections.at(route.to);
        if (!m_positions.contains(src.path) || !m_positions.contains(dst.path))
            continue;
        const auto a = m_positions.value(src.path);
        const auto b = m_positions.value(dst.path);
        const int target = m_folded.contains(dst.path) ? 0 : route.targetNode;
        const auto box = dst.nodes.at(target).box.translated(b);
        const QColor ink(route.merge ? "#83c9ac" : route.branch || route.loop ? "#bc9ad6" : "#7798b2");
        if (!src.phase.isEmpty() && src.phase == dst.phase && !route.loop) {
            const int channel = route.merge ? mergeTracks[a.y()]++ % 3 : 0;
            const double track = a.y() + (src.upward ? (route.branch ? 144 : 126)
                                                      : (route.merge ? -16 - channel * 13 : -55));
            const auto start = a + QPointF(route.merge ? 126 + channel * 22 : route.branch ? 56 : 90,
                                           src.upward ? 84 : 0);
            if (target) {
                const double x = box.left() - 36;
                arrow(scene(), {start, {start.x(), track}, {x, track}, {x, box.center().y()},
                                {box.left(), box.center().y()}}, ink);
            } else {
                const double x = box.left() + (route.merge ? 156 : 68);
                arrow(scene(), {start, {start.x(), track}, {x, track},
                                {x, dst.upward ? box.bottom() : box.top()}}, ink, route.branch && !route.merge);
            }
        } else if (!route.branch && !route.loop && !target && a.x() == 0 && b.x() == 0 &&
                   route.to == route.from + 1 && dst.phase.isEmpty() && src.phase.isEmpty()) {
            arrow(scene(), {a + QPointF(104, 84), b + QPointF(104, 0)}, ink);
        } else {
            double x = -38 - 10 * (lane++ % 4);
            const double sy = src.phase.isEmpty() ? a.y() + 62 : a.y() + (src.upward ? 128 : -16);
            const double dy = dst.phase.isEmpty() ? b.y() - 14 : b.y() + (dst.upward ? 120 : -14);
            const auto start = a + (src.phase.isEmpty() ? QPointF(0,62) : QPointF(62, src.upward ? 84 : 0));
            arrow(scene(), {start, {start.x(), sy}, {x, sy}, {x, dy}, {box.left()-10, dy},
                            {box.left()-10, box.center().y()}, {box.left(), box.center().y()}}, ink, route.branch);
        }
    }
    m_content = scene()->itemsBoundingRect().adjusted(-18, -22, 18, 22);
    setSceneRect(m_content.adjusted(-5000, -5000, 5000, 5000));
    if (m_align && isVisible())
        alignStart();
    else
        centerOn(old);
    viewport()->update();
}

void MapView::alignStart()
{
    if (m_positions.isEmpty())
        return;
    m_align = false;
    const auto scale = transform().m11();
    QPointF corner = m_content.topLeft();
    for (const auto &s : std::as_const(m_flow.sections)) {
        if (!m_positions.contains(s.path))
            continue;
        if (s.floating() && s.path == m_only) {
            corner = m_positions.value(s.path) - QPointF(20, 20);
            break;
        }
        if (s.nodes.first().kind == K::Start && m_only.isEmpty()) {
            corner = QPointF(-82, -22);
            break;
        }
    }
    centerOn(corner + QPointF(viewport()->width(), viewport()->height()) / (2 * scale));
}

void MapView::showEvent(QShowEvent *event)
{
    QGraphicsView::showEvent(event);
    if (m_align)
        alignStart();
}

void MapView::fit()
{
    if (m_positions.isEmpty())
        return;
    zoom(int(100 * qMin(viewport()->width() / m_content.width(), viewport()->height() / m_content.height())));
    centerOn(m_content.center());
}

void MapView::toggle(const QString &path)
{
    if (!m_folded.remove(path))
        m_folded.insert(path);
    rebuild();
}

bool MapView::handleToggle(QPoint point)
{
    auto *item = dynamic_cast<NodeItem *>(itemAt(point));
    if (!item)
        return false;
    const auto local = item->mapFromScene(mapToScene(point));
    if (!item->head || local.x() < 172 || local.y() > 30) {
        if (item->head && item->node.kind == K::Floating) {
            m_drag = item->section;
            m_dragStart = m_dragLast = mapToScene(point);
            viewport()->setCursor(Qt::ClosedHandCursor);
            return true;
        }
        emit elementPicked({item->node.path, item->node.ordinal});
        return false;
    }
    const auto path = item->section;
    toggle(path);
    return true;
}

void MapView::highlight(ElementRef ref)
{
    scene()->clearSelection();
    QGraphicsItem *first = nullptr;
    for (auto *item : scene()->items()) {
        auto *node = dynamic_cast<NodeItem *>(item);
        if (node && node->node.path == ref.path && node->node.ordinal == ref.id) {
            node->setSelected(true);
            if (!first || node->y() < first->y())
                first = node;
        }
    }
    if (first && isVisible())
        ensureVisible(first, 10, 10);
}

void MapView::focusNode(const QString &path, int node)
{
    for (const auto &s : std::as_const(m_flow.sections)) {
        if (path == s.path && node >= 0 && node < s.nodes.size()) {
            if (m_folded.remove(path))
                rebuild();
            const auto point = m_positions.value(path) + s.nodes.at(node).box.center();
            centerOn(point);
            scene()->clearSelection();
            if (auto *item = scene()->itemAt(point, transform()))
                item->setSelected(true);
            return;
        }
    }
}

void MapView::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (auto *node = dynamic_cast<NodeItem *>(itemAt(event->pos()))) {
        if (event->button() == Qt::LeftButton) {
            emit editSource({node->node.path, node->node.ordinal});
            return;
        }
    }
    QGraphicsView::mouseDoubleClickEvent(event);
}

void MapView::contextMenuEvent(QContextMenuEvent *event)
{
    if (m_panned)
        return;
    auto *item = dynamic_cast<NodeItem *>(itemAt(event->pos()));
    QMenu menu(this);
    if (item) {
        auto node = item->node;
        auto section = item->section;
        QStringList selected;
        for (auto *part : scene()->selectedItems()) {
            auto *head = dynamic_cast<NodeItem *>(part);
            if (head && head->head && (head->node.kind == K::Mission || head->node.kind == K::Branch))
                selected.append(head->section);
        }
        selected.sort();
        emit layoutMenu(&menu, section, item->data(2).toInt(), selected);
        emit nodeMenu(&menu, {node.path, node.ordinal});
        menu.addAction(tr("定位源码"), this, [this, node] { emit editSource({node.path, node.ordinal}); });
        menu.addAction(item->folded || m_folded.contains(section) ? tr("展开时间轴") : tr("收起时间轴"),
                       this, [this, section] { toggle(section); });
        if (m_only.isEmpty())
            menu.addAction(tr("在独立标签中打开时间轴"), this, [this, section] { emit timelineRequested(section); });
        menu.addSeparator();
    }
    if (m_only.isEmpty() && !m_flow.sections.isEmpty()) {
        menu.addAction(tr("收起所有时间轴"), this, [this] {
            for (const auto &s : std::as_const(m_flow.sections))
                m_folded.insert(s.path);
            rebuild();
            alignStart();
        });
        menu.addAction(tr("展开所有时间轴"), this, [this] {
            m_folded.clear();
            rebuild();
            alignStart();
        });
    }
    menu.addAction(tr("适应画布"), this, &MapView::fit);
    menu.addAction(tr("回到起点"), this, &MapView::alignStart);
    menu.exec(event->globalPos());
}
}
