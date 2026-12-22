#include "GroupStage.h"
#include "ui/Theme.h"
#include <QApplication>
#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QFileInfo>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>
#include <QToolButton>
#include <QToolTip>
#include <QVBoxLayout>
#include <cmath>

namespace hefw {
namespace {
constexpr double kGutter = 186, kRuler = 30, kPad = 26, kBlock = 38, kPitch = 44, kHead = 36, kFile = 36;
constexpr double kMinScale = 3, kMaxScale = 600;
QString name(const QString &path) { return QFileInfo(path).fileName(); }
QString seconds(double t) { return QString("+%1 s").arg(t, 0, 'g', 6); }

QColor tint(const StageView::Block &b)
{
    if (b.missing) return theme::kRed;
    if (b.kind == FlowKind::Mounted) return theme::kAccent;
    return b.kind == FlowKind::Event ? theme::kBlue : theme::kGreen;
}
}

GroupStage::GroupStage(QWidget *parent) : QWidget(parent)
{
    setObjectName("groupStage");
    setAttribute(Qt::WA_StyledBackground);
    theme::style(this, "#groupStage{background:@canvas}#stageBar{background:@panel;border-bottom:1px solid @line}");
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    auto *bar = new QWidget;
    bar->setObjectName("stageBar");
    bar->setAttribute(Qt::WA_StyledBackground);
    auto *row = new QHBoxLayout(bar);
    row->setContentsMargins(8, 5, 8, 5);
    row->setSpacing(6);
    auto button = [&](const QString &text, const char *id, const QString &tip) {
        auto *b = new QToolButton;
        b->setText(text);
        b->setObjectName(id);
        b->setToolTip(tip);
        b->setAccessibleName(tip);
        b->setToolButtonStyle(Qt::ToolButtonTextOnly);
        b->setFocusPolicy(Qt::TabFocus);
        row->addWidget(b);
        return b;
    };
    m_crumb = button(tr("← 流程图"), "stageBack", tr("返回流程图 (Esc)"));
    m_crumb->setProperty("boxed", true);
    m_name = button({}, "stageGroups", tr("切换到其他分组"));
    m_name->setPopupMode(QToolButton::InstantPopup);
    auto *menu = new QMenu(m_name);
    m_name->setMenu(menu);
    connect(menu, &QMenu::aboutToShow, this, &GroupStage::switcher);
    m_hint = new QLabel;
    m_hint->setProperty("role", "muted");
    m_hint->setTextFormat(Qt::PlainText);
    row->addWidget(m_hint);
    row->addStretch();
    m_condition = button(tr("+ 条件"), "stageCondition", tr("新建触发条件"));
    m_condition->setProperty("boxed", true);
    m_action = button(tr("+ 动作"), "stageAction", tr("在当前轨道新建动作 (N)"));
    m_action->setProperty("boxed", true);
    auto *all = button({}, "stageFit", tr("适应窗口 (F)"));
    all->setToolButtonStyle(Qt::ToolButtonIconOnly);
    all->setIcon(theme::icon(theme::Icon::Fit));
    auto *close = button({}, "stageClose", tr("关闭"));
    close->setToolButtonStyle(Qt::ToolButtonIconOnly);
    close->setIcon(theme::icon(theme::Icon::Close));
    layout->addWidget(bar);
    m_view = new StageView(this);
    layout->addWidget(m_view, 1);
    setFocusProxy(m_view);
    connect(m_crumb, &QToolButton::clicked, this, &GroupStage::closed);
    connect(close, &QToolButton::clicked, this, &GroupStage::closed);
    connect(all, &QToolButton::clicked, m_view, &StageView::fit);
    connect(m_condition, &QToolButton::clicked, this, [this] {
        for (const auto &lane : m_view->lanes())
            if (lane.kind == StageView::Lane::File) {
                CanvasEdit edit{CanvasEdit::Add, {}, lane.container};
                edit.at = m_condition->mapToGlobal(QPoint(0, m_condition->height()));
                return emit editRequested(edit);
            }
    });
    connect(m_action, &QToolButton::clicked, m_view, [this] {
        QKeyEvent press(QEvent::KeyPress, Qt::Key_N, Qt::NoModifier);
        QApplication::sendEvent(m_view, &press);
    });
}

void GroupStage::switcher()
{
    auto *menu = m_name->menu();
    menu->clear();
    for (int i = 0; i < m_model.groups.size(); ++i) {
        // 用分组的第一个节点说明内容，自动名称本身没有含义。
        QString about;
        for (const auto &n : m_model.nodes)
            if (n.group == i) {
                about = n.phrase.isEmpty() ? n.title : n.phrase;
                break;
            }
        auto *item = menu->addAction((m_model.groupNames.at(i) + "   " + about).replace("&", "&&"), this, [this, i] {
            emit groupChosen(m_section, m_model.groupKeys.at(i));
        });
        item->setCheckable(true);
        item->setChecked(m_model.groupKeys.at(i) == m_group);
    }
}

bool GroupStage::show(const FlowLayout &flow, const QString &section, const QString &group)
{
    const FlowSection *found = nullptr;
    for (const auto &s : flow.sections)
        if (s.path == section) found = &s;
    if (!found) return false;
    int at = found->groupKeys.indexOf(group);
    auto root = [&](int index) {
        for (int i = 1; i < found->nodes.size(); ++i)
            if (found->nodes.at(i).group == index) return i;
        return -1;
    };
    // 分组键可能随触发链改变，用起点对象再找一次。
    if (at < 0 && group == m_group && section == m_section && !m_object.isEmpty())
        for (int i = 0; i < found->groups.size() && at < 0; ++i)
            if (const int first = root(i); first >= 0 && found->nodes.at(first).object == m_object) at = i;
    if (at < 0) return false;
    const bool fresh = section != m_section || (found->groupKeys.at(at) != m_group && group != m_group);
    m_model = *found;
    m_section = section;
    m_group = found->groupKeys.at(at);
    if (const int first = root(at); first >= 0) m_object = found->nodes.at(first).object;
    m_view->load(m_model, at);
    if (m_view->lanes().isEmpty()) return false;
    m_name->setText((name(found->nodes.first().path) + "  ›  " + found->groupNames.at(at)).replace("&", "&&") + "  ▾");
    const auto &lanes = m_view->lanes();
    m_condition->setVisible(std::any_of(lanes.cbegin(), lanes.cend(), [](const auto &l) { return l.kind == StageView::Lane::File; }));
    m_action->setVisible(std::any_of(lanes.cbegin(), lanes.cend(), [](const auto &l) {
        return l.kind != StageView::Lane::File && l.kind != StageView::Lane::Command; }));
    m_hint->setText(m_view->lanes().size() > 1 ? tr("双击空白处新建，拖动改变时间") : QString());
    if (fresh) m_view->fit();
    return true;
}

void GroupStage::select(ElementRef ref) { m_view->select(ref); }

StageView::StageView(GroupStage *stage) : QAbstractScrollArea(stage), m_stage(stage)
{
    setObjectName("stageView");
    setAccessibleName(tr("组内时间轴"));
    setFrameShape(QFrame::NoFrame);
    setFocusPolicy(Qt::StrongFocus);
    viewport()->setMouseTracking(true);
    viewport()->setAttribute(Qt::WA_OpaquePaintEvent);
    connect(theme::notifier(), &theme::Notifier::changed, viewport(), qOverload<>(&QWidget::update));
}

void StageView::load(const FlowSection &section, int group)
{
    m_dragging = false;
    m_grab = {};
    m_lanes.clear();
    const auto parents = section.parents();
    double base = 0;
    for (const auto &n : section.nodes)
        if (n.group == group) { base = n.base; break; }
    auto when = [&](const FlowNode &n) { return n.seconds + n.base - base; };
    QHash<int, int> laneOf;
    QList<int> depth(section.nodes.size(), 0);
    auto block = [&](int i) {
        const auto &n = section.nodes.at(i);
        Block b;
        b.node = i;
        b.ref = {n.path, n.ordinal};
        b.delay = n.kind == FlowKind::Mounted ? n.delay : 0;
        b.time = when(n) + b.delay;
        b.title = n.title;
        b.summary = n.summary;
        b.tooltip = n.tooltip;
        b.kind = n.kind;
        b.key = n.object;
        b.mod = n.mod;
        b.foreign = n.group != group;
        // 去向记录在动作或它的触发点之后。
        for (const auto &edge : section.edges) {
            int from = edge.from;
            if (from != i && !(section.nodes.at(from).kind == FlowKind::Trigger && parents.at(from) == i)) continue;
            const auto &to = section.nodes.at(edge.to);
            if (edge.loop) b.link = "↺ " + name(to.path);
            else if (to.kind == FlowKind::File) b.link = "→ " + name(to.path);
            else if (to.kind == FlowKind::Missing) { b.link = tr("未找到 %1").arg(to.detail); b.missing = true; }
        }
        return b;
    };
    auto lane = [&](Lane::Kind kind, int i) -> Lane & {
        const auto &n = section.nodes.at(i);
        Lane l;
        l.kind = kind;
        l.node = i;
        l.container = {n.path, n.ordinal};
        l.title = n.title;
        l.tooltip = n.tooltip;
        l.start = when(n);
        l.depth = depth.at(i);
        laneOf.insert(i, m_lanes.size());
        m_lanes.append(l);
        return m_lanes.last();
    };
    // 条件轨道包含该条件的全部动作。已拆到其他分组的动作以淡色显示。
    auto condition = [&](int i) {
        if (laneOf.contains(i)) return;
        const auto &n = section.nodes.at(i);
        auto &l = lane(Lane::Condition, i);
        if (!n.phrase.isEmpty()) {
            l.title = n.phrase;
            l.clause = n.clause;
        }
        for (int j = i + 1; j < section.nodes.size(); ++j) {
            const auto &child = section.nodes.at(j);
            if (parents.at(j) == i && (child.kind == FlowKind::Action || child.kind == FlowKind::Mounted) && child.owner == n.ordinal)
                l.blocks.append(block(j));
        }
    };
    if (section.nodes.first().expanded && group == 0) lane(Lane::File, 0).title = name(section.path);
    for (int i = 1; i < section.nodes.size(); ++i) {
        const auto &n = section.nodes.at(i);
        const int up = parents.at(i);
        depth[i] = depth.at(up) + (n.kind == FlowKind::File && n.expanded ? 1 : 0);
        if (n.group != group) continue;
        const auto &parent = section.nodes.at(up);
        if (n.kind == FlowKind::File && n.expanded) {
            lane(Lane::File, i).title = name(n.path);
        } else if (n.kind == FlowKind::Condition && !n.phrase.isEmpty()) {
            condition(i);
        } else if (n.kind == FlowKind::Script) {
            if (laneOf.contains(up) && m_lanes.at(laneOf.value(up)).kind == Lane::Script) {
                laneOf.insert(i, laneOf.value(up));
            } else {
                auto &l = lane(Lane::Script, i);
                l.container = {n.path, n.owner};
                l.title = tr("脚本指令");
            }
            auto b = block(i);
            b.time = when(n);
            m_lanes[laneOf.value(i)].blocks.append(b);
        } else if (n.kind == FlowKind::Event) {
            bool goals = false;
            for (int j = i + 1; j < section.nodes.size(); ++j)
                goals |= parents.at(j) == i && section.nodes.at(j).kind == FlowKind::Action;
            // 目标列表的 clause 为空，且没有自己的正文。
            goals |= n.owner == 0 && n.summary.isEmpty() && n.title.startsWith(QCoreApplication::translate("FlowLayout", "任务目标"));
            if (goals) {
                auto &l = lane(Lane::Goals, i);
                for (int j = i + 1; j < section.nodes.size(); ++j)
                    if (parents.at(j) == i && section.nodes.at(j).kind == FlowKind::Action) l.blocks.append(block(j));
            } else {
                auto &l = lane(Lane::Command, i);
                l.container = {n.path, n.owner};
                auto b = block(i);
                if (b.summary.isEmpty()) b.summary = n.detail;
                l.blocks.append(b);
            }
        } else if (n.kind == FlowKind::Action || n.kind == FlowKind::Mounted) {
            if (parent.kind == FlowKind::Condition) condition(up);
            else if (parent.kind == FlowKind::Event && !laneOf.contains(up)) {
                auto &l = lane(Lane::Goals, up);
                for (int j = up + 1; j < section.nodes.size(); ++j)
                    if (parents.at(j) == up) l.blocks.append(block(j));
            } else if (parent.kind == FlowKind::Floating || parent.kind == FlowKind::File || parent.kind == FlowKind::Resource) {
                // 游离轴只包含一个动作，轨道标题取自它所在的条件。
                if (!laneOf.contains(up) || m_lanes.at(laneOf.value(up)).kind == Lane::File) {
                    auto &l = lane(Lane::Condition, up);
                    l.container = {n.path, n.owner};
                    l.title = parent.kind == FlowKind::Floating && !parent.phrase.isEmpty() ? parent.phrase : tr("未放入条件");
                    l.clause = parent.kind == FlowKind::Floating ? parent.clause : QString();
                    l.start = when(n);
                }
                m_lanes[laneOf.value(up)].blocks.append(block(i));
            }
        }
    }
    m_origin = 0;
    m_end = 0;
    for (const auto &l : std::as_const(m_lanes)) {
        if (l.ordered()) continue;
        m_origin = qMin(m_origin, l.start);
        m_end = qMax(m_end, l.start);
        for (const auto &b : l.blocks) m_end = qMax(m_end, b.time);
    }
    refine();
    arrange();
    viewport()->update();
}

// 重新解析后按对象标识恢复选择。
void StageView::refine()
{
    const auto keys = std::exchange(m_keys, {});
    m_selected.clear();
    for (const auto &l : std::as_const(m_lanes))
        for (const auto &b : l.blocks)
            if (!b.key.isEmpty() && keys.contains(b.key) && !m_selected.contains(b.ref)) {
                m_selected.append(b.ref);
                m_keys.append(b.key);
            }
    if (m_active >= m_lanes.size()) m_active = -1;
}

void StageView::arrange()
{
    const double space = qMax(420., viewport()->width() - kGutter - 40);
    double y = 0;
    const QFontMetrics bold(theme::font(12, QFont::DemiBold)), small(theme::font(11));
    for (auto &l : m_lanes) {
        l.top = y;
        if (l.kind == Lane::File) {
            l.height = kFile;
            y += l.height;
            continue;
        }
        const double head = l.timed() ? kHead : 6;
        QList<double> ends;
        double cursor = 0;
        int row = 0;
        int number = 0;
        for (auto &b : l.blocks) {
            const int top = bold.horizontalAdvance(b.title) + (l.timed() && b.delay > 0 ? 14 + small.horizontalAdvance(seconds(b.delay)) : 0)
                + (b.mod ? 26 : 0) + (l.ordered() ? 22 : 0);
            const int bottom = small.horizontalAdvance(b.summary.left(80)) + (b.link.isEmpty() ? 0 : 12 + small.horizontalAdvance(b.link));
            const double width = qBound(112, qMax(top, bottom) + 24, 268);
            double left = (b.time - m_origin) * m_scale;
            if (l.ordered()) {
                if (cursor > 0 && cursor + width > space) { cursor = 0; ++row; }
                left = cursor;
                cursor += width + 10;
            } else {
                // 同一时刻的动作按 XML 顺序向下排列。
                row = 0;
                while (row < ends.size() && ends.at(row) > left) ++row;
                if (row == ends.size()) ends.append(0);
                ends[row] = left + width + 8;
            }
            b.box = QRectF(left, y + head + row * kPitch, width, kBlock);
            ++number;
        }
        const int rows = l.ordered() ? row + 1 : qMax(1, int(ends.size()));
        l.height = head + rows * kPitch + 8;
        y += l.height;
    }
    m_height = y + 40;
    ranges();
}

void StageView::ranges()
{
    const double width = viewport()->width() - kGutter, height = viewport()->height() - kRuler;
    double right = 0;
    for (const auto &l : std::as_const(m_lanes))
        for (const auto &b : l.blocks) right = qMax(right, b.box.right());
    const double total = kPad + right + qMax(80., width * .4);
    horizontalScrollBar()->setPageStep(int(width));
    horizontalScrollBar()->setSingleStep(40);
    horizontalScrollBar()->setRange(0, right + kPad < width ? 0 : qMax(0, int(total - width)));
    verticalScrollBar()->setPageStep(int(height));
    verticalScrollBar()->setSingleStep(24);
    verticalScrollBar()->setRange(0, qMax(0, int(m_height - height)));
}

double StageView::x(double time) const
{
    return kGutter + kPad + (time - m_origin) * m_scale - horizontalScrollBar()->value();
}

double StageView::timeAt(double x) const
{
    return m_origin + (x - kGutter - kPad + horizontalScrollBar()->value()) / m_scale;
}

QRectF StageView::blockRect(const Block &b) const
{
    return b.box.translated(kGutter + kPad - horizontalScrollBar()->value(), kRuler - verticalScrollBar()->value());
}

QRectF StageView::addRect(const Lane &lane) const
{
    if (lane.kind == Lane::Command || lane.container.id < 0) return {};
    return {kGutter - 72, kRuler + lane.top - verticalScrollBar()->value() + 7, 62, 22};
}

QRectF StageView::labelRect(const Lane &lane) const
{
    if (!lane.timed()) return {};
    const QFontMetrics title(theme::font(12, QFont::DemiBold)), small(theme::font(11));
    const double width = qMin(520, title.horizontalAdvance(lane.title) + (lane.clause.isEmpty() ? 0 : small.horizontalAdvance(lane.clause) + 12) + 22);
    // 横向滚动时停在左侧，始终能看到条件。
    const double left = qMax(kGutter + 10, x(lane.start) + 14);
    return {left, kRuler + lane.top - verticalScrollBar()->value() + 6, width, 24};
}

double StageView::step() const
{
    static const double sizes[]{.05, .1, .25, .5, 1, 2, 5, 10, 15, 30, 60};
    for (double s : sizes)
        if (s * m_scale >= 9) return s;
    return 60;
}

double StageView::snap(double time, bool fine) const
{
    const double unit = fine ? .01 : step();
    return qMax(0., std::round(std::round(time / unit) * unit * 1000) / 1000);
}

void StageView::fit()
{
    const double span = m_end - m_origin, space = viewport()->width() - kGutter - kPad - 240;
    m_fitted = isVisible();
    m_scale = span > 0 && space > 0 ? qBound(kMinScale, space / span, 160.) : 120;
    arrange();
    horizontalScrollBar()->setValue(0);
    viewport()->update();
    emit m_stage->scaleChanged(qRound(m_scale));
}

void StageView::scale(double factor, double anchor)
{
    if (anchor < 0) anchor = kGutter + (viewport()->width() - kGutter) / 2;
    const double time = timeAt(anchor);
    m_scale = qBound(kMinScale, m_scale * factor, kMaxScale);
    m_fitted = true;
    arrange();
    horizontalScrollBar()->setValue(int(horizontalScrollBar()->value() + x(time) - anchor));
    viewport()->update();
    emit m_stage->scaleChanged(qRound(m_scale));
}

StageView::Hit StageView::hit(QPointF at) const
{
    Hit result;
    if (at.y() < kRuler) return result;
    const double y = at.y() - kRuler + verticalScrollBar()->value();
    for (int i = 0; i < m_lanes.size(); ++i) {
        const auto &l = m_lanes.at(i);
        if (y < l.top || y >= l.top + l.height) continue;
        result.lane = i;
        if (at.x() < kGutter) {
            result.add = addRect(l).contains(at);
            return result;
        }
        for (int j = l.blocks.size() - 1; j >= 0; --j)
            if (const auto box = blockRect(l.blocks.at(j)); box.contains(at)) {
                result.block = j;
                const auto &b = l.blocks.at(j);
                if (!b.link.isEmpty() && !b.missing) {
                    const double width = QFontMetrics(theme::font(11)).horizontalAdvance(b.link) + 14;
                    result.link = at.x() > box.right() - width && at.y() > box.center().y();
                }
                return result;
            }
        result.label = labelRect(l).contains(at);
    }
    return result;
}

const StageView::Block *StageView::block(ElementRef ref) const
{
    for (const auto &l : m_lanes)
        for (const auto &b : l.blocks)
            if (b.ref == ref) return &b;
    return nullptr;
}

void StageView::drawBlock(QPainter &p, const Block &b, const QRectF &box, bool ghost) const
{
    const bool selected = m_selected.contains(b.ref);
    const bool hover = !m_dragging && m_hover.block >= 0 && m_hover.lane >= 0 &&
        m_lanes.at(m_hover.lane).blocks.value(m_hover.block).ref == b.ref;
    const auto color = tint(b);
    p.save();
    if (b.foreign && !ghost) p.setOpacity(.42);
    if (ghost) p.setOpacity(.88);
    const auto fill = theme::mix(color, selected || hover ? theme::kHover : theme::kRaised, .1);
    p.setPen(QPen(selected ? theme::kAccent : b.missing ? theme::kRed : hover ? color : theme::kOutline, selected ? 2 : 1));
    p.setBrush(fill);
    const auto body = box.adjusted(.5, .5, -.5, -.5);
    p.drawRoundedRect(body, 5, 5);
    p.setPen(Qt::NoPen);
    p.setBrush(color);
    p.drawRoundedRect(QRectF(box.left(), box.top() + 5, 3, box.height() - 10), 1.5, 1.5);
    const auto inner = box.adjusted(11, 3, -8, -3);
    const auto bold = theme::font(12, QFont::DemiBold), small = theme::font(11);
    const QFontMetrics big(bold), little(small);
    double right = inner.right();
    auto tag = [&](const QString &text, const QColor &ink) {
        const double width = little.horizontalAdvance(text);
        p.setFont(small);
        p.setPen(ink);
        p.drawText(QRectF(right - width, inner.top(), width, 16), Qt::AlignVCenter | Qt::AlignRight, text);
        right -= width + 8;
    };
    if (b.delay > 0) tag(seconds(b.delay), theme::kAccent);
    if (b.mod) tag("PF", theme::kViolet);
    p.setFont(bold);
    p.setPen(theme::kText);
    p.drawText(QRectF(inner.left(), inner.top(), right - inner.left(), 16), Qt::AlignVCenter,
               big.elidedText(b.title, Qt::ElideRight, int(right - inner.left())));
    right = inner.right();
    p.setFont(small);
    if (!b.link.isEmpty()) {
        const auto text = little.elidedText(b.link, Qt::ElideMiddle, int(inner.width() * .7));
        const double width = little.horizontalAdvance(text);
        p.setPen(b.missing ? theme::kRed : theme::kBlue);
        p.drawText(QRectF(right - width, inner.top() + 16, width, 16), Qt::AlignVCenter | Qt::AlignRight, text);
        right -= width + 8;
    }
    p.setPen(theme::kMuted);
    if (right - inner.left() > 16)
        p.drawText(QRectF(inner.left(), inner.top() + 16, right - inner.left(), 16), Qt::AlignVCenter,
                   little.elidedText(b.summary, Qt::ElideRight, int(right - inner.left())));
    p.restore();
}

void StageView::drawLane(QPainter &p, int index) const
{
    const auto &l = m_lanes.at(index);
    const double top = kRuler + l.top - verticalScrollBar()->value(), width = viewport()->width();
    if (top > viewport()->height() || top + l.height < kRuler) return;
    const QRectF band(0, top, width, l.height);
    p.save();
    p.setClipRect(QRectF(kGutter, kRuler, width - kGutter, viewport()->height()), Qt::IntersectClip);
    if (l.kind == Lane::File) p.fillRect(band, theme::mix(theme::kBlue, theme::kCanvas, .1));
    else if (m_dragging && m_target == index) p.fillRect(band, theme::mix(theme::kAccent, theme::kCanvas, .1));
    p.setPen(theme::kLine);
    p.drawLine(QPointF(0, band.bottom() - .5), QPointF(width, band.bottom() - .5));
    if (l.kind == Lane::File) {
        p.setFont(theme::font(11));
        p.setPen(theme::kMuted);
        // 载入时刻早于可见范围时写在左侧。
        const double at = qMax(kGutter + 10, x(l.start) + 6);
        p.drawText(QRectF(at, top, 300, l.height), Qt::AlignVCenter, tr("%1 载入").arg(seconds(l.start)));
        p.setPen(QPen(theme::kBlue, 1.5));
        p.drawLine(QPointF(x(l.start), top + 4), QPointF(x(l.start), band.bottom() - 4));
    }
    if (l.timed()) {
        const double y = top + 18, from = x(l.start);
        const auto label = labelRect(l);
        double last = label.right() + 34;
        const auto ink = theme::mix(theme::kViolet, theme::kCanvas, .75);
        p.setPen(QPen(theme::mix(theme::kMuted, theme::kCanvas, .55), 1));
        for (const auto &b : l.blocks) {
            const double at = x(b.time);
            last = qMax(last, at + 22);
            p.drawLine(QPointF(at + .5, y), QPointF(at + .5, blockRect(b).top() + 6));
        }
        p.setPen(QPen(ink, 1.8, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(from, y), QPointF(last, y));
        p.setBrush(ink);
        p.setPen(Qt::NoPen);
        p.drawPolygon(QPolygonF{{last + 8, y}, {last - 1, y - 4.5}, {last - 1, y + 4.5}});
        p.drawEllipse(QPointF(from, y), 4, 4);
        for (const auto &b : l.blocks) {
            const double at = x(b.time);
            if (at < label.left() || at > label.right()) p.drawEllipse(QPointF(at, y), 2.6, 2.6);
        }
        // 条件写在箭头上。
        const bool hover = m_hover.lane == index && m_hover.label;
        p.setPen(QPen(hover ? theme::kViolet : theme::mix(theme::kViolet, theme::kPanel, .45), 1));
        p.setBrush(theme::mix(theme::kViolet, theme::kPanel, hover ? .26 : .16));
        p.drawRoundedRect(label, 12, 12);
        const auto bold = theme::font(12, QFont::DemiBold), small = theme::font(11);
        double room = label.width() - 20;
        const auto phrase = QFontMetrics(bold).elidedText(l.title, Qt::ElideMiddle, int(room));
        p.setFont(bold);
        p.setPen(theme::mix(theme::kViolet, theme::kText, .7));
        p.drawText(label.adjusted(10, 0, -10, 0), Qt::AlignVCenter, phrase);
        room -= QFontMetrics(bold).horizontalAdvance(phrase) + 12;
        if (!l.clause.isEmpty() && room > 20) {
            p.setFont(small);
            p.setPen(theme::kMuted);
            p.drawText(QRectF(label.right() - 10 - room, label.top(), room, label.height()), Qt::AlignVCenter,
                       QFontMetrics(small).elidedText(l.clause, Qt::ElideRight, int(room)));
        }
    }
    int number = 0;
    for (const auto &b : l.blocks) {
        ++number;
        const auto box = blockRect(b);
        const bool moving = m_dragging && m_selected.contains(b.ref);
        if (box.right() < kGutter || box.left() > width) continue;
        if (moving) {
            p.setPen(QPen(theme::kOutline, 1, Qt::DashLine));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(box.adjusted(.5, .5, -.5, -.5), 5, 5);
            continue;
        }
        drawBlock(p, b, box, false);
        if (l.ordered()) {
            p.setFont(theme::font(10, QFont::DemiBold));
            p.setPen(theme::kMuted);
            p.drawText(box.adjusted(0, 4, -8, 0), Qt::AlignRight | Qt::AlignTop, QString::number(number));
        }
    }
    if (l.blocks.isEmpty() && l.kind != Lane::File) {
        p.setFont(theme::font(12));
        p.setPen(theme::kMuted);
        const double at = l.timed() ? top + kHead : top + 6;
        p.drawText(QRectF(qMax(kGutter + 14, x(l.start)), at, 420, kBlock), Qt::AlignVCenter,
                   l.kind == Lane::Goals ? tr("没有目标，双击此处新建") : tr("还没有动作，双击此处新建"));
    }
    p.restore();

    // 左侧固定栏。
    p.save();
    p.setClipRect(QRectF(0, kRuler, kGutter, viewport()->height()), Qt::IntersectClip);
    const bool current = index == m_active;
    p.fillRect(QRectF(0, top, kGutter, l.height), l.kind == Lane::File ? theme::mix(theme::kBlue, theme::kPanel, .14) : theme::kPanel);
    if (current) p.fillRect(QRectF(0, top, 3, l.height), theme::kAccent);
    p.setPen(theme::kLine);
    p.drawLine(QPointF(0, band.bottom() - .5), QPointF(kGutter, band.bottom() - .5));
    const double left = 12 + qMin(4, l.depth) * 8 + (l.kind == Lane::File ? 0 : 8);
    const auto add = addRect(l);
    const double room = (add.isNull() ? kGutter - 8 : add.left() - 6) - left;
    const auto heading = l.kind == Lane::File ? theme::font(13, QFont::DemiBold) : theme::font(12);
    QString text = l.title;
    if (l.kind == Lane::Condition) text = tr("%1 个动作").arg(l.blocks.size());
    p.setFont(heading);
    p.setPen(l.kind == Lane::File ? theme::kText : theme::kMuted);
    p.drawText(QRectF(left, top, room, kFile), Qt::AlignVCenter, QFontMetrics(heading).elidedText(text, Qt::ElideMiddle, int(room)));
    if (!add.isNull()) {
        const bool hover = m_hover.lane == index && m_hover.add;
        p.setPen(QPen(hover ? theme::kAccent : theme::kOutline, 1));
        p.setBrush(hover ? theme::kHover : theme::kRaised);
        p.drawRoundedRect(add.adjusted(.5, .5, -.5, -.5), 4, 4);
        p.setFont(theme::font(11, QFont::DemiBold));
        p.setPen(hover ? theme::kAccentHover : theme::kText);
        p.drawText(add, Qt::AlignCenter, l.kind == Lane::File ? tr("+ 条件") : l.kind == Lane::Goals ? tr("+ 目标")
                                       : l.kind == Lane::Script ? tr("+ 指令") : tr("+ 动作"));
    }
    p.restore();
}

void StageView::paintEvent(QPaintEvent *)
{
    QPainter p(viewport());
    p.setRenderHint(QPainter::Antialiasing);
    const double width = viewport()->width(), height = viewport()->height();
    p.fillRect(viewport()->rect(), theme::kCanvas);
    p.fillRect(QRectF(0, kRuler, kGutter, height), theme::kPanel);

    // 刻度间距保持在可读范围。
    static const double sizes[]{.1, .2, .5, 1, 2, 5, 10, 20, 30, 60, 120, 300, 600, 1800, 3600, 7200};
    double major = sizes[15];
    for (double s : sizes)
        if (s * m_scale >= 74) { major = s; break; }
    const double minor = major / 5;
    p.save();
    p.setClipRect(QRectF(kGutter, 0, width - kGutter, height));
    const qint64 first = qFloor(timeAt(kGutter) / minor), last = qCeil(timeAt(width) / minor);
    for (qint64 i = first; i <= last; ++i) {
        const double at = std::round(x(i * minor)) + .5;
        const bool big = i % 5 == 0;
        p.setPen(big ? theme::kLine : theme::mix(theme::kLine, theme::kCanvas, .4));
        p.drawLine(QPointF(at, big ? kRuler : kRuler), QPointF(at, height));
    }
    p.restore();
    for (int i = 0; i < m_lanes.size(); ++i) drawLane(p, i);

    p.fillRect(QRectF(0, 0, width, kRuler), theme::kChrome);
    p.setPen(theme::kLine);
    p.drawLine(QPointF(0, kRuler - .5), QPointF(width, kRuler - .5));
    p.drawLine(QPointF(kGutter - .5, 0), QPointF(kGutter - .5, height));
    p.setFont(theme::font(11));
    p.setPen(theme::kMuted);
    p.drawText(QRectF(12, 0, kGutter - 20, kRuler), Qt::AlignVCenter, tr("相对本组开始"));
    p.save();
    p.setClipRect(QRectF(kGutter, 0, width - kGutter, height));
    for (qint64 i = first; i <= last; ++i) {
        const double at = std::round(x(i * minor)) + .5;
        const bool big = i % 5 == 0;
        p.setPen(theme::kOutline);
        p.drawLine(QPointF(at, kRuler - (big ? 9 : 5)), QPointF(at, kRuler - 1));
        if (!big) continue;
        p.setPen(theme::kMuted);
        p.drawText(QRectF(at + 4, 3, 90, 16), Qt::AlignVCenter, i * minor == 0 ? "0 s" : QString("%1 s").arg(i * minor, 0, 'g', 6));
    }

    // 鼠标处的时刻，或拖动后的新时刻。
    double at = -1;
    QString label;
    const bool timed = m_hover.lane >= 0 && !m_lanes.at(m_hover.lane).ordered() && !m_hover.add;
    if (m_dragging && m_grab.lane >= 0 && m_lanes.at(m_grab.lane).timed()) {
        const auto &b = m_lanes.at(m_grab.lane).blocks.at(m_grab.block);
        const auto &target = m_lanes.at(m_target >= 0 ? m_target : m_grab.lane);
        const double delay = snap(b.time + (m_mouse.x() - m_press.x()) / m_scale - target.start, m_fine);
        at = x(target.start + delay);
        label = seconds(delay);
    } else if (!m_dragging && timed && m_mouse.x() > kGutter && m_mouse.y() >= 0) {
        const double time = snap(timeAt(m_mouse.x()) - m_origin, false) + m_origin;
        at = x(time);
        label = QString("%1 s").arg(time, 0, 'g', 6);
    }
    if (at >= kGutter) {
        const auto ink = m_dragging ? theme::kAccent : theme::mix(theme::kAccent, theme::kCanvas, .5);
        p.setPen(QPen(ink, 1, m_dragging ? Qt::SolidLine : Qt::DashLine));
        p.drawLine(QPointF(at, kRuler), QPointF(at, height));
        const QFontMetrics fm(theme::font(11, QFont::DemiBold));
        QRectF tag(at - fm.horizontalAdvance(label) / 2. - 6, 4, fm.horizontalAdvance(label) + 12, kRuler - 9);
        if (tag.left() < kGutter + 2) tag.moveLeft(kGutter + 2);
        p.setPen(Qt::NoPen);
        p.setBrush(ink);
        p.drawRoundedRect(tag, 4, 4);
        p.setFont(theme::font(11, QFont::DemiBold));
        p.setPen(theme::kCanvas);
        p.drawText(tag, Qt::AlignCenter, label);
    }
    p.restore();

    if (m_dragging && m_grab.lane >= 0) {
        p.setClipRect(QRectF(kGutter, kRuler, width - kGutter, height));
        const auto &from = m_lanes.at(m_grab.lane);
        const auto &grabbed = from.blocks.at(m_grab.block);
        const auto offset = m_mouse - m_press;
        double dx = offset.x();
        if (from.timed()) {
            const auto &target = m_lanes.at(m_target >= 0 ? m_target : m_grab.lane);
            dx = x(target.start + snap(grabbed.time + offset.x() / m_scale - target.start, m_fine)) - x(grabbed.time);
        }
        for (const auto &l : std::as_const(m_lanes))
            for (const auto &b : l.blocks)
                if (m_selected.contains(b.ref)) drawBlock(p, b, blockRect(b).translated(dx, offset.y()), true);
        // 顺序轨道标出插入位置。
        if (m_target >= 0 && m_lanes.at(m_target).ordered()) {
            const auto &l = m_lanes.at(m_target);
            const int before = orderAt(l, m_mouse);
            QRectF box;
            for (const auto &b : l.blocks) {
                box = blockRect(b);
                if (b.ref.id == before) break;
            }
            const double line = before < 0 ? box.right() + 4 : box.left() - 5;
            p.setPen(QPen(theme::kAccent, 2.4, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(QPointF(line, box.top()), QPointF(line, box.bottom()));
        }
    }
    if (hasFocus()) {
        p.setClipping(false);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(theme::mix(theme::kAccent, theme::kCanvas, .5), 1));
        p.drawRect(QRectF(.5, .5, width - 1, height - 1));
    }
}

void StageView::resizeEvent(QResizeEvent *)
{
    // 首次显示前不知道宽度，显示后再适应一次。
    if (!m_fitted) return fit();
    arrange();
}

void StageView::pick(ElementRef ref, bool toggle)
{
    if (toggle && m_selected.contains(ref)) m_selected.removeAll(ref);
    else {
        if (!toggle) m_selected.clear();
        m_selected.append(ref);
    }
    m_keys.clear();
    for (const auto &r : std::as_const(m_selected))
        if (const auto *b = block(r); b && !b->key.isEmpty()) m_keys.append(b->key);
    viewport()->update();
}

void StageView::select(ElementRef ref)
{
    if (m_selected.size() == 1 && m_selected.first() == ref) return;
    for (int i = 0; i < m_lanes.size(); ++i) {
        if (m_lanes.at(i).timed() && m_lanes.at(i).container == ref) m_active = i;
        for (const auto &b : m_lanes.at(i).blocks)
            if (b.ref == ref) {
                m_active = i;
                pick(ref, false);
                reveal(b);
                return;
            }
    }
    m_selected.clear();
    m_keys.clear();
    viewport()->update();
}

void StageView::reveal(const Block &b)
{
    const auto box = blockRect(b);
    auto *h = horizontalScrollBar(), *v = verticalScrollBar();
    if (box.left() < kGutter + 6) h->setValue(int(h->value() + box.left() - kGutter - 20));
    else if (box.right() > viewport()->width() - 6) h->setValue(int(h->value() + qMin(box.right() - viewport()->width() + 20, box.left() - kGutter - 20)));
    if (box.top() < kRuler + 6) v->setValue(int(v->value() + box.top() - kRuler - 44));
    else if (box.bottom() > viewport()->height() - 6) v->setValue(int(v->value() + box.bottom() - viewport()->height() + 20));
}

// 按 XML 顺序排列，且属于同一个父元素的选中条目。
QList<ElementRef> StageView::picked() const
{
    QList<ElementRef> result;
    for (const auto &l : m_lanes) {
        for (const auto &b : l.blocks)
            if (m_selected.contains(b.ref) && !result.contains(b.ref)) result.append(b.ref);
        if (!result.isEmpty()) break;
    }
    std::sort(result.begin(), result.end(), [](const auto &a, const auto &b) { return a.id < b.id; });
    return result;
}

int StageView::orderAt(const Lane &lane, QPointF at) const
{
    for (const auto &b : lane.blocks) {
        const auto box = blockRect(b);
        if (at.y() < box.top() - 3 || (at.y() <= box.bottom() + 3 && at.x() < box.center().x())) return b.ref.id;
    }
    return -1;
}

void StageView::addTo(int lane, double time)
{
    if (lane < 0 || lane >= m_lanes.size()) return;
    const auto &l = m_lanes.at(lane);
    if (l.kind == Lane::Command || l.container.id < 0) return;
    m_active = lane;
    CanvasEdit edit{CanvasEdit::Add, {}, l.container};
    if (l.timed() && time > l.start) edit.delay = snap(time - l.start, false);
    edit.at = viewport()->mapToGlobal(QPoint(int(kGutter) + 20, int(kRuler + l.top - verticalScrollBar()->value() + 30)));
    emit m_stage->editRequested(edit);
}

void StageView::mousePressEvent(QMouseEvent *event)
{
    m_press = m_mouse = event->position();
    m_panned = false;
    if (event->button() == Qt::RightButton || event->button() == Qt::MiddleButton) {
        m_panning = true;
        m_pan = event->pos();
        return;
    }
    if (event->button() != Qt::LeftButton) return;
    const auto at = hit(event->position());
    if (at.lane >= 0) m_active = at.lane;
    if (at.add) return addTo(at.lane, -1);
    if (at.block < 0) {
        m_selected.clear();
        m_keys.clear();
        viewport()->update();
        if (at.label) emit m_stage->picked(m_lanes.at(at.lane).container);
        return;
    }
    const auto ref = m_lanes.at(at.lane).blocks.at(at.block).ref;
    if (at.link && !event->modifiers()) {
        CanvasEdit edit{CanvasEdit::Open, {ref}};
        return emit m_stage->editRequested(edit);
    }
    const bool toggle = event->modifiers().testFlag(Qt::ControlModifier);
    // 只在同一轨道内多选，跨轨道的条目不能一起移动。
    if (toggle && !m_selected.isEmpty()) {
        const auto &blocks = m_lanes.at(at.lane).blocks;
        if (std::none_of(blocks.cbegin(), blocks.cend(), [this](const Block &b) { return m_selected.contains(b.ref); })) m_selected.clear();
    }
    if (toggle || !m_selected.contains(ref)) pick(ref, toggle);
    m_grab = toggle ? Hit{} : at;
    emit m_stage->picked(ref);
    viewport()->update();
}

void StageView::mouseMoveEvent(QMouseEvent *event)
{
    m_mouse = event->position();
    if (m_panning) {
        const auto delta = event->pos() - m_pan;
        if (m_panned || delta.manhattanLength() > 3) {
            m_panned = true;
            m_pan = event->pos();
            horizontalScrollBar()->setValue(horizontalScrollBar()->value() - delta.x());
            verticalScrollBar()->setValue(verticalScrollBar()->value() - delta.y());
        }
        return;
    }
    const auto at = hit(m_mouse);
    if (m_grab.block >= 0 && event->buttons().testFlag(Qt::LeftButton)) {
        if (!m_dragging && (m_mouse - m_press).manhattanLength() >= QApplication::startDragDistance() &&
            m_lanes.at(m_grab.lane).kind != Lane::Command)
            m_dragging = true;
        if (m_dragging) {
            m_fine = event->modifiers().testFlag(Qt::ShiftModifier);
            // 只能放到同类轨道。脚本和目标只在各自列表内排序。
            const auto kind = m_lanes.at(m_grab.lane).kind;
            m_target = at.lane >= 0 && m_lanes.at(at.lane).kind == kind && m_lanes.at(at.lane).container.id >= 0 ? at.lane : m_grab.lane;
            viewport()->setCursor(Qt::ClosedHandCursor);
        }
        viewport()->update();
        return;
    }
    m_hover = at;
    viewport()->setCursor(at.add || at.link || at.label ? Qt::PointingHandCursor : Qt::ArrowCursor);
    viewport()->update();
}

void StageView::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton) {
        m_panning = false;
        return;
    }
    const auto grab = std::exchange(m_grab, {});
    if (std::exchange(m_dragging, false)) {
        m_grab = grab;
        drop(event->position(), event->modifiers().testFlag(Qt::ShiftModifier));
        m_grab = {};
    }
    m_target = -1;
    viewport()->unsetCursor();
    viewport()->update();
}

void StageView::drop(QPointF at, bool fine)
{
    const auto from = m_lanes.at(m_grab.lane);
    const auto grabbed = from.blocks.at(m_grab.block);
    const int to = m_target >= 0 ? m_target : m_grab.lane;
    const auto target = m_lanes.at(to);
    CanvasEdit edit{CanvasEdit::Move, picked(), target.container};
    if (edit.items.isEmpty()) return;
    if (!from.timed()) {
        edit.before = orderAt(target, at);
        const auto &blocks = target.blocks;
        // 位置没有变化。
        int first = -1, next = -1;
        for (int i = 0; i < blocks.size(); ++i)
            if (edit.items.contains(blocks.at(i).ref)) { if (first < 0) first = i; next = i + 1; }
        if (to == m_grab.lane && next - first == edit.items.size() &&
            (edit.items.contains({target.container.path, edit.before}) || edit.before == (next < blocks.size() ? blocks.at(next).ref.id : -1)))
            return;
        while (edit.items.contains({target.container.path, edit.before})) {
            int i = 0;
            while (i < blocks.size() && blocks.at(i).ref.id != edit.before) ++i;
            edit.before = i + 1 < blocks.size() ? blocks.at(i + 1).ref.id : -1;
        }
        return emit m_stage->editRequested(edit);
    }
    const double wanted = snap(grabbed.time + (at.x() - m_press.x()) / m_scale - target.start, fine);
    const double change = wanted - grabbed.delay;
    bool moved = to != m_grab.lane;
    for (const auto &ref : std::as_const(edit.items)) {
        const auto *b = block(ref);
        // 竖直拖动不改变时间，避免把未对齐的延迟舍入。
        const double delay = qAbs(at.x() - m_press.x()) < 4 ? b->delay : qMax(0., std::round((b->delay + change) * 1000) / 1000);
        moved |= !qFuzzyCompare(delay + 1, b->delay + 1);
        edit.delays.append(delay);
    }
    if (to == m_grab.lane) {
        // 同一时刻的动作可以上下交换顺序。
        edit.before = -2;
        if (!moved) {
            int before = -1;
            QList<Block> rest;
            for (const auto &b : target.blocks)
                if (!edit.items.contains(b.ref) && qAbs(b.time - grabbed.time) < 1e-6) rest.append(b);
            const auto centre = blockRect(grabbed).center().y() + at.y() - m_press.y();
            for (const auto &b : std::as_const(rest))
                if (centre < blockRect(b).center().y()) { before = b.ref.id; break; }
            if (rest.isEmpty()) return;
            if (before < 0) {
                const int last = rest.last().ref.id;
                for (const auto &b : target.blocks)
                    if (b.ref.id > last && !edit.items.contains(b.ref)) { before = b.ref.id; break; }
            }
            int next = -1;
            for (const auto &b : target.blocks)
                if (b.ref.id > edit.items.last().id) { next = b.ref.id; break; }
            if (before == next) return;
            edit.before = before;
        }
    }
    // 先更新画面，重新解析后以源码为准。
    QList<Block> moving;
    for (auto &l : m_lanes)
        for (int i = l.blocks.size() - 1; i >= 0; --i)
            if (const int k = edit.items.indexOf(l.blocks.at(i).ref); k >= 0) {
                auto b = l.blocks.takeAt(i);
                b.delay = edit.delays.at(k);
                b.time = target.start + b.delay;
                b.kind = b.delay > 0 ? FlowKind::Mounted : FlowKind::Action;
                moving.prepend(b);
            }
    auto &blocks = m_lanes[to].blocks;
    for (const auto &b : std::as_const(moving)) {
        m_end = qMax(m_end, b.time);
        int place = blocks.size();
        const int wantedId = edit.before == -2 ? b.ref.id : edit.before;
        if (wantedId >= 0)
            for (int i = 0; i < blocks.size(); ++i)
                if (edit.before == -2 ? blocks.at(i).ref.id > wantedId : blocks.at(i).ref.id == wantedId) { place = i; break; }
        blocks.insert(place, b);
    }
    m_active = to;
    arrange();
    emit m_stage->editRequested(edit);
}

void StageView::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton) return;
    m_grab = {};
    const auto at = hit(event->position());
    if (at.lane < 0 || at.add) return;
    const auto &l = m_lanes.at(at.lane);
    if (at.block >= 0) {
        if (!at.link) emit m_stage->editRequested({CanvasEdit::Edit, {l.blocks.at(at.block).ref}});
    } else if (at.label && l.node > 0) {
        emit m_stage->editRequested({CanvasEdit::Edit, {l.container}});
    } else if (l.kind == Lane::File) {
        if (event->position().x() < kGutter) emit m_stage->editRequested({CanvasEdit::Source, {l.container}});
        else addTo(at.lane, -1);
    } else {
        addTo(at.lane, event->position().x() > kGutter ? timeAt(event->position().x()) : -1);
    }
}

