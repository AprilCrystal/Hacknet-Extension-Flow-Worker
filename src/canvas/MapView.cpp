#include "MapView.h"
#include "GroupStage.h"

#include <QContextMenuEvent>
#include <cmath>
#include <optional>
#include <QGraphicsRectItem>
#include <QMenu>
#include <QBuffer>
#include <QGraphicsSceneHoverEvent>
#include <QTimer>
#include <QCryptographicHash>
#include <QDataStream>
#include <QStyleOptionGraphicsItem>

namespace hefw {
namespace {
using K = FlowKind;

QColor accent(K kind)
{
    switch (kind) {
    case K::Start: case K::Mounted: case K::Trigger: return theme::kAccent;
    case K::Mission: case K::File: return theme::kBlue;
    case K::Branch: case K::Condition: return theme::kViolet;
    case K::Missing: return theme::kRed;
    default: return theme::kGreen;
    }
}

// 圆角底框。保持为矩形图元，避免与连线混淆。
class Frame final : public QGraphicsRectItem
{
public:
    Frame(const QRectF &box, QColor edge, QColor fill) : QGraphicsRectItem(box)
    {
        setPen(QPen(edge, 1));
        setBrush(fill);
        setAcceptedMouseButtons(Qt::NoButton);
    }
    void paint(QPainter *p, const QStyleOptionGraphicsItem *, QWidget *) override
    {
        p->setPen(pen());
        p->setBrush(brush());
        p->drawRoundedRect(rect(), 8, 8);
    }
};

// 形状与颜色同时区分类型，便于快速扫读，也不只依赖辨色。
void marker(QPainter *p, K kind, QPointF at, const QColor &color)
{
    p->setPen(QPen(color, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p->setBrush(color);
    switch (kind) {
    case K::Condition:
        p->drawPolygon(QPolygonF{at + QPointF(0, -4.5), at + QPointF(4.5, 0), at + QPointF(0, 4.5), at + QPointF(-4.5, 0)});
        break;
    case K::File:
        p->setBrush(Qt::NoBrush);
        p->drawRoundedRect(QRectF(at.x() - 3.6, at.y() - 4.6, 7.2, 9.2), 1.2, 1.2);
        p->drawLine(at + QPointF(-1.2, 0), at + QPointF(1.2, 0));
        break;
    case K::Mounted:
        p->setBrush(Qt::NoBrush);
        p->drawEllipse(at, 4, 4);
        break;
    case K::Missing:
        p->drawLine(at + QPointF(-3.5, -3.5), at + QPointF(3.5, 3.5));
        p->drawLine(at + QPointF(-3.5, 3.5), at + QPointF(3.5, -3.5));
        break;
    case K::Event: case K::Script:
        p->drawRoundedRect(QRectF(at.x() - 3.4, at.y() - 3.4, 6.8, 6.8), 1.4, 1.4);
        break;
    default:
        p->drawEllipse(at, 3.6, 3.6);
    }
}

}

class NodeItem final : public QGraphicsRectItem
{
public:
    FlowNode node;
    QString section;
    bool head, folded, stale;
    // 有可跳转的去向，悬停时更新。
    bool jump = false;
    int number;
    // 与条件文字相接的连线所在的边，依次为上、右、下、左。shared 来自每次重建的跨时间轴连线。
    int sides = 0, shared = 0;

    NodeItem(const FlowNode &source, const QString &path, int order, bool collapsed, bool outdated)
        : QGraphicsRectItem(QRectF({}, source.box.size())), node(source), section(path),
          head(order >= 0), folded(collapsed), stale(outdated), number(order)
    {
        setFlag(ItemIsSelectable);
        setAcceptHoverEvents(true);
        setData(0, node.path);
        setData(1, int(node.kind));
        setZValue(3);
    }

    // 能直接在画布上添加内容的节点，悬停时显示加号。
    bool grows() const
    {
        return head ? node.kind != K::Floating && !stale
            : node.expanded || node.kind == K::Condition || (node.kind == K::Event && node.summary.isEmpty() && node.owner == 0);
    }
    QPointF plus() const
    {
        const auto r = rect();
        return label() ? QPointF(r.center().x(), r.bottom() - 8) : QPointF(r.right() - 14, r.bottom() - 13);
    }
    void paintPlus(QPainter *p) const
    {
        const auto at = plus();
        p->setPen(QPen(theme::kAccent, 1.2));
        p->setBrush(theme::kPanel);
        p->drawEllipse(at, 8, 8);
        p->setPen(QPen(theme::kAccentHover, 1.8, Qt::SolidLine, Qt::RoundCap));
        p->drawLine(at - QPointF(4, 0), at + QPointF(4, 0));
        p->drawLine(at - QPointF(0, 4), at + QPointF(0, 4));
    }

    // 触发条件不画成节点，而是写在箭头上的文字。
    bool label() const { return !head && !node.phrase.isEmpty(); }

    void touch(QPointF scenePoint, bool own)
    {
        const auto at = scenePoint - pos();
        const auto r = rect();
        const double gaps[]{qAbs(at.y() - r.top()), qAbs(at.x() - r.right()), qAbs(at.y() - r.bottom()), qAbs(at.x() - r.left())};
        (own ? sides : shared) |= 1 << (std::min_element(gaps, gaps + 4) - gaps);
    }

    void paintLabel(QPainter *p, bool hover, double lod)
    {
        const auto r = rect();
        const auto color = stale ? theme::kRed : isSelected() ? theme::kAccentHover : theme::kViolet;
        const auto line = isSelected() ? theme::kAccentHover : theme::mix(theme::kMuted, theme::kCanvas, .72);
        const QPointF ends[]{{r.center().x(), r.top()}, {r.right(), r.center().y()}, {r.center().x(), r.bottom()}, {r.left(), r.center().y()}};
        p->setPen(QPen(line, qBound(1.5, 1.3 / qMax(.1, lod), 3.) + (isSelected() ? 1.4 : 0), Qt::SolidLine, Qt::RoundCap));
        for (int i = 0; i < 4; ++i)
            if ((sides | shared) & 1 << i) p->drawLine(ends[i], r.center());
        auto font = theme::font(qBound(12, qRound(12 / qMax(.5, lod)), 15), QFont::DemiBold);
        const auto small = theme::font(11);
        const bool both = !node.clause.isEmpty() && lod >= .55;
        const QFontMetrics title(font), detail(small);
        const int space = int(r.width()) - 18;
        // 单独一句时可以折成两行，附加要求占用第二行。
        const bool wrap = !both && title.horizontalAdvance(node.phrase) > space;
        const int flags = Qt::AlignCenter | (wrap ? Qt::TextWrapAnywhere : 0);
        const auto text = wrap ? title.elidedText(node.phrase, Qt::ElideRight, space * 2 - 24)
                               : title.elidedText(node.phrase, Qt::ElideMiddle, space);
        const auto more = detail.elidedText(node.clause, Qt::ElideRight, space);
        const double width = wrap ? space : qMax(title.horizontalAdvance(text), both ? detail.horizontalAdvance(more) : 0);
        const double height = wrap ? title.height() * 2 : title.height() + (both ? detail.height() : 0);
        QRectF pill(0, 0, width + 16, qMin(r.height(), height + 6));
        pill.moveCenter(r.center());
        p->setPen(QPen(isSelected() ? theme::kAccent : hover ? color : theme::mix(color, theme::kPanel, .4), isSelected() ? 2 : 1));
        p->setBrush(theme::mix(color, theme::kPanel, hover ? .22 : .13));
        p->drawRoundedRect(pill, qMin(12., pill.height() / 2), qMin(12., pill.height() / 2));
        p->setFont(font);
        p->setPen(theme::mix(color, theme::kText, .75));
        auto top = pill.adjusted(8, 3, -8, both ? -3 - detail.height() : -3);
        p->drawText(top, flags, text);
        if (both) {
            p->setFont(small);
            p->setPen(theme::kMuted);
            p->drawText(QRectF(pill.left() + 8, pill.bottom() - 3 - detail.height(), width, detail.height()), Qt::AlignCenter, more);
        }
    }

    void hoverEnterEvent(QGraphicsSceneHoverEvent *event) override
    {
        QGraphicsRectItem::hoverEnterEvent(event);
        if (scene()->views().isEmpty()) return;
        auto *view = static_cast<MapView *>(scene()->views().first());
        jump = !head && !label() && !view->targets(section, data(2).toInt()).isEmpty();
        setToolTip(view->hint(section, data(2).toInt()));
    }

    void paint(QPainter *p, const QStyleOptionGraphicsItem *option, QWidget *) override
    {
        const auto color = stale ? theme::kRed : accent(node.kind);
        const bool hover = option->state & QStyle::State_MouseOver;
        const auto r = rect();
        const auto lod = QStyleOptionGraphicsItem::levelOfDetailFromTransform(p->worldTransform());
        // 远景由时间轴概览代替。
        if (lod * 100 < MapView::kFar - .5) return;
        if (label()) {
            paintLabel(p, hover, lod);
            if (hover && lod >= .4 && grows()) paintPlus(p);
            return;
        }
        const auto fill = hover || isSelected() ? theme::kHover : theme::kRaised;
        const auto edge = isSelected() ? theme::kAccent : hover ? color
            : head || node.kind == K::Trigger || node.kind == K::Mounted ? theme::mix(color, fill, .55) : theme::kOutline;
        const double stroke = isSelected() ? 2 : 1;
        const auto body = r.adjusted(stroke / 2, stroke / 2, -stroke / 2, -stroke / 2);
        QPainterPath shape;
        shape.addRoundedRect(body, 6, 6);
        p->fillPath(shape, fill);
        if (head) {
            p->save();
            p->setClipRect(QRectF(0, 0, r.width(), 27), Qt::IntersectClip);
            p->fillPath(shape, theme::mix(color, fill, .2));
            p->restore();
        }
        p->setPen(QPen(edge, stroke));
        p->setBrush(Qt::NoBrush);
        p->drawPath(shape);
        const int left = head ? 12 : 25, right = head ? 10 : 4;
        auto line = [&](const QString &text, int y, const QColor &ink, int size, QFont::Weight weight, int reserve = 0) {
            auto font = theme::font(qBound(size, qRound(size / qMax(.5, lod)), size + 3), weight);
            const int width = int(r.width()) - left - right - reserve;
            // 稍长的名称先缩小字号，仍放不下再省略。
            for (int i = 0; i < 2 && QFontMetrics(font).horizontalAdvance(text) > width; ++i)
                font.setPixelSize(font.pixelSize() - 1);
            p->setFont(font);
            p->setPen(ink);
            p->drawText(QRect(left, y, width, 21), Qt::AlignVCenter | Qt::AlignLeft,
                        p->fontMetrics().elidedText(text, Qt::ElideMiddle, width));
        };
        const bool single = lod < .55 || node.detail.isEmpty();
        if (head) {
            auto label = node.kind == K::Resource ? MapView::tr("资源") : node.kind == K::Floating ? MapView::tr("游离轴  ·  拖动") : node.kind == K::Start ? MapView::tr("扩展入口") :
                (node.kind == K::Branch ? MapView::tr("分支") : MapView::tr("任务")) +
                QString("  %1").arg(number, 2, 10, QChar('0'));
            if (!node.chapter.isEmpty()) label += "  ·  " + node.chapter;
            if (stale)
                label += MapView::tr("  ·  已过期");
            line(label, 3, color, 12, QFont::DemiBold, 26);
            // 与 handleToggle 的点击区域对应。
            p->setPen(QPen(color, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p->drawPolyline(folded ? QPolygonF{{188, 9.5}, {192, 13.5}, {188, 17.5}}
                                   : QPolygonF{{186, 11.5}, {190, 15.5}, {194, 11.5}});
        } else {
            marker(p, node.kind, {13, single ? r.height() / 2 : 14.5}, color);
        }
        const bool jump = hover && this->jump;
        if (jump) {
            p->setPen(QPen(theme::kAccentHover, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            const auto at = QPointF(r.right()-17,14);
            p->drawLine(at-QPointF(6,0),at+QPointF(5,0));
            p->drawPolyline(QPolygonF{at+QPointF(0,-5),at+QPointF(5,0),at+QPointF(0,5)});
        }
        const bool mod = node.mod;
        line(node.title, head ? 31 : single ? 13 : 4, theme::kText, head ? 15 : 13, QFont::DemiBold, mod || jump ? 24 : 0);
        if (mod && !jump && lod >= .55) {
            const QRectF badge(r.width() - 31, 6, 23, 16);
            p->setPen(Qt::NoPen);
            p->setBrush(theme::mix(theme::kViolet, fill, .25));
            p->drawRoundedRect(badge, 4, 4);
            p->setFont(theme::font(10, QFont::Bold));
            p->setPen(theme::kViolet);
            p->drawText(badge, Qt::AlignCenter, "PF");
        }
        double edgeX = r.width() - 8;
        if (!head && lod >= .55) {
            auto badge = [&](const QString &text, const QColor &ink, double width) {
                const QRectF box(edgeX - width, single ? (r.height() - 16) / 2 : 27, width, 16);
                p->setPen(Qt::NoPen);
                p->setBrush(theme::mix(ink, fill, .18));
                p->drawRoundedRect(box, 4, 4);
                p->setFont(theme::font(10, QFont::DemiBold));
                p->setPen(ink);
                p->drawText(box, Qt::AlignCenter, text);
                edgeX = box.left() - 4;
            };
            if (node.order)
                badge(QString::number(node.order), theme::kMuted, node.order > 99 ? 26 : 20);
            if (node.finish)
                badge(MapView::tr("终点"), theme::kGreen, 32);
        }
        if (lod >= .55 && !node.detail.isEmpty())
            line(node.detail, head ? 54 : 24, theme::kMuted, 12, QFont::Normal, head ? 0 : qMax(0, int(r.width() - 8 - edgeX)));
        if (hover && lod >= .4 && grows()) paintPlus(p);
    }
};

namespace {
// 源码注释。跟随节点，不参与选择和布局。
class NoteItem final : public QGraphicsItem
{
public:
    QString text;
    QRectF box;

    NoteItem(const QString &note, QRectF space) : text(note.simplified()), box(space)
    {
        box.setWidth(qMin(space.width(), QFontMetricsF(theme::font(11)).horizontalAdvance(text) + 20));
        setAcceptedMouseButtons(Qt::NoButton);
        setToolTip("<qt>" + note.left(2000).toHtmlEscaped().replace("\n", "<br>") + "</qt>");
        setZValue(2);
    }
    QRectF boundingRect() const override { return box; }
    void paint(QPainter *p, const QStyleOptionGraphicsItem *, QWidget *) override
    {
        if (QStyleOptionGraphicsItem::levelOfDetailFromTransform(p->worldTransform()) < .55) return;
        p->setPen(Qt::NoPen);
        p->setBrush(theme::mix(theme::kMuted, theme::kCanvas, .2));
        p->drawRoundedRect(box, 4, 4);
        p->setBrush(theme::kMuted);
        p->drawRoundedRect(QRectF(box.left() + 5, box.top() + 4, 2, box.height() - 8), 1, 1);
        p->setFont(theme::font(11));
        p->setPen(theme::mix(theme::kText, theme::kMuted, .4));
        const auto inner = box.adjusted(12, 0, -6, 0);
        p->drawText(inner, Qt::AlignVCenter | Qt::AlignLeft, p->fontMetrics().elidedText(text, Qt::ElideRight, int(inner.width())));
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
    bool dashed, external, hovered = false;
    std::optional<QPointF> junction;

    Connector(NodeItem *from, NodeItem *to, QList<QPointF> points, QColor color, bool dash,
              bool between, bool tap)
        : source(from), target(to), ink(color), dashed(dash), external(between)
    {
        points.erase(std::unique(points.begin(),points.end()),points.end());
        if (points.size() < 2) return;
        setAcceptedMouseButtons(Qt::NoButton);
        setZValue(1);
        if (external) {
            // 扩大悬停命中范围，不拦截画布上的点击和拖动。
            setPen(QPen(Qt::transparent, 10));
            setAcceptHoverEvents(true);
            if (source && target)
                setToolTip((source->section + "  →  " + target->section).toHtmlEscaped());
        }
        end = points.last();
        auto unit = [](QPointF v) { return v / std::hypot(v.x(),v.y()); };
        direction = unit(end - points.at(points.size()-2));
        QPainterPath line(points.first());
        for (int i = 1; i+1 < points.size(); ++i) {
            const auto p = points.at(i);
            if (tap && i == points.size()-2) {
                junction = p;
                line.lineTo(p);
                continue;
            }
            const auto in = p - points.at(i-1), out = points.at(i+1) - p;
            const double r = qMin(7.,qMin(std::hypot(in.x(),in.y()),std::hypot(out.x(),out.y())) / 3);
            line.lineTo(p - r*unit(in));
            line.quadTo(p,p + r*unit(out));
        }
        line.lineTo(end);
        setPath(line);
    }
    QPainterPath shape() const override
    {
        // 开放折线的内部留给画布，不把整块矩形都当作连线。
        if (!external) return QGraphicsPathItem::shape();
        QPainterPathStroker hit;
        hit.setWidth(10);
        return hit.createStroke(path());
    }
    void hoverEnterEvent(QGraphicsSceneHoverEvent *event) override
    {
        hovered = true;
        setZValue(1.8);
        QGraphicsPathItem::hoverEnterEvent(event);
    }
    void hoverLeaveEvent(QGraphicsSceneHoverEvent *event) override
    {
        hovered = false;
        setZValue(1);
        QGraphicsPathItem::hoverLeaveEvent(event);
    }
    // 拖动期间改为直线，松开后重新布线。
    void follow()
    {
        if (!source || !target) return;
        junction.reset();
        const auto a = source->sceneBoundingRect(), b = target->sceneBoundingRect();
        const QLineF middle(a.center(),b.center());
        auto edge = [&](const QRectF &r,QPointF fallback) {
            QPointF hit;
            for (const auto &side : {QLineF(r.topLeft(),r.topRight()),QLineF(r.topRight(),r.bottomRight()),
                                     QLineF(r.bottomRight(),r.bottomLeft()),QLineF(r.bottomLeft(),r.topLeft())})
                if (middle.intersects(side,&hit) == QLineF::BoundedIntersection) return hit;
            return fallback;
        };
        const auto from = source->label() ? a.center() : edge(a,a.center());
        end = target->label() ? b.center() : edge(b,b.center());
        const QLineF line(from,end);
        setPos(0,0);
        if (line.length() < 1) { setPath({}); return; }
        direction = {line.dx()/line.length(),line.dy()/line.length()};
        QPainterPath next(from);
        next.lineTo(end);
        setPath(next);
    }
    QRectF boundingRect() const override { return path().boundingRect().adjusted(-12,-12,12,12); }
    void paint(QPainter *p, const QStyleOptionGraphicsItem *, QWidget *) override
    {
        if (path().isEmpty()) return;
        const bool active = hovered || (source && source->isSelected()) || (target && target->isSelected());
        const auto color = active ? theme::kAccentHover : ink;
        const double scale = QStyleOptionGraphicsItem::levelOfDetailFromTransform(p->worldTransform());
        const double width = qBound(1.5,1.3/qMax(.1,scale),3.0);
        const double stroke = (external ? qMax(2.,width) : width) + (active ? 1.4 : 0.);
        // 主线已由最远的一条绘制，短分支平常只画出口，避免遮掉选中路径。
        auto draw = [&] {
            if (junction && !active) p->drawLine(*junction,end);
            else p->drawPath(path());
        };
        p->setBrush(Qt::NoBrush);
        if (external) {
            // 相交不相连：上层线两侧切开下层线，留白在缩小时仍保持可见。
            const double gap = qBound(3., 3.5 / qMax(.1,scale), 8.);
            p->setPen(QPen(theme::kCanvas, stroke + 2*gap, Qt::SolidLine, Qt::FlatCap, Qt::RoundJoin));
            draw();
        }
        p->setPen(QPen(color, stroke, dashed && !hovered ? Qt::DashLine : Qt::SolidLine,
                       Qt::RoundCap,Qt::RoundJoin));
        draw();
        if (junction) {
            const double radius = qBound(4., 3.6 / qMax(.1,scale), 7.);
            p->setPen(Qt::NoPen);
            p->setBrush(color);
            p->drawEllipse(*junction, radius, radius);
        }
        // 条件文字位于箭头中段，箭头画在它触发的动作上。
        if (target && target->label()) return;
        auto d = direction * qBound(10.,10./qMax(.1,scale),16.);
        auto n = QPointF(-d.y(),d.x()) * .48;
        p->setPen(Qt::NoPen);
        p->setBrush(color);
        p->drawPolygon(QPolygonF{end,end-d+n,end-d-n});
    }
};

// 远景。每条时间轴只显示名称和规模，字号随缩放补偿。
class Overview final : public QGraphicsItem
{
public:
    QRectF box;
    QString title, detail;
    QColor color;
    NodeItem *head;

    Overview(const QRectF &space, NodeItem *owner, const QString &summary)
        : box(space), title(owner->node.title), detail(summary),
          color(owner->stale ? theme::kRed : accent(owner->node.kind)), head(owner)
    {
        setAcceptedMouseButtons(Qt::NoButton);
        setZValue(6);
    }
    QRectF boundingRect() const override { return box; }
    QPainterPath shape() const override { return {}; }
    void paint(QPainter *p, const QStyleOptionGraphicsItem *, QWidget *) override
    {
        const double lod = QStyleOptionGraphicsItem::levelOfDetailFromTransform(p->worldTransform());
        const double line = qMin(2 / lod, 24.);
        const auto body = box.adjusted(line/2,line/2,-line/2,-line/2);
        p->setPen(QPen(head->isSelected() ? theme::kAccent : theme::mix(color,theme::kPanel,.5),head->isSelected() ? line : line/2));
        p->setBrush(theme::mix(color,theme::kPanel,.14));
        p->drawRoundedRect(body,8,8);
        // 高度不足时先舍去第二行。
        const auto inner = body.adjusted(10,6,-10,-6);
        const double size = qMin(13 / lod,inner.height() * .7);
        const bool both = !detail.isEmpty() && inner.height() > size * 2.7 && inner.width() * lod > 90;
        p->setFont(theme::font(qRound(size),QFont::DemiBold));
        p->setPen(theme::kText);
        const auto top = both ? QRectF(inner.left(),inner.center().y()-size*1.3,inner.width(),size*1.4) : inner;
        p->drawText(top,Qt::AlignCenter,p->fontMetrics().elidedText(title,Qt::ElideMiddle,int(inner.width())));
        if (!both) return;
        p->setFont(theme::font(qRound(size*.85)));
        p->setPen(theme::kMuted);
        p->drawText(QRectF(inner.left(),inner.center().y()+size*.15,inner.width(),size*1.3),Qt::AlignCenter,
                    p->fontMetrics().elidedText(detail,Qt::ElideRight,int(inner.width())));
    }
};

// 真实游戏当前所在的任务。作为首节点的子图元，随时间轴一起移动。
class LiveMark final : public QGraphicsItem
{
public:
    // 远景时框住整条时间轴。
    QRectF whole;
    LiveMark(NodeItem *head, const QRectF &space) : QGraphicsItem(head), whole(space)
    {
        setAcceptedMouseButtons(Qt::NoButton);
        setData(6,"live");
    }
    QRectF boundingRect() const override { return whole.united(parentItem()->boundingRect()).adjusted(-60,-110,60,60); }
    QPainterPath shape() const override { return {}; }
    void paint(QPainter *p, const QStyleOptionGraphicsItem *, QWidget *) override
    {
        const double lod = QStyleOptionGraphicsItem::levelOfDetailFromTransform(p->worldTransform());
        const bool distant = lod * 100 < MapView::kFar - .5;
        const double line = qMin(2/lod,20.), gap = line * 1.5;
        const auto body = (distant ? whole : static_cast<NodeItem *>(parentItem())->rect()).adjusted(-gap,-gap,gap,gap);
        p->setBrush(Qt::NoBrush);
        p->setPen(QPen(theme::kGreen,line));
        p->drawRoundedRect(body,6+gap,6+gap);
        // 远景时各任务紧挨着，标签会被上一个任务盖住，只留边框。
        if (distant) return;
        const auto font = theme::font(qRound(qBound(11.,11/lod,44.)),QFont::DemiBold);
        const double size = font.pixelSize();
        const auto text = MapView::tr("游戏中");
        const QRectF tag(body.left(),body.top()-size*1.9,QFontMetricsF(font).horizontalAdvance(text)+size*2.1,size*1.7);
        p->setPen(Qt::NoPen);
        p->setBrush(theme::kGreen);
        p->drawRoundedRect(tag,size*.35,size*.35);
        p->setBrush(theme::kCanvas);
        const QPointF at(tag.left()+size*.6,tag.center().y());
        p->drawPolygon(QPolygonF{at-QPointF(0,size*.4),at+QPointF(size*.65,0),at+QPointF(0,size*.4)});
        p->setFont(font);
        p->setPen(theme::kCanvas);
        p->drawText(tag.adjusted(size*1.55,0,0,0),Qt::AlignVCenter | Qt::AlignLeft,text);
    }
};

// 阶段标题。远景时放大到标题栏能容纳的上限。
class PhaseTitle final : public QGraphicsItem
{
public:
    QString text;
    double width;
    PhaseTitle(const QString &name, double space) : text(name), width(qMax(120.,space))
    {
        setAcceptedMouseButtons(Qt::NoButton);
        setZValue(7);
    }
    QRectF boundingRect() const override { return {0,0,width,38}; }
    QPainterPath shape() const override { return {}; }
    void paint(QPainter *p, const QStyleOptionGraphicsItem *, QWidget *) override
    {
        const double lod = QStyleOptionGraphicsItem::levelOfDetailFromTransform(p->worldTransform());
        p->setFont(theme::font(qRound(qBound(14.,12/lod,30.)),QFont::DemiBold));
        p->setPen(theme::kBlue);
        p->drawText(boundingRect(),Qt::AlignVCenter | Qt::AlignLeft,p->fontMetrics().elidedText(text,Qt::ElideRight,int(width)));
    }
};

}

NodeItem *MapView::nodeAt(QPoint at) const
{
    if (!m_far) return dynamic_cast<NodeItem *>(itemAt(at));
    const auto point = mapToScene(at);
    NodeItem *found = nullptr;
    // 游离轴排在最后，叠放时优先。
    for (const auto &s : m_flow.sections)
        if (m_nodes.contains(s.path) && s.extent(m_folded.contains(s.path)).translated(m_positions.value(s.path)).contains(point))
            found = static_cast<NodeItem *>(m_nodes.value(s.path).first());
    return found;
}

bool MapView::pickSection(QMouseEvent *event)
{
    auto *item = nodeAt(event->pos());
    if (!item) return false;
    if (event->modifiers().testFlag(Qt::ControlModifier)) {
        item->setSelected(!item->isSelected());
        return true;
    }
    if (!item->isSelected()) {
        scene()->clearSelection();
        item->setSelected(true);
    }
    m_press = event->pos();
    m_ready = true;
    remember(item->section,0);
    m_picking = true;
    emit elementPicked({item->node.path,item->node.ordinal});
    m_picking = false;
    return true;
}

void MapView::setLive(const QString &mission)
{
    if (m_live == mission) return;
    m_live = mission;
    mark();
}

void MapView::mark()
{
    delete std::exchange(m_mark,nullptr);
    if (m_live.isEmpty() || !m_nodes.contains(m_live)) return;
    for (const auto &s : std::as_const(m_flow.sections)) {
        if (s.path != m_live) continue;
        m_mark = new LiveMark(static_cast<NodeItem *>(m_nodes.value(m_live).first()),
                              s.extent(m_folded.contains(s.path)).translated(-s.nodes.first().box.topLeft()));
        return;
    }
}

void MapView::applyDetail()
{
    for (const auto &parts : std::as_const(m_parts))
        for (auto *item : parts)
            if (!dynamic_cast<NodeItem *>(item))
                item->setVisible(m_far == bool(dynamic_cast<Overview *>(item)));
}

void MapView::drop(const QString &section)
{
    qDeleteAll(m_parts.take(section));
    m_nodes.remove(section);
    m_prints.remove(section);
    m_placed.remove(section);
}

void MapView::repaint()
{
    setBackgroundBrush(theme::kCanvas);
    m_prints.clear();
    m_peek.reset();
    rebuild();
}

// 只包含影响外观的内容。行号、序号和提示在沿用图元时另行更新。
QByteArray MapView::fingerprint(int id) const
{
    const auto &s = m_flow.sections.at(id);
    QByteArray bytes;
    QDataStream out(&bytes,QIODevice::WriteOnly);
    const bool folded = m_folded.contains(s.path);
    out << id << folded << m_notes << s.truncated << s.upward << s.groups << s.groupNames << s.nodes.size() << s.edges.size();
    for (const auto &n : s.nodes) {
        out << int(n.kind) << n.title << n.detail << n.path << n.seconds << n.box << n.group << n.mod << n.order << n.finish
            << n.chapter << n.note << n.phrase << n.clause << n.key << n.viewId << m_flow.stale.contains(n.path);
        if (folded) break;
    }
    for (const auto &e : s.edges) out << e.from << e.to << e.loop;
    return QCryptographicHash::hash(bytes,QCryptographicHash::Md5);
}

QList<MapView::Place> MapView::targets(const QString &section, int node) const
{
    QList<Place> result;
    const auto &all = m_flow.sections;
    const auto it = std::find_if(all.cbegin(),all.cend(),[&](const auto &s) { return s.path == section; });
    if (it == all.cend() || node < 0 || node >= it->nodes.size()) return result;
    const int id = int(it - all.cbegin());
    const auto &n = it->nodes.at(node);
    auto add = [&](int at, int index) {
        const auto &s = all.at(at);
        if (std::any_of(result.cbegin(),result.cend(),[&](const Place &p) { return p.section == s.path && p.node == index; })) return;
        auto label = s.nodes.at(index).title;
        if (at != id && index) label = s.nodes.first().title + "  ›  " + label;
        if (!s.phaseName.isEmpty() && s.phase != it->phase) label = s.phaseName + "  ›  " + label;
        result.append({s.path,index,label});
    };
    for (const auto &link : m_flow.links)
        if (link.fromSection == id && link.fromNode == node) add(link.toSection,link.toNode);
    if (!node) {
        for (const auto &route : m_flow.routes)
            if (route.from == id) add(route.to,route.targetNode);
        return result;
    }
    if (n.kind == K::Action || n.kind == K::Mounted)
        for (int i = 0; i < all.size(); ++i)
            if (i != id && all.at(i).floating() && all.at(i).nodes.first().path == n.path && all.at(i).nodes.first().ordinal == n.ordinal)
                add(i,0);
    if (n.kind == K::File)
        for (int i = 0; i < all.size(); ++i)
            if (i != id && !all.at(i).floating() && all.at(i).path == n.path) add(i,0);
    for (const auto &edge : it->edges)
        if (edge.from == node) add(id,edge.to);
    return result;
}

QImage MapView::picture(const Place &place)
{
    const auto it = std::find_if(m_flow.sections.cbegin(),m_flow.sections.cend(),[&](const auto &s) { return s.path == place.section; });
    if (it == m_flow.sections.cend()) return {};
    const bool present = m_positions.contains(place.section) && !m_far && (!place.node || !m_folded.contains(place.section));
    // 目标被收起或属于其他视图时，在后台展开该时间轴再绘制。
    if (!present && (!m_peek || m_peek->m_only != place.section)) {
        m_peek = std::make_unique<MapView>();
        m_peek->setFlow(m_flow,place.section);
    }
    const auto *view = present ? this : m_peek.get();
    if (!view->m_positions.contains(place.section)) return {};
    const auto box = it->nodes.at(place.node).box.translated(view->m_positions.value(place.section));
    QImage image(680,296,QImage::Format_RGB32);
    image.setDevicePixelRatio(2);
    image.fill(theme::kCanvas);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    view->scene()->render(&painter,QRectF(0,0,340,148),QRectF(box.left()-34,box.top()-38,425,185));
    painter.setPen(QPen(theme::kAccent,1.5));
    painter.drawRoundedRect(QRectF((box.left()-(box.left()-34))*.8-3,38*.8-3,box.width()*.8+6,box.height()*.8+6),6,6);
    return image;
}

QString MapView::hint(const QString &section, int node)
{
    QString html;
    for (const auto &s : std::as_const(m_flow.sections))
        if (s.path == section) html = s.nodes.at(node).tooltip.left(800).toHtmlEscaped().replace("\n","<br>");
    const auto all = targets(section,node);
    if (all.size() > 1) {
        html += "<br>" + tr("关联 %1 处").arg(all.size());
        for (int i = 0; i < qMin(6,int(all.size())); ++i) html += "<br>→ " + all.at(i).label.toHtmlEscaped();
        if (all.size() > 6) html += "<br>…";
    }
    const auto seen = mapToScene(viewport()->rect()).boundingRect();
    for (const auto &place : all) {
        const auto it = std::find_if(m_flow.sections.cbegin(),m_flow.sections.cend(),[&](const auto &s) { return s.path == place.section; });
        const bool present = m_positions.contains(place.section) && (!place.node || !m_folded.contains(place.section));
        if (present && seen.contains(it->nodes.at(place.node).box.translated(m_positions.value(place.section)))) continue;
        const auto image = picture(place);
        if (image.isNull()) break;
        QBuffer buffer;
        buffer.open(QIODevice::WriteOnly);
        image.save(&buffer,"PNG");
        html += "<br><img width='340' height='148' src='data:image/png;base64," + QString::fromLatin1(buffer.data().toBase64()) + "'>";
        break;
    }
    return "<qt>" + html + "</qt>";
}

void MapView::jump(const Place &place)
{
    if (!m_positions.contains(place.section)) {
        emit placeRequested(place.section,place.node);
        return;
    }
    focusNode(place.section,place.node);
    for (const auto &s : std::as_const(m_flow.sections)) {
        if (s.path != place.section) continue;
        const auto &n = s.nodes.at(place.node);
        m_picking = true;
        emit elementPicked({n.path,n.ordinal});
        m_picking = false;
        return;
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
    m_peek.reset();
    setProperty("stale", !flow.stale.isEmpty());
    rebuild();
    if (newTab && m_parts.contains(only))
        focusNode(only, 0);
    if (m_stage && !m_stage->show(m_flow, m_stage->section(), m_stage->group()))
        leaveGroup();
}

bool MapView::editable(const FlowSection &s) const
{
    // 计算机资源由节点管理器编辑，没有时间轴。
    return s.nodes.first().kind != K::Resource || s.nodes.first().expanded ||
        std::any_of(s.nodes.cbegin(), s.nodes.cend(), [](const FlowNode &n) { return n.expanded; });
}

MapView::GroupAt MapView::groupAt(QPoint at) const
{
    if (m_far) return {};
    const auto point = mapToScene(at);
    for (const auto &s : m_flow.sections) {
        if (!m_positions.contains(s.path) || m_folded.contains(s.path) || !editable(s)) continue;
        for (int i = 0; i < s.groups.size(); ++i)
            if (s.groups.at(i).translated(m_positions.value(s.path)).contains(point)) return {s.path, s.groupKeys.at(i), i};
    }
    return {};
}

bool MapView::enterGroup(const QString &section, const QString &group)
{
    const bool open = m_stage;
    if (!m_stage) {
        m_stage = new GroupStage(this);
        connect(m_stage, &GroupStage::closed, this, &MapView::leaveGroup);
        connect(m_stage, &GroupStage::groupChosen, this, &MapView::enterGroup);
        connect(m_stage, &GroupStage::editRequested, this, &MapView::canvasEdit);
        connect(m_stage, &GroupStage::menuRequested, this, &MapView::nodeMenu);
        connect(m_stage, &GroupStage::scaleChanged, this, &MapView::zoomChanged);
        connect(m_stage, &GroupStage::picked, this, [this](ElementRef ref) {
            m_picking = true;
            emit elementPicked(ref);
            m_picking = false;
        });
        m_stage->setGeometry(rect());
    }
    if (!m_stage->show(m_flow, section, group)) {
        if (!open) delete std::exchange(m_stage, nullptr);
        return false;
    }
    m_stage->QWidget::show();
    m_stage->raise();
    m_stage->view()->setFocus();
    if (!open) emit stageChanged(true);
    emit zoomChanged(level());
    return true;
}

void MapView::leaveGroup()
{
    if (!m_stage) return;
    auto *stage = std::exchange(m_stage, nullptr);
    const bool focus = stage->isAncestorOf(QApplication::focusWidget());
    stage->hide();
    // 由分组自身的按键触发，稍后再销毁。
    stage->deleteLater();
    if (focus) setFocus();
    emit stageChanged(false);
    emit zoomChanged(m_level);
}

void MapView::revert()
{
    if (m_stage && !m_stage->show(m_flow, m_stage->section(), m_stage->group())) leaveGroup();
}

void MapView::zoomStage(int level)
{
    auto *view = m_stage->view();
    view->scale(level / view->pixels());
}

int MapView::stageLevel() const { return qRound(m_stage->view()->pixels()); }

void MapView::resizeEvent(QResizeEvent *event)
{
    QGraphicsView::resizeEvent(event);
    if (m_stage) m_stage->setGeometry(rect());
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
    struct Area { QString phase, name; QRectF box; };
    QList<Area> frames;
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
        const double start = top;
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
        frames.append({first.phase,first.phaseName,QRectF(-22, start, right + 44, y - start - 24)});
        top = y + 28;
    }
    // 自动布局完成后再叠加用户的调整，其他时间轴不受影响。扩展入口是原点，不可移动。
    for (const auto &s : sections)
        if (!s.floating() && s.nodes.first().kind != K::Start && m_positions.contains(s.path))
            m_positions[s.path] += s.offset;
    for (auto &area : frames) {
        for (const auto &s : sections)
            if (s.phase == area.phase && m_positions.contains(s.path) && !s.offset.isNull())
                area.box |= s.extent(m_folded.contains(s.path)).translated(m_positions.value(s.path)).adjusted(-22,-44,22,22);
        auto *frame = new Frame(area.box, theme::mix(theme::kBlue, theme::kCanvas, .35), theme::mix(theme::kBlue, theme::kCanvas, .04));
        frame->setZValue(-2);
        auto *title = new PhaseTitle("PHASE   /   " + area.name, area.box.width() - 44);
        title->setPos(area.box.topLeft() + QPointF(22,2));
        for (QGraphicsItem *item : {static_cast<QGraphicsItem *>(frame),static_cast<QGraphicsItem *>(title)}) {
            scene()->addItem(item);
            m_shared.append(item);
        }
    }
    for (const auto &s : sections) {
        if (s.floating() && (only.isEmpty() || m_positions.contains(s.owner) || s.path == m_only))
            m_positions[s.path] = m_positions.value(s.owner) + s.offset;
    }
}

void MapView::rebuild()
{
    const auto old = mapToScene(QPoint(0,0));
    QSet<QString> selection;
    auto identity = [](const NodeItem *item) {
        const auto &n = item->node;
        return !n.viewId.isEmpty() ? n.viewId : item->section + "|" + n.key;
    };
    for (auto *item : scene()->selectedItems())
        if (auto *node = dynamic_cast<NodeItem *>(item)) selection.insert(identity(node));
    if (dragging()) settleDrag();
    // 首节点可能重建，标记先移除，最后再补上，不影响内容范围。
    delete std::exchange(m_mark,nullptr);
    qDeleteAll(std::exchange(m_shared,{}));
    m_positions.clear();
    setRenderHint(QPainter::Antialiasing);
    arrangeSections();
    for (const auto &path : m_parts.keys())
        if (!m_positions.contains(path)) drop(path);
    for (const auto &items : std::as_const(m_nodes))
        for (auto *item : items) static_cast<NodeItem *>(item)->shared = 0;
    auto at = [&](int section, int node) {
        const auto &items = *m_nodes.constFind(m_flow.sections.at(section).path);
        return static_cast<NodeItem *>(items.at(node));
    };
    QList<QGraphicsItem *> *into = &m_shared;
    auto put = [&]<typename T>(T *item) {
        if (!item->scene()) scene()->addItem(item);
        into->append(item);
        return item;
    };
    NodeItem *source = nullptr, *target = nullptr;
    auto arrow = [&](QList<QPointF> points, QColor color, bool dash = false, bool tap = false) {
        const bool own = into != &m_shared;
        if (source && source->label()) source->touch(points.first(),own);
        if (target && target->label()) target->touch(points.last(),own);
        put(new Connector(source,target,points,color,dash,!own,tap));
    };
    for (int i = 0; i < m_flow.sections.size(); ++i) {
        const auto &s = m_flow.sections.at(i);
        if (!m_positions.contains(s.path))
            continue;
        const bool folded = m_folded.contains(s.path);
        const auto origin = m_positions.value(s.path);
        const double y = origin.y();
        const auto print = fingerprint(i);
        if (m_prints.value(s.path) == print) {
            const auto delta = origin - m_placed.value(s.path);
            if (!delta.isNull())
                for (auto *part : std::as_const(m_parts[s.path])) part->moveBy(delta.x(),delta.y());
            m_placed[s.path] = origin;
            const auto &items = m_nodes[s.path];
            for (int j = 0; j < items.size(); ++j)
                static_cast<NodeItem *>(items.at(j))->node = s.nodes.at(j);
            continue;
        }
        drop(s.path);
        into = &m_parts[s.path];
        auto &nodes = m_nodes[s.path];
        auto collect = [&] {
            const int daily = std::count_if(s.nodes.cbegin(),s.nodes.cend(),[](const auto &n) { return n.kind == K::Action || n.kind == K::Mounted; });
            put(new Overview(s.extent(folded).translated(origin),static_cast<NodeItem *>(nodes.first()),
                             s.groups.isEmpty() ? QString() : tr("%1 组 · %2 个动作").arg(s.groups.size()).arg(daily)));
            for (auto *part : std::as_const(*into)) {
                if (s.floating()) part->setZValue(part->zValue() + 10);
                if (!dynamic_cast<NodeItem *>(part)) part->setVisible(m_far == bool(dynamic_cast<Overview *>(part)));
            }
            m_prints[s.path] = print;
            m_placed[s.path] = origin;
            into = &m_shared;
        };
        for (int j = 0; j < (folded ? 1 : s.nodes.size()); ++j) {
            const auto &n = s.nodes.at(j);
            auto *item = new NodeItem(n, s.path, j == 0 ? i : -1, folded, m_flow.stale.contains(n.path));
            item->setData(2, j);
            item->setPos(origin + n.box.topLeft());
            put(item);
            nodes.append(item);
            if (selection.contains(identity(item))) item->setSelected(true);
        }
        auto note = [&](int node, QRectF space) {
            const auto &text = s.nodes.at(node).note;
            if (m_notes && !text.isEmpty())
                put(new NoteItem(text, space.translated(origin)))->setData(5, node);
        };
        note(0, QRectF(0, 88, 208, 18));
        if (folded) {
            collect();
            continue;
        }
        QList<double> captions;
        source = target = nullptr;
        QMap<double, double> times;
        for (const auto &n : s.nodes)
            if (n.seconds > 0)
                times.insert(n.box.left(), n.seconds);
        for (int j = 0; j < s.groups.size(); ++j) {
            const auto box = s.groups.at(j).translated(origin);
            const auto color = theme::mix(j % 2 ? theme::kViolet : theme::kGreen, theme::kPanel, .35);
            put(new Frame(box, color, theme::kPanel));
            auto *label = put(scene()->addSimpleText(QFontMetrics(theme::font(12)).elidedText(s.groupNames.value(j), Qt::ElideRight, 146) + "   ·   0 s", theme::font(12)));
            label->setBrush(theme::kMuted);
            label->setToolTip(s.groupNames.value(j));
            const double axis = s.upward ? box.bottom() - 15 : box.top() + 15;
            label->setPos(box.left() + 16, axis - 10);
            label->setAcceptedMouseButtons(Qt::NoButton);
            captions.append(label->sceneBoundingRect().right() - origin.x());
            if (box.width() > 300) {
                put(scene()->addLine(box.left() + 220, axis, box.right() - 12, axis, QPen(color)));
                for (auto t = times.lowerBound(box.left()); t != times.cend() && t.key() < box.right(); ++t) {
                    const auto x = t.key();
                    put(scene()->addLine(x, axis, x, s.upward ? box.top() + 5 : box.bottom() - 5, QPen(color, 1, Qt::DotLine)));
                    auto *tick = put(scene()->addSimpleText(QString("+%1 s").arg(t.value(), 0, 'g', 6),
                                                       theme::mono(12)));
                    tick->setPos(x + 6, axis - 10);
                    tick->setBrush(theme::kAccent);
                    auto *back = put(scene()->addRect(tick->sceneBoundingRect().adjusted(-4, 0, 4, 0),
                                                  Qt::NoPen, theme::kPanel));
                    tick->setZValue(1);
                    back->setAcceptedMouseButtons(Qt::NoButton);
                }
            }
            if (j) {
                const auto prev = s.groups.at(j - 1);
                arrow({{origin.x() + prev.right(), axis}, {box.left(), axis}}, theme::kOutline);
            }
        }
        // 注释放在节点上方的行间空隙。中间有竖直连线时靠右，首行让开分组标题。
        for (int j = 1; j < s.nodes.size(); ++j) {
            const auto &n = s.nodes.at(j);
            const auto &box = n.box;
            if (!s.upward && box.top() <= 32) {
                const double left = qMax(box.left(), captions.value(n.group) + 10);
                note(j, QRectF(left, 6, qMin(box.right() + 40, s.groups.at(n.group).right() - 12) - left, 18));
                continue;
            }
            const bool action = n.kind == K::Action || n.kind == K::Mounted;
            const double left = action && !s.upward ? box.left() : box.center().x() + 10;
            note(j, QRectF(left, box.top() - 22, box.right() + 40 - left, 18));
        }
        // Allocate side channels by span. Siblings may share their parent's
        // trunk, but unrelated chains must not look like one continuous line.
        struct Track { int parent; double low, high, x; };
        QList<Track> tracks;
        QMap<int, int> fanout;
        for (const auto &e : s.edges)
            ++fanout[e.from];
        for (const auto &edge : s.edges) {
            source = at(i,edge.from);
            target = at(i,edge.to);
            const auto &src = s.nodes.at(edge.from);
            const auto &dst = s.nodes.at(edge.to);
            const auto a = src.box.translated(origin);
            const auto b = dst.box.translated(origin);
            QColor ink = edge.loop ? theme::kViolet : theme::mix(theme::kMuted, theme::kCanvas, .72);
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
                arrow({{a.right(), a.center().y()}, {b.left(), b.center().y()}}, theme::mix(theme::kAccent, theme::kCanvas, .8));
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
                ink = theme::mix(theme::kGreen, theme::kCanvas, .75);
            arrow({{right ? a.right() : a.left(), a.center().y()}, {x, a.center().y()},
                            {x, b.center().y()}, {right ? b.right() : b.left(), b.center().y()}}, ink, edge.loop);
        }
        if (s.truncated) {
            auto *warning = put(scene()->addSimpleText(tr("触发链过长，已限制展开")));
            warning->setBrush(theme::kAccent);
            warning->setPos(origin.x(), y + 90);
        }
        collect();
    }
    // A long return cannot travel vertically through another branch row.
    // Reserve external channels by occupied span, reusing only disjoint runs.
    QList<QList<QPair<double,double>>> channels;
    double edge = 0;
    for (const auto &point : std::as_const(m_positions)) edge = qMin(edge,point.x());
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
        return edge - 40. - 26*lane;
    };
    // 同一任务发出的向下分支共用一条竖线。先画最远的终点，其余分支以圆点接入。
    // 只合并默认纵向布局，手动移动、Phase、汇合和回边仍单独分配通道。
    QMap<int, QList<int>> branches;
    QSet<const FlowEdge *> bundled;
    for (const auto &route : std::as_const(m_flow.routes)) {
        if (!route.branch || route.loop || route.merge || route.targetNode) continue;
        const auto &src = m_flow.sections.at(route.from);
        const auto &dst = m_flow.sections.at(route.to);
        if (!src.phase.isEmpty() || !dst.phase.isEmpty() || !m_positions.contains(src.path)
            || !m_positions.contains(dst.path) || !src.offset.isNull() || !dst.offset.isNull()) continue;
        const auto a = m_positions.value(src.path), b = m_positions.value(dst.path);
        if (a.x() == b.x() && b.y() > a.y() + 84) {
            branches[route.from].append(route.to);
            bundled.insert(&route);
        }
    }
    for (auto [from, destinations] : branches.asKeyValueRange()) {
        auto origin = [&](int id) { return m_positions.value(m_flow.sections.at(id).path); };
        std::sort(destinations.begin(), destinations.end(), [&](int l, int r) {
            return origin(l).y() > origin(r).y();
        });
        source = at(from,0);
        const auto start = origin(from) + QPointF(0,62);
        const double x = externalX(start.y(), origin(destinations.first()).y()+22);
        const auto color = x == edge-40 ? theme::kViolet : theme::mix(theme::kBlue,theme::kViolet,.82);
        for (int to : std::as_const(destinations)) {
            target = at(to,0);
            const auto end = origin(to) + QPointF(0,22);
            arrow({start, {x,start.y()}, {x,end.y()}, end}, color, false, to != destinations.first());
        }
    }
    QMap<double, int> mergeTracks;
    for (const auto &route : std::as_const(m_flow.routes)) {
        if (bundled.contains(&route)) continue;
        const auto &src = m_flow.sections.at(route.from);
        const auto &dst = m_flow.sections.at(route.to);
        if (!m_positions.contains(src.path) || !m_positions.contains(dst.path))
            continue;
        const auto a = m_positions.value(src.path);
        const auto b = m_positions.value(dst.path);
        const int destination = m_folded.contains(dst.path) ? 0 : route.targetNode;
        source = at(route.from,0);
        target = at(route.to,destination);
        const auto box = dst.nodes.at(destination).box.translated(b);
        const QColor ink = route.merge ? theme::kGreen : route.branch || route.loop ? theme::kViolet
                                       : theme::mix(theme::kBlue, theme::kCanvas, .75);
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
                   b.y() >= a.y() + src.extent(m_folded.contains(src.path)).bottom() && route.to == route.from + 1 && dst.phase.isEmpty() && src.phase.isEmpty()) {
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
    for (const auto &link : std::as_const(m_flow.links)) {
        const auto &src = m_flow.sections.at(link.fromSection);
        const auto &dst = m_flow.sections.at(link.toSection);
        if (!m_positions.contains(src.path) || !m_positions.contains(dst.path))
            continue;
        const int from = m_folded.contains(src.path) ? 0 : link.fromNode, to = m_folded.contains(dst.path) ? 0 : link.toNode;
        source = at(link.fromSection,from);
        target = at(link.toSection,to);
        const auto a = src.nodes.at(from).box.translated(m_positions.value(src.path));
        const auto b = dst.nodes.at(to).box.translated(m_positions.value(dst.path));
        const double sy = a.bottom() + 9, dy = b.top() - 9;
        const double x = externalX(sy,dy);
        const double out = source->label() ? a.center().x() : a.left() + 18, in = target->label() ? b.center().x() : b.left() + 18;
        arrow({{out,a.bottom()},{out,sy},{x,sy},{x,dy},{in,dy},{in,b.top()}},theme::kAccent,true);
    }
    // 至少留出可见的左侧走线区，同时避免极宽流程把入口挤出视口。
    m_startMargin = qMin(240., 82. + 26.*qMax(0, int(channels.size())-2));
    m_content = scene()->itemsBoundingRect().adjusted(-18, -22, 18, 22);
    setSceneRect(m_content.adjusted(-5000, -5000, 5000, 5000));
    mark();
    if (m_align && isVisible())
        alignStart();
    else {
        // 画面保持不动。按中心对齐会因取整逐次偏移。
        const auto drift = mapFromScene(old);
        horizontalScrollBar()->setValue(horizontalScrollBar()->value() + drift.x());
        verticalScrollBar()->setValue(verticalScrollBar()->value() + drift.y());
    }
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
            corner = QPointF(-m_startMargin, -22);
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
    if (m_stage) return m_stage->view()->fit();
    if (m_positions.isEmpty())
        return;
    zoom(int(100 * qMin(viewport()->width() / m_content.width(), viewport()->height() / m_content.height())));
    centerOn(m_content.center());
}

bool MapView::beginDrag(QPoint pos)
{
    m_moving.clear();
    m_stretched.clear();
    m_drag.clear();
    m_dragNodes.clear();
    m_shift = 0;
    m_low = -1e6;
    m_high = 1e6;
    QSet<QString> sections;
    QMap<QString,QSet<int>> picked;
    for (auto *part : scene()->selectedItems()) {
        auto *item = dynamic_cast<NodeItem *>(part);
        if (!item) continue;
        const int id = item->data(2).toInt();
        if (id) picked[item->section].insert(item->node.kind == K::Trigger ? id - 1 : id);
        else if (item->node.kind == K::Floating || item->node.kind == K::Mission || item->node.kind == K::Branch) sections.insert(item->section);
    }
    m_drag = QStringList(sections.cbegin(),sections.cend());
    m_drag.sort();
    for (const auto &s : std::as_const(m_flow.sections))
        if (s.floating() && sections.contains(s.owner)) sections.insert(s.path);
    for (const auto &path : std::as_const(sections))
        for (auto *item : std::as_const(m_parts[path])) m_moving.append({item,item->pos(),false});
    QSet<QGraphicsItem *> loose;
    for (const auto &s : std::as_const(m_flow.sections)) {
        if (sections.contains(s.path) || !picked.contains(s.path)) continue;
        auto ids = picked.value(s.path);
        for (int id : QSet<int>(ids)) {
            const auto &n = s.nodes.at(id);
            m_dragNodes << s.path + "|" + n.key;
            if (n.kind == K::Mounted) ids.insert(id + 1);
            // 首行是分组边界。
            if (s.upward) m_high = qMin(m_high,32 - n.box.top());
            else m_low = qMax(m_low,32 - n.box.top());
        }
        for (auto *part : std::as_const(m_parts[s.path])) {
            const auto *node = dynamic_cast<NodeItem *>(part);
            const auto *note = dynamic_cast<NoteItem *>(part);
            if (!(node && ids.contains(node->data(2).toInt())) && !(note && ids.contains(note->data(5).toInt()))) continue;
            m_moving.append({part,part->pos(),true});
            loose.insert(part);
        }
        for (auto *part : std::as_const(m_parts[s.path]))
            if (auto *line = dynamic_cast<Connector *>(part); line && (loose.contains(line->source) || loose.contains(line->target)))
                m_stretched.append(line);
    }
    if (!dragging()) return false;
    for (auto *part : std::as_const(m_shared))
        if (auto *line = dynamic_cast<Connector *>(part); line && ((line->source && sections.contains(line->source->section)) ||
            (line->target && sections.contains(line->target->section)) || loose.contains(line->source) || loose.contains(line->target)))
            m_stretched.append(line);
    m_dragStart = m_dragLast = mapToScene(pos);
    viewport()->setCursor(Qt::ClosedHandCursor);
    return true;
}

void MapView::moveAxes(QPoint pos)
{
    m_dragLast = mapToScene(pos);
    const auto delta = m_dragLast - m_dragStart;
    // 节点按四分之一行吸附，便于重新对齐。
    m_shift = m_dragNodes.isEmpty() ? 0 : qBound(m_low,qRound(delta.y() / 19) * 19.,m_high);
    for (const auto &part : std::as_const(m_moving))
        part.item->setPos(part.base + (part.vertical ? QPointF(0,m_shift) : delta));
    for (auto *line : std::as_const(m_stretched)) static_cast<Connector *>(line)->follow();
}

// 图元停在拖动后的位置，由下一次重建按新布局校正，取消时回到原处。
void MapView::settleDrag()
{
    const auto delta = m_dragLast - m_dragStart;
    for (const auto &s : std::as_const(m_flow.sections))
        if (m_placed.contains(s.path) && (m_drag.contains(s.path) || (s.floating() && m_drag.contains(s.owner))))
            m_placed[s.path] += delta;
    for (const auto &key : std::as_const(m_dragNodes))
        for (const auto &s : std::as_const(m_flow.sections))
            if (key.startsWith(s.path + "|")) m_prints.remove(s.path);
    m_drag.clear();
    m_dragNodes.clear();
    m_moving.clear();
    m_stretched.clear();
    m_grabbed = false;
    m_shift = 0;
    viewport()->unsetCursor();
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
            if (dragging()) rebuild();
            else scene()->clearSelection();
            return;
        case Qt::Key_Return: case Qt::Key_Enter: case Qt::Key_Delete: {
            QList<ElementRef> refs;
            for (auto *part : scene()->selectedItems())
                if (auto *node = dynamic_cast<NodeItem *>(part); node && !node->head && node->node.kind != K::File && node->node.kind != K::Missing)
                    if (const ElementRef ref{node->node.path, node->node.ordinal}; !refs.contains(ref)) refs.append(ref);
            if (refs.isEmpty()) break;
            CanvasEdit edit{event->key() == Qt::Key_Delete ? CanvasEdit::Remove : CanvasEdit::Edit, refs};
            emit canvasEdit(edit);
            return;
        }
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
    auto *item = nodeAt(point);
    if (!item)
        return false;
    const auto local = item->mapFromScene(mapToScene(point));
    if (!m_far && m_level >= 40 && item->grows() && QLineF(local, item->plus()).length() <= 10) {
        const auto &n = item->node;
        CanvasEdit edit{item->head && !n.expanded ? CanvasEdit::AddMenu : CanvasEdit::Add, {}, {n.path, n.ordinal}};
        edit.at = viewport()->mapToGlobal(point + QPoint(8, 8));
        emit canvasEdit(edit);
        return true;
    }
    if (!item->head && !item->label() && local.x() >= item->rect().right()-30 && local.y() <= 28) {
        const auto all = targets(item->section,item->data(2).toInt());
        if (all.size() == 1) {
            jump(all.first());
            return true;
        }
        if (!all.isEmpty()) {
            QMenu menu(this);
            menu.setObjectName("jumpMenu");
            for (int i = 0; i < all.size(); ++i)
                menu.addAction(menu.fontMetrics().elidedText(all.at(i).label,Qt::ElideMiddle,560).replace("&","&&"))->setData(i);
            if (const auto *picked = menu.exec(viewport()->mapToGlobal(point))) jump(all.at(picked->data().toInt()));
            return true;
        }
    }
    if (!item->head || local.x() < 172 || local.y() > 30) {
        if (item->head && item->node.kind == K::Floating) {
            if (!item->isSelected()) {
                scene()->clearSelection();
                item->setSelected(true);
            }
            beginDrag(point);
            return true;
        }
        remember(item->section, item->data(2).toInt());
        m_picking = true;
        emit elementPicked({item->node.path, item->node.ordinal});
        m_picking = false;
        return false;
    }
    const auto path = item->section;
    toggle(path);
    return true;
}

QList<MapView::Place> MapView::places(ElementRef ref) const
{
    QList<Place> result;
    for (const auto &s : m_flow.sections) {
        if (!m_positions.contains(s.path))
            continue;
        const auto parents = s.parents();
        for (int i = 0; i < s.nodes.size(); ++i) {
            const auto &n = s.nodes.at(i);
            // 触发点与挂载点属于同一次调用。
            if (n.path != ref.path || n.ordinal != ref.id || n.kind == K::Trigger)
                continue;
            QStringList names;
            for (int at = i; at > 0; at = parents.at(at))
                if (s.nodes.at(at).kind != K::Trigger)
                    names.prepend(s.nodes.at(at).title);
            names.prepend(s.nodes.first().title);
            if (s.floating())
                names.prepend(tr("游离轴"));
            result.append({s.path, i, names.join("  ›  ")});
        }
    }
    return result;
}

int MapView::preferred(const QList<Place> &places) const
{
    if (places.size() < 2)
        return places.size() - 1;
    for (const auto &s : m_flow.sections) {
        if (s.path != m_anchor.first)
            continue;
        const auto parents = s.parents();
        // 从当前节点逐级向上，取包含目标的最小范围。
        for (int root = s.find(m_anchor.second); root >= 0; root = root ? parents.at(root) : -1) {
            int found = -1, count = 0;
            for (int i = 0; i < places.size(); ++i) {
                if (places.at(i).section != s.path)
                    continue;
                int at = places.at(i).node;
                while (at && at != root)
                    at = parents.at(at);
                if (at == root) {
                    if (places.at(i).node == root)
                        return i;
                    found = i;
                    ++count;
                }
            }
            if (count)
                return count == 1 ? found : -1;
        }
    }
    return -1;
}

void MapView::remember(const QString &section, int node)
{
    for (const auto &s : std::as_const(m_flow.sections))
        if (s.path == section && node >= 0 && node < s.nodes.size())
            m_anchor = {section, node ? s.nodes.at(node).key : QString()};
}

void MapView::reveal(const Place &place)
{
    focusNode(place.section, place.node);
}

int MapView::highlight(ElementRef ref)
{
    if (m_picking) return 0;
    if (m_stage) m_stage->select(ref);
    const auto all = places(ref);
    const int chosen = preferred(all);
    QSet<QPair<QString,int>> wanted;
    for (int i = 0; i < all.size(); ++i)
        if (chosen < 0 || i == chosen)
            wanted.insert({all.at(i).section, m_folded.contains(all.at(i).section) ? 0 : all.at(i).node});
    scene()->clearSelection();
    QGraphicsItem *first = nullptr;
    for (const auto &items : std::as_const(m_nodes)) for (auto *item : items) {
        auto *node = static_cast<NodeItem *>(item);
        const int id = node->data(2).toInt();
        if (wanted.contains({node->section, id}) ||
            (node->node.kind == K::Trigger && wanted.contains({node->section, id - 1}))) {
            node->setSelected(true);
            if (!first || node->y() < first->y() || (node->y() == first->y() && node->x() < first->x()))
                first = node;
        }
    }
    if (chosen >= 0)
        remember(all.at(chosen).section, all.at(chosen).node);
    if (first && chosen >= 0 && isVisible())
        ensureVisible(first, 10, 10);
    return chosen < 0 ? all.size() : 0;
}

void MapView::focusNode(const QString &path, int node)
{
    for (const auto &s : std::as_const(m_flow.sections)) {
        if (path == s.path && node >= 0 && node < s.nodes.size()) {
            if (m_folded.remove(path))
                rebuild();
            if (m_stage) {
                const auto &n = s.nodes.at(node);
                if (m_stage->section() == path && s.groupKeys.value(n.group) == m_stage->group()) m_stage->select({n.path, n.ordinal});
                else leaveGroup();
            }
            remember(path, node);
            const auto point = m_positions.value(path) + s.nodes.at(node).box.center();
            centerOn(point);
            scene()->clearSelection();
            if (const auto items = m_nodes.value(path); node < items.size())
                items.at(node)->setSelected(true);
            return;
        }
    }
}

void MapView::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (m_far && event->button() == Qt::LeftButton && nodeAt(event->pos())) {
        // 远景中双击先放大到可读比例。
        const auto point = mapToScene(event->pos());
        zoom(70);
        centerOn(point);
        return;
    }
    if (auto *node = nodeAt(event->pos())) {
        if (event->button() == Qt::LeftButton) {
            emit editSource({node->node.path, node->node.ordinal});
            return;
        }
    } else if (event->button() == Qt::LeftButton) {
        if (const auto at = groupAt(event->pos()); at.index >= 0 && enterGroup(at.section, at.group)) return;
        // 计算机没有时间轴，改为打开节点管理器。
        if (m_flow.sections.size() == 1 && !m_flow.sections.first().nodes.isEmpty() && !editable(m_flow.sections.first())) {
            CanvasEdit edit{CanvasEdit::AddMenu, {}, {m_flow.sections.first().path, 0}};
            emit canvasEdit(edit);
            return;
        }
    }
    QGraphicsView::mouseDoubleClickEvent(event);
}

void MapView::contextMenuEvent(QContextMenuEvent *event)
{
    if (m_panned)
        return;
    auto *item = nodeAt(event->pos());
    QMenu menu(this);
    const auto place = groupAt(event->pos());
    const auto send = [this](CanvasEdit::Kind kind, ElementRef parent, QList<ElementRef> items = {}, QPoint at = {}) {
        CanvasEdit edit{kind, items, parent};
        edit.at = at;
        emit canvasEdit(edit);
    };
    const auto at = event->globalPos();
    auto enter = [&] {
        if (place.index < 0) return;
        auto *open = menu.addAction(tr("进入分组编辑"), this, [this, place] { enterGroup(place.section, place.group); });
        open->setObjectName("enterGroup");
    };
    if (item) {
        const ElementRef own{item->node.path, item->node.ordinal};
        const bool leads = item->node.kind == K::File || item->node.kind == K::Missing || item->head;
        if (item->grows() && !item->head)
            menu.addAction(item->node.kind == K::Condition ? tr("新建动作…") : item->node.kind == K::File ? tr("新建条件…") : tr("新建目标…"),
                           this, [send, own, at] { send(CanvasEdit::Add, own, {}, at); });
        if (item->grows() && item->head)
            menu.addAction(tr("添加内容…"), this, [send, own, at, plain = item->node.expanded] { send(plain ? CanvasEdit::Add : CanvasEdit::AddMenu, own, {}, at); });
        if (!leads) {
            menu.addAction(tr("编辑…"), this, [send, own] { send(CanvasEdit::Edit, {}, {own}); })->setShortcut(Qt::Key_Return);
            menu.addAction(tr("复制"), this, [send, own] { send(CanvasEdit::Copy, {}, {own}); })->setShortcut(QKeySequence::Copy);
        }
        if (item->grows() && !item->head)
            menu.addAction(tr("粘贴到此处"), this, [send, own] { send(CanvasEdit::Paste, own); })->setShortcut(QKeySequence::Paste);
        if (!leads)
            menu.addAction(tr("删除"), this, [send, own] { send(CanvasEdit::Remove, {}, {own}); })->setShortcut(QKeySequence::Delete);
        enter();
        if (!menu.isEmpty()) menu.addSeparator();
        auto node = item->node;
        auto section = item->section;
        QStringList selected;
        for (auto *part : scene()->selectedItems()) {
            auto *head = dynamic_cast<NodeItem *>(part);
            if (head && head->head && (head->node.kind == K::Mission || head->node.kind == K::Branch))
                selected.append(head->section);
        }
        selected.sort();
        if (item->head && (node.kind == K::Mission || node.kind == K::Branch)) {
            QMenu *previous = nullptr;
            for (const auto &route : std::as_const(m_flow.routes)) {
                if (m_flow.sections.at(route.to).path != section) continue;
                const auto path = m_flow.sections.at(route.from).path;
                if (!previous) previous = menu.addMenu(tr("上一步"));
                previous->addAction(QString(path).replace("&", "&&"), this, [this, path] { jump({path, 0, path}); });
            }
        }
        emit layoutMenu(&menu, section, item->data(2).toInt(), selected);
        emit nodeMenu(&menu, {node.path, node.ordinal});
        menu.addAction(tr("定位源码"), this, [this, node] { emit editSource({node.path, node.ordinal}); });
        menu.addAction(item->folded || m_folded.contains(section) ? tr("展开时间轴") : tr("收起时间轴"),
                       this, [this, section] { toggle(section); });
        if (m_only.isEmpty())
            menu.addAction(tr("在独立标签中打开时间轴"), this, [this, section] { emit timelineRequested(section); });
        menu.addSeparator();
    }
    if (!item) {
        enter();
        if (property("hasProject").toBool())
            menu.addAction(tr("新建资源…"), this, [send, at] { send(CanvasEdit::AddMenu, {}, {}, at); });
        if (!menu.isEmpty()) menu.addSeparator();
    }
    if (m_only.isEmpty() && !m_flow.sections.isEmpty()) {
        QMenu *chapters = nullptr;
        QMap<QString,QMenu *> groups;
        for (const auto &s : std::as_const(m_flow.sections)) {
            const auto &head = s.nodes.first();
            if (head.chapter.isEmpty()) continue;
            if (!chapters) chapters = menu.addMenu(tr("跳转到章节"));
            if (!groups.contains(head.chapter))
                groups[head.chapter] = chapters->addMenu(QString(head.chapter).replace("&", "&&"));
            groups.value(head.chapter)->addAction(QString(s.path).replace("&", "&&"), this,
                [this, path = s.path] { jump({path, 0, path}); });
        }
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
