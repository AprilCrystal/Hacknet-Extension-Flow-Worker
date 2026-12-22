#include "MapView.h"

#include <QContextMenuEvent>
#include <cmath>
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
        const auto dest = data(3).toRectF().translated(pos()-data(4).toPointF());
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
            font.setPixelSize(qBound(size,qRound(size/qMax(0.5,lod)),size+3));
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
        const bool jump = hover && !head && data(3).isValid();
        if (jump) {
            p->setPen(QPen(QColor("#ffbf62"),1.8));
            const auto at = QPointF(r.right()-17,14);
            p->drawLine(at-QPointF(6,0),at+QPointF(5,0));
            p->drawPolyline(QPolygonF{at+QPointF(0,-5),at+QPointF(5,0),at+QPointF(0,5)});
        }
        const bool mod = node.mod;
        line(node.title, head ? 29 : (lod < 0.55 || node.detail.isEmpty() ? 13 : 3), QColor("#ececec"), head ? 16 : 13, true, mod || jump ? 24 : 0);
        if (mod && !jump && lod >= 0.55) {
            p->setPen(QColor("#bc9ad6"));
            p->drawText(QRectF(r.width()-31, 3, 24, 21), Qt::AlignCenter, "PF");
        }
        if (lod >= 0.55 && !node.detail.isEmpty())
            line(node.detail, head ? 54 : 24, head ? QColor("#b4b9bf") : color, 12);
    }
};

// Keep the head and stroke together so zoom, selection and axis movement
// cannot separate them. Endpoints live in the same scene until its next clear.
class Connector final : public QGraphicsPathItem
{
public:
    NodeItem *source, *target;
    QPointF end, direction;
    QColor ink;
    bool dashed;