void StageView::wheelEvent(QWheelEvent *event)
{
    const int delta = event->angleDelta().y() ? event->angleDelta().y() : event->angleDelta().x();
    if (event->modifiers().testFlag(Qt::ControlModifier)) {
        if (delta) scale(std::pow(1.0016, delta), qMax(kGutter, event->position().x()));
        event->accept();
    } else if (event->modifiers() & (Qt::AltModifier | Qt::ShiftModifier)) {
        horizontalScrollBar()->setValue(horizontalScrollBar()->value() - delta);
        event->accept();
    } else {
        QAbstractScrollArea::wheelEvent(event);
    }
    viewport()->update();
}

void StageView::nudge(double by)
{
    CanvasEdit edit{CanvasEdit::Move, picked()};
    for (int i = 0; i < m_lanes.size(); ++i) {
        auto &l = m_lanes[i];
        if (!l.timed()) continue;
        for (auto &b : l.blocks) {
            if (!edit.items.contains(b.ref)) continue;
            edit.parent = l.container;
            b.delay = qMax(0., std::round((b.delay + by) * 1000) / 1000);
            b.time = l.start + b.delay;
            b.kind = b.delay > 0 ? FlowKind::Mounted : FlowKind::Action;
            m_end = qMax(m_end, b.time);
            edit.delays.append(b.delay);
        }
    }
    if (edit.delays.size() != edit.items.size() || edit.items.isEmpty()) return;
    edit.before = -2;
    arrange();
    viewport()->update();
    emit m_stage->editRequested(edit);
}

