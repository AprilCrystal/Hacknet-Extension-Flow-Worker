#pragma once
#include "layout/FlowLayout.h"
#include "editor/EditService.h"
#include <QGraphicsView>
#include <QMouseEvent>
#include <QScrollBar>
#include <QPainter>
#include <QGraphicsItem>

namespace hefw {
class MapView final : public QGraphicsView
{
    Q_OBJECT
signals:
    void layoutMenu(QMenu *menu, QString section, int index, QStringList selected);
    void axesMoved(QStringList sections, QPointF delta);
    void elementPicked(ElementRef ref);
    void editSource(ElementRef ref);
    void nodeMenu(QMenu *menu, ElementRef ref);
    void sourceRequested(const QString &path, int line);
    void timelineRequested(const QString &path);
    void zoomChanged(int level);
public:
    double freeColumn(const QString &owner) const {
        double right = 0;
        for (const auto &s : m_flow.sections)
            if (!s.floating() && m_positions.contains(s.path))
                right = qMax(right, m_positions.value(s.path).x() + (s.groups.isEmpty() ? 208 : s.groups.last().right()));
        return right + 90 - m_positions.value(owner).x();
    }
    const FlowLayout &model() const { return m_flow; }
    bool containsSection(const QString &path) const { return m_positions.contains(path); }
    void highlight(ElementRef ref);
    void setFlow(const FlowLayout &flow, const QString &only = {});
    void focusNode(const QString &path, int node);
    void fit();
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void showEvent(QShowEvent *event) override;
    MapView()
    {
        setScene(new QGraphicsScene(this));
        connect(scene(), &QGraphicsScene::selectionChanged, viewport(), qOverload<>(&QWidget::update));
        setSceneRect(-50000, -50000, 100000, 100000);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setTransformationAnchor(AnchorUnderMouse);
        setDragMode(RubberBandDrag);
        setBackgroundBrush(QColor("#191a1c"));
    }

    void zoom(int level)
    {
        const QPointF origin = mapToScene(QPoint(0,0));
        const bool atStart = !viewport()->underMouse() && !m_positions.isEmpty() &&
            qAbs(origin.x()+82)<4 && qAbs(origin.y()+22)<4;
        m_level = qBound(5, level, 300);
        setTransform(QTransform::fromScale(m_level / 100., m_level / 100.));
        if (atStart) alignStart();
        emit zoomChanged(m_level);
    }

    int level() const { return m_level; }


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
        if (event->button() == Qt::LeftButton && !event->modifiers().testFlag(Qt::ControlModifier) && handleToggle(event->pos()))
            return;
        QGraphicsView::mousePressEvent(event);
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (!m_drag.isEmpty()) {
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
        if (event->button() == Qt::LeftButton && !m_drag.isEmpty()) {
            moveAxes(event->pos());
            const auto ids = m_drag;
            m_drag.clear();
            viewport()->unsetCursor();
            if (m_dragLast != m_dragStart)
                emit axesMoved(ids, m_dragLast - m_dragStart);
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
        if (!m_drag.isEmpty()) moveAxes(pos);
    }

    void drawBackground(QPainter *p, const QRectF &area) override
    {
        QGraphicsView::drawBackground(p, area);
        int step = 24;
        while (step * m_level < 1400)
            step *= 2;
        p->setPen(QPen(QColor("#36373a"), 0));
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
                p->setPen(QColor("#ffae88"));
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
        p->setPen(QColor("#b9b9b8"));
        p->drawText(QRect(-150, -38, 300, 28), Qt::AlignCenter,
                    property("hasProject").toBool() ? tr("等待可用的扩展入口或任务") : tr("未打开项目"));
        p->setPen(QColor("#8d8f94"));
        p->drawText(QRect(-200, -4, 400, 26), Qt::AlignCenter, tr("右键拖动平移     Ctrl + 滚轮缩放"));
        p->restore();
    }

private:
    QMap<QString, QList<QGraphicsItem *>> m_parts;
    QStringList m_drag;
    bool m_picking = false;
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
    bool m_align = true;
    QPoint m_lastPosition;
    int m_level = 100;
};
}
