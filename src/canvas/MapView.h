#pragma once
#include "CanvasEdit.h"
#include "layout/FlowLayout.h"
#include "editor/EditService.h"
#include "ui/Theme.h"
#include <QGraphicsView>
#include <QMouseEvent>
#include <QScrollBar>
#include <QPainter>
#include <QApplication>
#include <QGraphicsItem>
#include <memory>

namespace hefw {
class NodeItem;
class GroupStage;
class MapView final : public QGraphicsView
{
    Q_OBJECT
signals:
    void layoutMenu(QMenu *menu, QString section, int index, QStringList selected);
    // nodes 为「时间轴|节点键」，只在竖直方向移动 shift。
    void axesMoved(QStringList sections, QStringList nodes, double shift, QPointF delta);
    // 目标不在当前视图内。
    void placeRequested(QString section, int node);
    void elementPicked(ElementRef ref);
    void editSource(ElementRef ref);
    void nodeMenu(QMenu *menu, ElementRef ref);
    void sourceRequested(const QString &path, int line);
    void timelineRequested(const QString &path);
    void zoomChanged(int level);
    void canvasEdit(const CanvasEdit &edit);
    // 进入或离开分组。
    void stageChanged(bool open);
public:
    // 进入分组，在组内的横向时间轴上编辑。没有可编辑内容时返回 false。
    bool enterGroup(const QString &section, const QString &group);
    void leaveGroup();
    GroupStage *stage() const { return m_stage; }
    // 编辑未能执行，恢复为源码对应的内容。
    void revert();

    double freeColumn(const QString &owner) const {
        double right = 0;
        for (const auto &s : m_flow.sections)
            if (!s.floating() && m_positions.contains(s.path))
                right = qMax(right, m_positions.value(s.path).x() + (s.groups.isEmpty() ? 208 : s.groups.last().right()));
        return right + 90 - m_positions.value(owner).x();
    }
    const FlowLayout &model() const { return m_flow; }
    bool containsSection(const QString &path) const { return m_positions.contains(path); }
    // 同一源码对象在画布上的一处展示。
    struct Place { QString section; int node; QString label; };
    QList<Place> places(ElementRef ref) const;
    // 当前调用链中的唯一一处，无法确定时返回 -1。
    int preferred(const QList<Place> &places) const;
    // 节点关联的去向，可能不在当前视图内。
    QList<Place> targets(const QString &section, int node) const;
    QString hint(const QString &section, int node);
    // 颜色改变后重绘全部图元。
    void repaint();
    static constexpr int kFar = 25;
    void reveal(const Place &place);
    using Anchor = QPair<QString, QString>;
    const Anchor &anchor() const { return m_anchor; }
    void setAnchor(const Anchor &anchor) { m_anchor = anchor; }
    // 返回需要用户选择的展示数量，已确定时为 0。
    int highlight(ElementRef ref);
    void setFlow(const FlowLayout &flow, const QString &only = {});
    void focusNode(const QString &path, int node);
    void fit();
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    MapView()
    {
        setScene(new QGraphicsScene(this));
        connect(scene(), &QGraphicsScene::selectionChanged, viewport(), qOverload<>(&QWidget::update));
        setSceneRect(-50000, -50000, 100000, 100000);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setTransformationAnchor(AnchorUnderMouse);
        setDragMode(RubberBandDrag);
        setBackgroundBrush(theme::kCanvas);
        connect(theme::notifier(), &theme::Notifier::changed, this, &MapView::repaint);
    }

    void zoom(int level)
    {
        if (m_stage) return zoomStage(level);
        const QPointF origin = mapToScene(QPoint(0,0));
        const bool atStart = !viewport()->underMouse() && !m_positions.isEmpty() &&
            qAbs(origin.x()+m_startMargin)<4 && qAbs(origin.y()+22)<4;
        m_level = qBound(5, level, 300);
        setTransform(QTransform::fromScale(m_level / 100., m_level / 100.));
        if (m_far != (m_level < kFar)) {
            m_far = !m_far;
            applyDetail();
        }
        if (atStart) alignStart();
        emit zoomChanged(m_level);
    }