void StageView::reorder(int by)
{
    const auto items = picked();
    if (items.isEmpty()) return;
    for (const auto &l : std::as_const(m_lanes)) {
        int first = -1, last = -1;
        for (int i = 0; i < l.blocks.size(); ++i)
            if (items.contains(l.blocks.at(i).ref)) { if (first < 0) first = i; last = i; }
        if (first < 0) continue;
        CanvasEdit edit{CanvasEdit::Move, items, l.container};
        if (by < 0 && first == 0) return;
        if (by > 0 && last + 1 >= l.blocks.size()) return;
        edit.before = by < 0 ? l.blocks.at(first - 1).ref.id : last + 2 < l.blocks.size() ? l.blocks.at(last + 2).ref.id : -1;
        return emit m_stage->editRequested(edit);
    }
}

void StageView::walk(int by)
{
    QList<ElementRef> all;
    for (const auto &l : std::as_const(m_lanes))
        for (const auto &b : l.blocks) all.append(b.ref);
    if (all.isEmpty()) return;
    const int now = m_selected.isEmpty() ? -1 : int(all.indexOf(by < 0 ? m_selected.first() : m_selected.last()));
    const auto next = all.at(now < 0 ? 0 : qBound(0, now + by, int(all.size()) - 1));
    select(next);
    emit m_stage->picked(next);
}

