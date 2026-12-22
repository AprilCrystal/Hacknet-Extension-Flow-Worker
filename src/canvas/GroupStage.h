#pragma once
#include "CanvasEdit.h"
#include "layout/FlowLayout.h"
#include <QAbstractScrollArea>
#include <QWidget>

class QLabel;
class QMenu;
class QToolButton;

namespace hefw {
class StageView;

// 分组内的横向时间轴。每个触发条件占一条轨道，条件写在轨道起点的箭头上，动作按触发时刻排列。
class GroupStage final : public QWidget
{
    Q_OBJECT
public:
    explicit GroupStage(QWidget *parent);
    // 分组已不存在时返回 false。group 为分组键，找不到时按内容寻找最接近的分组。
    bool show(const FlowLayout &flow, const QString &section, const QString &group);
    const QString &section() const { return m_section; }
    const QString &group() const { return m_group; }
    void select(ElementRef ref);
    StageView *view() const { return m_view; }

signals:
    void closed();
    void groupChosen(QString section, QString group);
    void editRequested(const CanvasEdit &edit);
    void picked(ElementRef ref);
    void menuRequested(QMenu *menu, ElementRef ref);
    void scaleChanged(int percent);

private:
    friend class StageView;
    void switcher();
    QString m_section, m_group, m_object;
    QToolButton *m_crumb, *m_name, *m_action, *m_condition;
    QLabel *m_hint;
    StageView *m_view;
    FlowSection m_model;
};

class StageView final : public QAbstractScrollArea
{
    Q_OBJECT
public:
    struct Block {
        int node = 0;
        ElementRef ref;
        double time = 0, delay = 0;
        QString title, summary, link, tooltip, key;
        FlowKind kind = FlowKind::Action;
        // 属于其他分组，或引用的目标不存在。
        bool foreign = false, missing = false, mod = false;
        QRectF box;
    };
    struct Lane {
        enum Kind { File, Condition, Goals, Command, Script } kind = Condition;
        int node = 0;
        ElementRef container;
        QString title, clause, tooltip;
        double start = 0;
        int depth = 0;
        QList<Block> blocks;
        double top = 0, height = 0;
        // 条目只有先后，没有各自的时刻。
        bool ordered() const { return kind == Goals || kind == Script; }
        bool timed() const { return kind == Condition; }
    };
    explicit StageView(GroupStage *stage);
    void load(const FlowSection &section, int group);
    const QList<Lane> &lanes() const { return m_lanes; }
    void select(ElementRef ref);
    QList<ElementRef> selection() const { return m_selected; }
    void fit();
    void scale(double factor, double anchor = -1);
    double pixels() const { return m_scale; }
    // 时刻对应的横坐标，视口坐标。
    double x(double time) const;
    double timeAt(double x) const;
    QRectF blockRect(const Block &block) const;
    QRectF labelRect(const Lane &lane) const;
    QRectF addRect(const Lane &lane) const;

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    bool viewportEvent(QEvent *event) override;
    bool event(QEvent *event) override;

private:
    struct Hit { int lane = -1, block = -1; bool add = false, label = false, link = false; };
    Hit hit(QPointF at) const;
    void arrange();
    void ranges();
    void drawBlock(QPainter &p, const Block &block, const QRectF &box, bool ghost) const;
    void drawLane(QPainter &p, int index) const;
    double snap(double time, bool fine) const;
    double step() const;
    void drop(QPointF at, bool fine);
    int orderAt(const Lane &lane, QPointF at) const;
    void reveal(const Block &block);
    void addTo(int lane, double time);
    const Block *block(ElementRef ref) const;
    QList<ElementRef> picked() const;
    void refine();
    void nudge(double by);
    void reorder(int by);
    void walk(int by);
    void pick(ElementRef ref, bool toggle);
    GroupStage *m_stage;
    QList<Lane> m_lanes;
    QList<ElementRef> m_selected;
    double m_scale = 120, m_origin = 0, m_end = 0, m_height = 0;
    bool m_fitted = false;
    // 拖动和悬停状态，均为视口坐标。
    QPointF m_press, m_mouse{-1, -1};
    QPoint m_pan;
    Hit m_grab, m_hover;
    bool m_dragging = false, m_panning = false, m_panned = false, m_fine = false;
    int m_target = -1, m_active = -1;
    QStringList m_keys;
};
}