    int level() const { return m_stage ? stageLevel() : m_level; }
    // 标出真实游戏当前所在的任务，不改变选中内容和视图位置。传空清除。
    void setLive(const QString &mission);
    const QString &live() const { return m_live; }
    bool marked() const { return m_mark; }
    void showNotes(bool visible)
    {
        if (m_notes == visible) return;
        m_notes = visible;
        m_prints.clear();
        rebuild();
    }


protected:
    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::RightButton) {
            m_panned = false;
            m_lastPosition = event->pos();
            viewport()->setCursor(Qt::ClosedHandCursor);
            event->accept();
            return;
        }
        m_ready = false;
        if (event->button() == Qt::LeftButton) {
            if (m_far && pickSection(event))
                return;
            if (!event->modifiers().testFlag(Qt::ControlModifier)) {
                m_ready = nodeAt(event->pos());
                m_press = event->pos();
                if (handleToggle(event->pos())) {
                    m_ready = false;
                    return;
                }
            }
        }
        QGraphicsView::mousePressEvent(event);
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (m_ready && event->buttons().testFlag(Qt::LeftButton) &&
            (event->pos() - m_press).manhattanLength() >= QApplication::startDragDistance()) {
            m_ready = false;
            m_grabbed = beginDrag(m_press);
        }
        if (dragging()) {
            moveAxes(event->pos());
            return;
        }
        if (event->buttons().testFlag(Qt::RightButton)) {
            const QPoint delta = event->pos() - m_lastPosition;
            m_panned |= !delta.isNull();
            m_lastPosition = event->pos();
            horizontalScrollBar()->setValue(horizontalScrollBar()->value() - delta.x());
            verticalScrollBar()->setValue(verticalScrollBar()->value() - delta.y());
            event->accept();
            return;
        }
        QGraphicsView::mouseMoveEvent(event);
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::RightButton) {
            viewport()->unsetCursor();
            event->accept();
            return;
        }
        m_ready = false;
        if (event->button() == Qt::LeftButton && dragging()) {
            // 只是点击，没有移动。
            if (m_dragLast == m_dragStart && mapToScene(event->pos()) == m_dragStart) {
                settleDrag();
                return;
            }
            moveAxes(event->pos());
            // 按下时场景已记录抓取者，需要一并释放。
            if (std::exchange(m_grabbed, false)) QGraphicsView::mouseReleaseEvent(event);
            const auto ids = m_drag, nodes = m_dragNodes;
            const auto delta = m_dragLast - m_dragStart;
            const double shift = m_shift;
            settleDrag();
            if ((!ids.isEmpty() && !delta.isNull()) || (!nodes.isEmpty() && shift))
                emit axesMoved(ids, nodes, shift, delta);
            else
                rebuild();
            return;
        }
        QGraphicsView::mouseReleaseEvent(event);
    }

    void wheelEvent(QWheelEvent *event) override
    {
        const auto pos = event->position().toPoint();
        const auto anchor = mapToScene(pos);
        const int delta = event->angleDelta().y() ? event->angleDelta().y() : event->pixelDelta().y();
        if (event->modifiers().testFlag(Qt::ControlModifier)) {
            if (delta) {
                zoom(m_level + (delta > 0 ? 10 : -10));
                const auto offset = mapFromScene(anchor) - pos;
                horizontalScrollBar()->setValue(horizontalScrollBar()->value() + offset.x());
                verticalScrollBar()->setValue(verticalScrollBar()->value() + offset.y());
            }
            event->accept();
        } else if (event->modifiers().testFlag(Qt::AltModifier)) {
            auto *bar = horizontalScrollBar();
            bar->setValue(bar->value() - (delta ? delta : event->angleDelta().x()));
            event->accept();
        } else {
            QGraphicsView::wheelEvent(event);
        }
        if (dragging()) moveAxes(pos);
    }

    void drawBackground(QPainter *p, const QRectF &area) override
    {
        QGraphicsView::drawBackground(p, area);
        int step = 24;
        while (step * m_level < 1400)
            step *= 2;
        p->setPen(QPen(theme::kOutline, 0));
        for (int x = qFloor(area.left() / step) * step; x <= area.right(); x += step)
            for (int y = qFloor(area.top() / step) * step; y <= area.bottom(); y += step)
                p->drawPoint(x, y);
    }

    void drawForeground(QPainter *p, const QRectF &) override
    {
        if (!m_positions.isEmpty()) {
            if (!m_flow.stale.isEmpty()) {
                p->save();
                p->resetTransform();
                p->setPen(theme::kRed);
                p->drawText(viewport()->rect().adjusted(8, 6, -10, -6), Qt::AlignRight | Qt::AlignBottom,
                            tr("XML 无效，部分内容保留上次有效结果"));
                p->restore();
            }
            return;
        }
        p->save();
        p->resetTransform();
        if (property("startPage").toBool() && !property("hasProject").toBool()) { p->restore(); return; }
        p->translate(viewport()->rect().center());
        p->setPen(theme::kText);
        p->drawText(QRect(-150, -38, 300, 28), Qt::AlignCenter,
                    property("hasProject").toBool() ? tr("等待可用的扩展入口或任务") : tr("未打开项目"));
        p->setPen(theme::kMuted);
        p->drawText(QRect(-200, -4, 400, 26), Qt::AlignCenter, tr("右键拖动平移     Ctrl + 滚轮缩放"));
        p->restore();
    }