bool StageView::event(QEvent *event)
{
    // 主窗口的快捷键不应抢走组内编辑使用的按键。
    if (event->type() == QEvent::ShortcutOverride) {
        auto *key = static_cast<QKeyEvent *>(event);
        for (auto standard : {QKeySequence::Copy, QKeySequence::Cut, QKeySequence::Paste})
            if (key->matches(standard)) { event->accept(); return true; }
        if ((key->modifiers() == Qt::ControlModifier && key->key() == Qt::Key_D) ||
            (key->modifiers() == Qt::NoModifier && QList<int>{Qt::Key_Delete, Qt::Key_Escape, Qt::Key_N, Qt::Key_F, Qt::Key_Home}.contains(key->key()))) {
            event->accept();
            return true;
        }
    }
    return QAbstractScrollArea::event(event);
}

void StageView::keyPressEvent(QKeyEvent *event)
{
    const auto items = picked();
    auto send = [&](CanvasEdit::Kind kind) {
        if (!items.isEmpty()) emit m_stage->editRequested({kind, items});
    };
    if (event->matches(QKeySequence::Copy)) return send(CanvasEdit::Copy);
    if (event->matches(QKeySequence::Cut)) return send(CanvasEdit::Cut);
    if (event->matches(QKeySequence::Paste)) {
        const int lane = m_hover.lane >= 0 && m_mouse.y() > kRuler ? m_hover.lane : m_active;
        if (lane < 0) return;
        CanvasEdit edit{CanvasEdit::Paste, {}, m_lanes.at(lane).container};
        if (m_lanes.at(lane).timed() && lane == m_hover.lane && m_mouse.x() > kGutter)
            edit.delay = snap(timeAt(m_mouse.x()) - m_lanes.at(lane).start, false);
        return emit m_stage->editRequested(edit);
    }
    const auto mods = event->modifiers() & ~Qt::KeypadModifier;
    if (mods == Qt::ControlModifier && event->key() == Qt::Key_D) return send(CanvasEdit::Duplicate);
    if (mods == Qt::AltModifier && (event->key() == Qt::Key_Up || event->key() == Qt::Key_Down))
        return reorder(event->key() == Qt::Key_Up ? -1 : 1);
    if (mods == Qt::NoModifier || mods == Qt::ShiftModifier) {
        const double by = mods == Qt::ShiftModifier ? .01 : step();
        switch (event->key()) {
        case Qt::Key_Left: return items.isEmpty() ? horizontalScrollBar()->setValue(horizontalScrollBar()->value() - 60) : nudge(-by);
        case Qt::Key_Right: return items.isEmpty() ? horizontalScrollBar()->setValue(horizontalScrollBar()->value() + 60) : nudge(by);
        case Qt::Key_Up: return walk(-1);
        case Qt::Key_Down: return walk(1);
        }
    }
    if (mods == Qt::NoModifier) {
        switch (event->key()) {
        case Qt::Key_Delete: return send(CanvasEdit::Remove);
        case Qt::Key_Return: case Qt::Key_Enter: return send(CanvasEdit::Edit);
        case Qt::Key_F: return fit();
        case Qt::Key_Home: horizontalScrollBar()->setValue(0); verticalScrollBar()->setValue(0); return;
        case Qt::Key_N: {
            int lane = m_active;
            if (lane < 0 || m_lanes.at(lane).kind == Lane::File || m_lanes.at(lane).kind == Lane::Command)
                for (lane = 0; lane < m_lanes.size(); ++lane)
                    if (m_lanes.at(lane).kind != Lane::File && m_lanes.at(lane).kind != Lane::Command) break;
            return addTo(lane, -1);
        }
        case Qt::Key_Escape:
            if (m_dragging) {
                m_dragging = false;
                m_grab = {};
                m_target = -1;
                viewport()->unsetCursor();
                viewport()->update();
            } else if (!m_selected.isEmpty()) {
                m_selected.clear();
                m_keys.clear();
                viewport()->update();
            } else {
                emit m_stage->closed();
            }
            return;
        }
    }
    QAbstractScrollArea::keyPressEvent(event);
}