    Connector(NodeItem *from, NodeItem *to, QList<QPointF> points, QColor color, bool dash)
        : source(from), target(to), ink(color), dashed(dash)
    {
        points.erase(std::unique(points.begin(),points.end()),points.end());
        if (points.size() < 2) return;
        setAcceptedMouseButtons(Qt::NoButton);
        setZValue(1);
        end = points.last();
        auto unit = [](QPointF v) { return v / std::hypot(v.x(),v.y()); };
        direction = unit(end - points.at(points.size()-2));
        QPainterPath line(points.first());
        for (int i = 1; i+1 < points.size(); ++i) {
            const auto p = points.at(i);
            const auto in = p - points.at(i-1), out = points.at(i+1) - p;
            const double r = qMin(7.,qMin(std::hypot(in.x(),in.y()),std::hypot(out.x(),out.y())) / 3);
            line.lineTo(p - r*unit(in));
            line.quadTo(p,p + r*unit(out));
        }
        line.lineTo(end);
        setPath(line);
    }
    QRectF boundingRect() const override { return path().boundingRect().adjusted(-12,-12,12,12); }
    void paint(QPainter *p, const QStyleOptionGraphicsItem *, QWidget *) override
    {
        if (path().isEmpty()) return;
        const bool active = (source && source->isSelected()) || (target && target->isSelected());
        const auto color = active ? QColor("#ffbf62") : ink;
        const double scale = QStyleOptionGraphicsItem::levelOfDetailFromTransform(p->worldTransform());
        const double width = qBound(1.5,1.3/qMax(.1,scale),3.0);
        p->setPen(QPen(color, active ? width+1.4 : width, dashed ? Qt::DashLine : Qt::SolidLine,
                       Qt::RoundCap,Qt::RoundJoin));
        p->setBrush(Qt::NoBrush);
        p->drawPath(path());
        auto d = direction * qBound(10.,10./qMax(.1,scale),16.);
        auto n = QPointF(-d.y(),d.x()) * .48;
        p->setPen(Qt::NoPen);
        p->setBrush(color);
        p->drawPolygon(QPolygonF{end,end-d+n,end-d-n});
    }
};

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
    QSet<QString> selection;
    auto identity = [](const NodeItem *item) {
        const auto &n = item->node;
        return !n.viewId.isEmpty() ? n.viewId : item->section + "|" + n.key;
    };
    for (auto *item : scene()->selectedItems())
        if (auto *node = dynamic_cast<NodeItem *>(item)) selection.insert(identity(node));
    if (!m_drag.isEmpty()) viewport()->unsetCursor();
    m_drag.clear();
    m_parts.clear();
    scene()->clear();
    m_positions.clear();
    setRenderHint(QPainter::Antialiasing);
    arrangeSections();
    QMap<QPair<int,int>,NodeItem *> nodes;
    NodeItem *source = nullptr, *target = nullptr;
    auto arrow = [&](QList<QPointF> points, QColor color, bool dash = false) {
        scene()->addItem(new Connector(source,target,points,color,dash));
    };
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
        // A fork has no unique jump target.
        if (!folded) {
            QSet<int> seen;
            for (const auto &edge : s.edges) {
                if (seen.contains(edge.from)) destinations.remove(edge.from);
                seen.insert(edge.from);
            }
        }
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
            item->setData(4,item->pos());
            scene()->addItem(item);
            nodes.insert({i,j},item);
            if (selection.contains(identity(item))) item->setSelected(true);
        }
        if (folded) {
            collect();
            continue;
        }
        source = target = nullptr;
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
                arrow({{origin.x() + prev.right(), axis}, {box.left(), axis}}, QColor("#767c82"));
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
            source = nodes.value({i,edge.from});
            target = nodes.value({i,edge.to});
            const auto &src = s.nodes.at(edge.from);
            const auto &dst = s.nodes.at(edge.to);
            const auto a = src.box.translated(origin);
            const auto b = dst.box.translated(origin);
            QColor ink(edge.loop ? "#c18ddb" : "#89a4ae");
            if (!edge.from) {
                if (edge.to == 1)
                    arrow({{a.right(), y + 56}, {b.left(), y + 56}}, ink);
                continue;
            }
            const bool adjacent = qAbs(b.top()-a.top()) == 76;
            if (!edge.loop && adjacent && src.kind == K::File && dst.kind == K::Condition &&
                fanout[edge.from] > 1 && src.group == dst.group) {
                const double y1 = s.upward ? a.top() : a.bottom();
                const double y2 = s.upward ? b.bottom() : b.top();
                const double mid = (y1+y2)/2;
                arrow({{a.center().x(),y1},{a.center().x(),mid},{b.center().x(),mid},
                       {b.center().x(),y2}},ink);
                continue;
            }
            if (!edge.loop && a.top() == b.top() && b.left() > a.right() && src.group == dst.group) {
                arrow({{a.right(), a.center().y()}, {b.left(), b.center().y()}}, QColor("#d3a364"));
                continue;
            }
            if (!edge.loop && adjacent && a.x() == b.x() && fanout[edge.from] == 1) {
                arrow({{a.center().x(), s.upward ? a.top() : a.bottom()},
                                {b.center().x(), s.upward ? b.bottom() : b.top()}}, ink);
                continue;
            }
            if (a.x() != b.x()) {
                const bool forward = b.left() > a.left();
                const double x1 = forward ? a.right() + 36 : a.left() - 36;
                const double x2 = forward ? b.left() - 40 : b.right() + 40;
                const double track = s.upward ? a.top() - 14 : a.bottom() + 14;
                arrow({{forward ? a.right() : a.left(), a.center().y()}, {x1, a.center().y()},
                                {x1, track}, {x2, track}, {x2, b.center().y()},
                                {forward ? b.left() : b.right(), b.center().y()}}, ink, edge.loop);
                continue;
            }
            double low = qMin(a.center().y(), b.center().y()), high = qMax(a.center().y(), b.center().y());
            bool right = edge.loop;
            double x = 0;
            for (int channel = 0; channel < 8; ++channel) {
                right = bool(channel % 2) != edge.loop;
                const double gap = 28 + 8 * (channel / 2);
                x = right ? a.right() + gap : a.left() - gap;
                if (std::none_of(tracks.cbegin(), tracks.cend(), [&](const Track &t) {
                    return t.x == x && t.parent != edge.from && low <= t.high && high >= t.low;
                }))
                    break;
            }
            tracks.append({edge.from, low, high, x});
            if (!edge.loop && right)
                ink = QColor("#91bba9");
            arrow({{right ? a.right() : a.left(), a.center().y()}, {x, a.center().y()},
                            {x, b.center().y()}, {right ? b.right() : b.left(), b.center().y()}}, ink, edge.loop);
        }
        if (s.truncated) {
            auto *warning = scene()->addSimpleText(tr("触发链过长，已限制展开"));
            warning->setBrush(QColor("#e4ad62"));
            warning->setPos(origin.x(), y + 90);
        }
        collect();
    }
    // A long return cannot travel vertically through another branch row.
    // Reserve external channels by occupied span, reusing only disjoint runs.
    QList<QList<QPair<double,double>>> channels;
    auto externalX = [&](double a, double b) {
        if (a > b) std::swap(a,b);
        int lane = 0;
        for (const auto &runs : std::as_const(channels)) {
            if (std::none_of(runs.cbegin(),runs.cend(),[&](auto run) {
                return run.first-10 <= b && run.second+10 >= a;
            })) break;
            ++lane;
        }
        if (lane == channels.size()) channels.append(QList<QPair<double,double>>{});
        channels[lane].append({a,b});
        return -46. - 14*lane;
    };
    QMap<double, int> mergeTracks;
    for (const auto &route : std::as_const(m_flow.routes)) {
        const auto &src = m_flow.sections.at(route.from);
        const auto &dst = m_flow.sections.at(route.to);
        if (!m_positions.contains(src.path) || !m_positions.contains(dst.path))
            continue;
        const auto a = m_positions.value(src.path);
        const auto b = m_positions.value(dst.path);
        const int destination = m_folded.contains(dst.path) ? 0 : route.targetNode;
        source = nodes.value({route.from,0});
        target = nodes.value({route.to,destination});
        const auto box = dst.nodes.at(destination).box.translated(b);
        const QColor ink(route.merge ? "#83c9ac" : route.branch || route.loop ? "#bc9ad6" : "#7798b2");
        const bool sharedGap = a.y() == b.y() ||
            (src.upward && !dst.upward && b.y()-a.y() == 188) ||
            (dst.upward && !src.upward && a.y()-b.y() == 188);
        if (!src.phase.isEmpty() && src.phase == dst.phase && !route.loop && sharedGap) {
            const int channel = route.merge ? mergeTracks[a.y()]++ % 3 : 0;
            const double track = a.y() + (src.upward ? (route.branch ? 144 : 126)
                                                      : (route.merge ? -16 - channel * 13 : -55));
            const auto start = a + QPointF(route.merge ? 126 + channel * 22 : route.branch ? 56 : 90,
                                           src.upward ? 84 : 0);
            if (destination) {
                const double x = box.left() - 36;
                arrow({start, {start.x(), track}, {x, track}, {x, box.center().y()},
                                {box.left(), box.center().y()}}, ink);
            } else {
                const double x = box.left() + (route.merge ? 156 : 68);
                arrow({start, {start.x(), track}, {x, track},
                                {x, dst.upward ? box.bottom() : box.top()}}, ink, route.branch && !route.merge);
            }
        } else if (!route.branch && !route.loop && !destination && a.x() == 0 && b.x() == 0 &&
                   route.to == route.from + 1 && dst.phase.isEmpty() && src.phase.isEmpty()) {
            arrow({a + QPointF(104, 84), b + QPointF(104, 0)}, ink);
        } else {
            const double sy = src.phase.isEmpty() ? a.y() + 62 : a.y() + (src.upward ? 128 : -16);
            const double dy = dst.phase.isEmpty() ? b.y() - 14 : b.y() + (dst.upward ? 120 : -14);
            const double x = externalX(sy,dy);
            const auto start = a + (src.phase.isEmpty() ? QPointF(0,62) : QPointF(62, src.upward ? 84 : 0));
            if (destination) {
                arrow({start,{start.x(),sy},{x,sy},{x,dy},{box.left()-34,dy},
                       {box.left()-34,box.center().y()},{box.left(),box.center().y()}},ink,route.loop);
            } else {
                const double entry = box.left()+ (route.merge ? 156 : 96);
                arrow({start,{start.x(),sy},{x,sy},{x,dy},{entry,dy},
                       {entry,dst.upward ? box.bottom() : box.top()}},ink,route.branch || route.loop);
            }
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

void MapView::moveAxes(QPoint pos)
{
    auto at = mapToScene(pos);
    auto delta = at - m_dragLast;
    for (const auto &axis : std::as_const(m_drag))
        for (auto *item : m_parts.value(axis))
            item->moveBy(delta.x(), delta.y());
    m_dragLast = at;
}

void MapView::fitSelection()
{
    QRectF bounds;
    for (auto *item : scene()->selectedItems())
        bounds |= item->sceneBoundingRect();
    if (bounds.isEmpty()) return;
    bounds.adjust(-54,-48,54,48);
    zoom(qMin(120,int(100*qMin(viewport()->width()/bounds.width(),viewport()->height()/bounds.height()))));
    centerOn(bounds.center());
}

void MapView::keyPressEvent(QKeyEvent *event)
{
    if (event->modifiers() == Qt::NoModifier && !m_positions.isEmpty()) {
        switch (event->key()) {
        case Qt::Key_Escape:
            if (!m_drag.isEmpty()) rebuild();
            else scene()->clearSelection();
            return;
        case Qt::Key_Home: alignStart(); return;
        case Qt::Key_F:
            if (scene()->selectedItems().isEmpty()) fit();
            else fitSelection();
            return;
        }
    }
    QGraphicsView::keyPressEvent(event);
}

void MapView::toggle(const QString &path)
{
    const auto anchor = m_positions.value(path);
    const auto center = mapToScene(viewport()->rect().center());
    if (!m_folded.remove(path))
        m_folded.insert(path);
    rebuild();
    centerOn(center + m_positions.value(path) - anchor);
}

bool MapView::handleToggle(QPoint point)
{
    auto *item = dynamic_cast<NodeItem *>(itemAt(point));
    if (!item)
        return false;
    const auto local = item->mapFromScene(mapToScene(point));
    if (!item->head && local.x() >= item->rect().right()-30 && local.y() <= 28 && item->data(3).isValid()) {
        const auto dest = item->data(3).toRectF().center()+item->pos()-item->data(4).toPointF();
        centerOn(dest);
        if (auto *next = dynamic_cast<NodeItem *>(scene()->itemAt(dest,transform()))) {
            scene()->clearSelection();
            next->setSelected(true);
            m_picking = true;
            emit elementPicked({next->node.path,next->node.ordinal});
            m_picking = false;
        }
        return true;
    }
    if (!item->head || local.x() < 172 || local.y() > 30) {
        if (item->head && item->node.kind == K::Floating) {
            if (!item->isSelected()) {
                scene()->clearSelection();
                item->setSelected(true);
            }
            for (auto *part : scene()->selectedItems()) {
                auto *selected = dynamic_cast<NodeItem *>(part);
                if (selected && selected->node.kind == K::Floating)
                    m_drag.append(selected->section);
            }
            m_dragStart = m_dragLast = mapToScene(point);
            viewport()->setCursor(Qt::ClosedHandCursor);
            return true;
        }
        m_picking = true;
        emit elementPicked({item->node.path, item->node.ordinal});
        m_picking = false;
        return false;
    }
    const auto path = item->section;
    toggle(path);
    return true;
}

void MapView::highlight(ElementRef ref)
{
    if (m_picking) return;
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
    if (!scene()->selectedItems().isEmpty())
        menu.addAction(tr("聚焦选区"),this,&MapView::fitSelection);
    menu.addAction(tr("适应画布"), this, &MapView::fit);
    menu.addAction(tr("回到起点"), this, &MapView::alignStart);
    menu.exec(event->globalPos());
}
}