private:
    // 每条时间轴的图元、节点图元、内容摘要和当前位置。内容不变的时间轴在重建时沿用。
    QHash<QString, QList<QGraphicsItem *>> m_parts, m_nodes;
    QHash<QString, QByteArray> m_prints;
    QHash<QString, QPointF> m_placed;
    QString m_live;
    QGraphicsItem *m_mark = nullptr;
    void mark();
    // 阶段框和跨时间轴连线，每次重建。
    QList<QGraphicsItem *> m_shared;
    std::unique_ptr<MapView> m_peek;
    struct Moving { QGraphicsItem *item; QPointF base; bool vertical; };
    QList<Moving> m_moving;
    QList<QGraphicsItem *> m_stretched;
    QStringList m_drag, m_dragNodes;
    double m_shift = 0, m_low = 0, m_high = 0;
    bool m_far = false, m_ready = false, m_grabbed = false;
    QPoint m_press;
    bool dragging() const { return !m_drag.isEmpty() || !m_dragNodes.isEmpty(); }
    bool beginDrag(QPoint at);
    void settleDrag();
    void applyDetail();
    void drop(const QString &section);
    QByteArray fingerprint(int section) const;
    NodeItem *nodeAt(QPoint at) const;
    GroupStage *m_stage = nullptr;
    void zoomStage(int level);
    int stageLevel() const;
    struct GroupAt { QString section, group; int index = -1; };
    GroupAt groupAt(QPoint at) const;
    bool editable(const FlowSection &section) const;
    bool pickSection(QMouseEvent *event);
    void jump(const Place &place);
    QImage picture(const Place &place);
    bool m_picking = false;
    // 最近选中的节点，用于判断当前调用链。
    Anchor m_anchor;
    void remember(const QString &section, int node);
    void moveAxes(QPoint pos);
    void fitSelection();
    void keyPressEvent(QKeyEvent *event) override;
    QPointF m_dragLast, m_dragStart;
    void arrangeSections();
    bool m_panned = false;
    bool handleToggle(QPoint point);
    void rebuild();
    void toggle(const QString &path);
    void alignStart();
    FlowLayout m_flow;
    QString m_only;
    QSet<QString> m_folded;
    QMap<QString, QPointF> m_positions;
    QRectF m_content;
    double m_startMargin = 82;
    bool m_align = true;
    bool m_notes = true;
    QPoint m_lastPosition;
    int m_level = 100;
};
}