void StageView::contextMenuEvent(QContextMenuEvent *event)
{
    if (m_panned) return;
    const auto at = hit(event->pos());
    QMenu menu(this);
    menu.setObjectName("stageMenu");
    auto send = [this](CanvasEdit edit) { emit m_stage->editRequested(edit); };
    if (at.lane >= 0) {
        m_active = at.lane;
        const auto lane = m_lanes.at(at.lane);
        if (at.block >= 0) {
            const auto b = lane.blocks.at(at.block);
            if (!m_selected.contains(b.ref)) pick(b.ref, false);
            const auto items = picked();
            menu.addAction(tr("编辑…"), this, [send, b] { send({CanvasEdit::Edit, {b.ref}}); });
            if (!b.link.isEmpty() && !b.missing)
                menu.addAction(tr("打开 %1").arg(b.link.mid(2)), this, [send, b] { send({CanvasEdit::Open, {b.ref}}); });
            menu.addAction(tr("定位源码"), this, [send, b] { send({CanvasEdit::Source, {b.ref}}); });
            menu.addSeparator();
            menu.addAction(tr("复制"), this, [send, items] { send({CanvasEdit::Copy, items}); })->setShortcut(QKeySequence::Copy);
            if (lane.kind != Lane::Command) {
                menu.addAction(tr("剪切"), this, [send, items] { send({CanvasEdit::Cut, items}); })->setShortcut(QKeySequence::Cut);
                menu.addAction(tr("创建副本"), this, [send, items] { send({CanvasEdit::Duplicate, items}); })->setShortcut(QKeySequence("Ctrl+D"));
                menu.addAction(tr("前移"), this, [this] { reorder(-1); })->setShortcut(QKeySequence("Alt+Up"));
                menu.addAction(tr("后移"), this, [this] { reorder(1); })->setShortcut(QKeySequence("Alt+Down"));
            }
            menu.addAction(tr("删除"), this, [send, items] { send({CanvasEdit::Remove, items}); })->setShortcut(QKeySequence::Delete);
            menu.addSeparator();
            emit m_stage->menuRequested(&menu, b.ref);
        } else {
            const double time = event->pos().x() > kGutter ? timeAt(event->pos().x()) : -1;
            if (!addRect(lane).isNull()) {
                menu.addAction(lane.kind == Lane::File ? tr("新建条件…") : lane.kind == Lane::Goals ? tr("新建目标…")
                                   : lane.kind == Lane::Script ? tr("新建指令…") : tr("在此处新建动作…"),
                               this, [this, lane = at.lane, time] { addTo(lane, time); });
                menu.addAction(tr("粘贴"), this, [this, send, lane, time] {
                    CanvasEdit edit{CanvasEdit::Paste, {}, lane.container};
                    if (lane.timed() && time > lane.start) edit.delay = snap(time - lane.start, false);
                    send(edit);
                })->setShortcut(QKeySequence::Paste);
            }
            if (lane.kind == Lane::Condition && lane.node > 0) {
                menu.addSeparator();
                menu.addAction(tr("编辑条件…"), this, [send, lane] { send({CanvasEdit::Edit, {lane.container}}); });
                menu.addAction(tr("创建条件副本"), this, [send, lane] { send({CanvasEdit::Duplicate, {lane.container}}); });
                menu.addAction(tr("删除条件和其中的动作"), this, [send, lane] { send({CanvasEdit::Remove, {lane.container}}); });
            }
            menu.addAction(tr("定位源码"), this, [send, lane] { send({CanvasEdit::Source, {lane.container}}); });
        }
        menu.addSeparator();
    }
    menu.addAction(tr("适应窗口 (F)"), this, &StageView::fit);
    menu.addAction(tr("返回流程图 (Esc)"), m_stage, &GroupStage::closed);
    menu.exec(event->globalPos());
}

bool StageView::viewportEvent(QEvent *event)
{
    if (event->type() == QEvent::Leave) {
        m_hover = {};
        m_mouse = {-1, -1};
        viewport()->update();
    } else if (event->type() == QEvent::ToolTip) {
        auto *help = static_cast<QHelpEvent *>(event);
        const auto at = hit(help->pos());
        QString text;
        if (at.lane >= 0) {
            const auto &l = m_lanes.at(at.lane);
            if (at.block >= 0) {
                text = l.blocks.at(at.block).tooltip + "\n\n" + tr("双击编辑，拖动改变时间，按住 Shift 精细调整");
                if (l.blocks.at(at.block).foreign) text += "\n" + tr("已拆分到其他分组，仍属于同一条件");
            } else if (at.label) {
                text = l.tooltip + "\n\n" + tr("双击编辑条件");
            } else if (at.add) {
                text = l.kind == Lane::File ? tr("新建触发条件") : l.kind == Lane::Goals ? tr("新建目标") : tr("新建动作");
            }
        }
        if (text.isEmpty()) QToolTip::hideText();
        else QToolTip::showText(help->globalPos(), "<qt>" + text.toHtmlEscaped().replace("\n", "<br>") + "</qt>", viewport());
        return true;
    }
    return QAbstractScrollArea::viewportEvent(event);
}
}
