#include "Theme.h"

#include <QApplication>
#include <QFileInfo>
#include <QIconEngine>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QProxyStyle>
#include <QRegularExpression>
#include <QStyleHints>
#include <QStyleOption>
#include <QTableWidget>
#include <QTreeWidget>
#include <QWidget>
#include <QXmlStreamReader>
#include <cmath>

namespace hefw::theme {
namespace {
struct Slot { const char *name; QColor *color; QColor initial; };

// 首次使用时记下默认值，之后才允许更换。
const QList<Slot> &palette()
{
    static const QList<Slot> all{
        {"canvas", &kCanvas, kCanvas}, {"panel", &kPanel, kPanel}, {"chrome", &kChrome, kChrome}, {"raised", &kRaised, kRaised},
        {"hover", &kHover, kHover}, {"line", &kLine, kLine}, {"outline", &kOutline, kOutline}, {"text", &kText, kText},
        {"muted", &kMuted, kMuted}, {"disabled", &kDisabled, kDisabled}, {"accent", &kAccent, kAccent},
        {"accentHover", &kAccentHover, kAccentHover}, {"selection", &kSelection, kSelection}, {"blue", &kBlue, kBlue},
        {"violet", &kViolet, kViolet}, {"green", &kGreen, kGreen}, {"red", &kRed, kRed}, {"noticeBack", &kNoticeBack, kNoticeBack},
        {"removed", &kRemoved, kRemoved}, {"added", &kAdded, kAdded}};
    return all;
}

double luminance(const QColor &color)
{
    auto part = [](double v) { return v <= .04045 ? v / 12.92 : std::pow((v + .055) / 1.055, 2.4); };
    return .2126 * part(color.redF()) + .7152 * part(color.greenF()) + .0722 * part(color.blueF());
}

// 图标统一画在 16 × 16 网格内。
void draw(QPainter &p, Icon type)
{
    auto poly = [&p](std::initializer_list<QPointF> points) { p.drawPolyline(QPolygonF(points)); };
    auto line = [&p](double a, double b, double c, double d) { p.drawLine(QPointF(a, b), QPointF(c, d)); };
    auto box = [&p](double x, double y, double w, double h, double r = 1.5) {
        p.drawRoundedRect(QRectF(x, y, w, h), r, r);
    };
    auto sheet = [&] {
        poly({{9.5, 1.5}, {3.5, 1.5}, {3.5, 14.5}, {12.5, 14.5}, {12.5, 4.5}, {9.5, 1.5}, {9.5, 4.5}, {12.5, 4.5}});
    };
    switch (type) {
    case Icon::Flow:
        line(4, 5.5, 4, 10.5);
        poly({{4, 8}, {12, 8}, {12, 10.5}});
        for (auto at : {QPointF(4, 3.5), QPointF(4, 12.5), QPointF(12, 12.5)})
            p.drawEllipse(at, 2, 2);
        break;
    case Icon::Folder:
        p.drawPolygon(QPolygonF{{1.5, 3.5}, {6, 3.5}, {7.5, 5.5}, {14.5, 5.5}, {14.5, 13}, {1.5, 13}});
        break;
    case Icon::Float:
        box(2.5, 6, 7.5, 7.5);
        poly({{6, 3.5}, {6, 2.5}, {13.5, 2.5}, {13.5, 10}, {12.5, 10}});
        break;
    case Icon::Close:
        line(4.5, 4.5, 11.5, 11.5);
        line(4.5, 11.5, 11.5, 4.5);
        break;
    case Icon::Layout:
        box(1.5, 2.5, 13, 11);
        line(6, 2.5, 6, 13.5);
        line(6, 9.5, 14.5, 9.5);
        break;
    case Icon::Reset:
        p.drawArc(QRectF(3, 3, 10, 10), 140 * 16, -285 * 16);
        poly({{3, 2.5}, {3, 6}, {6.5, 6}});
        break;
    case Icon::ZoomIn:
        line(8, 3.5, 8, 12.5);
        [[fallthrough]];
    case Icon::ZoomOut:
        line(3.5, 8, 12.5, 8);
        break;
    case Icon::Fit:
        poly({{2, 5.5}, {2, 2.5}, {5, 2.5}});
        poly({{11, 2.5}, {14, 2.5}, {14, 5.5}});
        poly({{14, 10.5}, {14, 13.5}, {11, 13.5}});
        poly({{5, 13.5}, {2, 13.5}, {2, 10.5}});
        box(5, 5.5, 6, 5, 1);
        break;
    case Icon::Split:
        box(1.5, 2.5, 13, 11);
        line(8, 2.5, 8, 13.5);
        break;
    case Icon::Import:
        poly({{2, 10}, {2, 13.5}, {14, 13.5}, {14, 10}});
        line(8, 2, 8, 10);
        poly({{4.8, 6.8}, {8, 10}, {11.2, 6.8}});
        break;
    case Icon::New:
        poly({{8, 14.5}, {3, 14.5}, {3, 1.5}, {9.5, 1.5}, {12.5, 4.5}, {12.5, 7.5}});
        line(12, 9.5, 12, 15);
        line(9.2, 12.2, 14.8, 12.2);
        break;
    case Icon::Save:
        p.drawPolygon(QPolygonF{{2.5, 2.5}, {11, 2.5}, {13.5, 5}, {13.5, 13.5}, {2.5, 13.5}});
        poly({{5, 13.5}, {5, 9}, {11, 9}, {11, 13.5}});
        line(5.5, 5.5, 9, 5.5);
        break;
    case Icon::Xml:
        poly({{5, 4.5}, {1.8, 8}, {5, 11.5}});
        poly({{11, 4.5}, {14.2, 8}, {11, 11.5}});
        line(9, 3.5, 7, 12.5);
        break;
    case Icon::Text:
        sheet();
        line(5.8, 7.5, 10.2, 7.5);
        line(5.8, 10, 10.2, 10);
        line(5.8, 12.3, 8.5, 12.3);
        break;
    case Icon::Image:
        box(1.5, 2.5, 13, 11);
        p.drawEllipse(QPointF(5, 6), 1.2, 1.2);
        poly({{2, 12}, {6.5, 8.5}, {9, 10.5}, {11.5, 7.5}, {14.2, 10}});
        break;
    case Icon::Media:
        p.drawEllipse(QPointF(5, 12), 2, 1.8);
        p.drawEllipse(QPointF(12, 10.5), 2, 1.8);
        poly({{7, 12}, {7, 3.5}, {14, 2}, {14, 10.5}});
        break;
    case Icon::Binary:
        sheet();
        box(5.6, 7, 4.8, 4.8, .8);
        break;
    case Icon::Plugin:
        box(3, 6, 10, 7.5);
        line(6, 6, 6, 2.5);
        line(10, 6, 10, 2.5);
        break;
    case Icon::Project:
        box(2, 2, 12, 12, 2.5);
        line(5.5, 5, 5.5, 11);
        line(10.5, 5, 10.5, 11);
        line(5.5, 8, 10.5, 8);
        break;
    case Icon::Dot:
        p.setBrush(p.pen().color());
        p.drawEllipse(QPointF(8, 8), 3, 3);
        break;
    case Icon::Warning:
        p.drawPolygon(QPolygonF{{8, 2}, {14.5, 13.5}, {1.5, 13.5}});
        line(8, 6.5, 8, 9.5);
        p.drawPoint(QPointF(8, 11.6));
        break;
    case Icon::Error:
        p.drawEllipse(QPointF(8, 8), 6, 6);
        line(8, 4.8, 8, 8.6);
        p.drawPoint(QPointF(8, 11));
        break;
    case Icon::Pin:
        poly({{5, 2.5}, {11, 2.5}});
        poly({{6, 2.5}, {6, 7}, {4, 9.5}, {12, 9.5}, {10, 7}, {10, 2.5}});
        line(8, 9.5, 8, 14.5);
        break;
    case Icon::Eye: {
        QPainterPath lid(QPointF(1.5, 8));
        lid.quadTo(8, 1.5, 14.5, 8);
        lid.quadTo(8, 14.5, 1.5, 8);
        p.drawPath(lid);
        p.drawEllipse(QPointF(8, 8), 1.8, 1.8);
        break;
    }
    }
}

class Engine final : public QIconEngine
{
public:
    Engine(Icon type, const QColor &color) : m_type(type), m_color(color)
    {
        for (const auto &slot : palette())
            if (slot.color == &color) m_live = &color;
    }
    void paint(QPainter *p, const QRect &rect, QIcon::Mode mode, QIcon::State state) override
    {
        const auto color = mode == QIcon::Disabled ? kDisabled : state == QIcon::On ? kAccent : m_live ? *m_live : m_color;
        const double side = qMin(rect.width(), rect.height());
        p->save();
        p->translate(QRectF(rect).center() - QPointF(side, side) / 2);
        p->scale(side / 16, side / 16);
        p->setRenderHint(QPainter::Antialiasing);
        p->setPen(QPen(color, 1.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p->setBrush(Qt::NoBrush);
        draw(*p, m_type);
        p->restore();
    }
    QPixmap pixmap(const QSize &size, QIcon::Mode mode, QIcon::State state) override
    {
        QPixmap image(size);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        paint(&painter, image.rect(), mode, state);
        return image;
    }
    QIconEngine *clone() const override { return new Engine(*this); }
private:
    Icon m_type;
    QColor m_color;
    const QColor *m_live = nullptr;
};

// 样式表接管边框后，箭头与勾选标记仍由底层样式绘制，在此统一线条。
class Style final : public QProxyStyle
{
public:
    Style() : QProxyStyle("Fusion") {}
    void drawPrimitive(PrimitiveElement element, const QStyleOption *option, QPainter *p,
                       const QWidget *widget) const override
    {
        auto chevron = [&](int turns, const QRect &area) {
            const bool enabled = option->state & State_Enabled;
            const bool hover = enabled && option->state & State_MouseOver;
            p->save();
            p->setRenderHint(QPainter::Antialiasing);
            p->translate(QRectF(area).center());
            p->rotate(90 * turns);
            p->setPen(QPen(!enabled ? kDisabled : hover ? kText : kMuted, 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p->drawPolyline(QPolygonF{{-1.8, -3.6}, {1.8, 0}, {-1.8, 3.6}});
            p->restore();
        };
        switch (element) {
        case PE_IndicatorBranch:
            if (option->state & State_Children)
                chevron(option->state & State_Open ? 1 : 0, option->rect);
            return;
        case PE_IndicatorArrowRight: chevron(0, option->rect); return;
        case PE_IndicatorArrowDown: chevron(1, option->rect); return;
        case PE_IndicatorArrowLeft: chevron(2, option->rect); return;
        case PE_IndicatorArrowUp: chevron(3, option->rect); return;
        case PE_IndicatorRadioButton:
        case PE_IndicatorCheckBox: {
            const bool on = option->state & State_On;
            const bool enabled = option->state & State_Enabled;
            const auto edge = !enabled ? kLine : on || option->state & (State_MouseOver | State_HasFocus) ? kAccent : kOutline;
            const auto r = QRectF(option->rect).adjusted(.75, .75, -.75, -.75);
            p->save();
            p->setRenderHint(QPainter::Antialiasing);
            p->setPen(QPen(edge, 1.5));
            p->setBrush(kCanvas);
            if (element == PE_IndicatorRadioButton) {
                p->drawEllipse(r);
                p->setPen(Qt::NoPen);
                p->setBrush(enabled ? kAccent : kDisabled);
                if (on) p->drawEllipse(r.center(), r.width() * .24, r.width() * .24);
            } else {
                p->drawRoundedRect(r, 3, 3);
                p->setPen(QPen(enabled ? kAccent : kDisabled, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                if (on) p->drawPolyline(QPolygonF{{r.left() + r.width() * .25, r.top() + r.height() * .52},
                    {r.left() + r.width() * .44, r.top() + r.height() * .7}, {r.left() + r.width() * .76, r.top() + r.height() * .32}});
            }
            p->restore();
            return;
        }
        default:
            QProxyStyle::drawPrimitive(element, option, p, widget);
        }
    }
};
}

QIcon icon(Icon type, const QColor &color) { return QIcon(new Engine(type, color)); }

QIcon fileIcon(const QString &fileName)
{
    const auto suffix = QFileInfo(fileName).suffix().toLower();
    if (suffix == "xml") return icon(Icon::Xml, kBlue);
    if (suffix == "hefw") return icon(Icon::Project, kAccent);
    if (suffix == "dll" || suffix == "exe") return icon(Icon::Plugin, kViolet);
    if (QStringList{"png", "jpg", "jpeg", "gif", "webp", "bmp", "svg", "ico"}.contains(suffix)) return icon(Icon::Image, kGreen);
    if (QStringList{"ogg", "mp3", "wav", "flac", "mp4", "webm", "mkv", "avi"}.contains(suffix)) return icon(Icon::Media, kGreen);
    if (QStringList{"xnb", "zip", "bin", "dat", "pdf"}.contains(suffix)) return icon(Icon::Binary);
    return icon(Icon::Text);
}

QFont font(int pixels, QFont::Weight weight)
{
    QFont f;
    f.setFamilies({"Segoe UI", "Microsoft YaHei UI", "Noto Sans CJK SC", "sans-serif"});
    f.setPixelSize(pixels);
    f.setWeight(weight);
    return f;
}

QFont mono(int pixels)
{
    QFont f;
    f.setFamilies({"Consolas", "Microsoft YaHei UI", "monospace"});
    f.setStyleHint(QFont::Monospace);
    f.setPixelSize(pixels);
    return f;
}

QColor mix(const QColor &a, const QColor &b, double amount)
{
    auto part = [amount](int x, int y) { return qRound(x * amount + y * (1 - amount)); };
    return {part(a.red(), b.red()), part(a.green(), b.green()), part(a.blue(), b.blue())};
}

int bgr(const QColor &c) { return c.red() | c.green() << 8 | c.blue() << 16; }

QString css(QString sheet)
{
    QHash<QString, QColor> names;
    for (const auto &slot : palette()) names.insert(slot.name, *slot.color);
    static const QRegularExpression token("@([A-Za-z]+)");
    QString out;
    qsizetype last = 0;
    for (auto it = token.globalMatch(sheet); it.hasNext();) {
        const auto match = it.next();
        Q_ASSERT(names.contains(match.captured(1)));
        out += sheet.mid(last, match.capturedStart() - last) + names.value(match.captured(1)).name();
        last = match.capturedEnd();
    }
    return out + sheet.mid(last);
}

QString styleSheet()
{
    return css(R"(
        QWidget { color:@text; font:13px "Segoe UI", "Microsoft YaHei UI", "Noto Sans CJK SC", sans-serif; }
        QMainWindow, QDialog, QMessageBox { background:@panel; }
        QMainWindow::separator { background:@canvas; width:4px; height:4px; }
        QMainWindow::separator:hover { background:@accent; }
        QSplitter::handle { background:@line; }
        QSplitter::handle:hover { background:@accent; }
        QToolTip { background:@raised; color:@text; border:1px solid @outline; padding:6px 8px; }

        /* 滚动条 */
        QScrollBar { background:transparent; border:none; margin:0; }
        QScrollBar:vertical { width:12px; }
        QScrollBar:horizontal { height:12px; }
        QScrollBar::handle { background:@outline; margin:3px; border-radius:3px; }
        QScrollBar::handle:vertical { min-height:32px; }
        QScrollBar::handle:horizontal { min-width:32px; }
        QScrollBar::handle:hover { background:@muted; }
        QScrollBar::add-line, QScrollBar::sub-line { width:0; height:0; }
        QScrollBar::add-page, QScrollBar::sub-page { background:transparent; }
        QAbstractScrollArea::corner { background:transparent; border:none; }

        /* 工具栏 */
        QToolBar { background:@chrome; border:none; border-bottom:1px solid @canvas; spacing:2px; padding:5px 8px; }
        QToolBar::separator { width:1px; background:@outline; margin:6px 8px; }
        QLabel#brand { font-size:14px; font-weight:700; padding:0 14px 0 6px; }
        QToolButton { background:transparent; border:1px solid transparent; border-radius:5px; padding:4px; }
        QToolButton:hover { background:@hover; }
        QToolButton:pressed { background:@raised; }
        QToolButton:checked { background:@selection; color:@accentHover; }
        QToolButton:focus { border-color:@accent; }
        QToolButton:disabled { color:@disabled; }
        QToolButton::menu-indicator { image:none; }
        QToolBar QToolButton { padding:4px 8px; }
        QToolBar QLabel#zoomLevel { color:@muted; }

        /* 停靠面板 */
        QWidget#caption { background:@panel; border-bottom:1px solid @line; }
        QLabel#captionTitle { font-weight:600; }
        QDockWidget, QTabWidget::pane, QAbstractItemView, QStackedWidget { background:@panel; border:none; }
        QTabBar { background:transparent; border:none; }
        QTabBar::tab { color:@muted; background:transparent; padding:8px 12px 7px 12px; border:none;
            border-bottom:2px solid transparent; }
        QTabBar::tab:hover { color:@text; }
        QTabBar::tab:selected { color:@text; border-bottom-color:@accent; }
        QTabBar::tab:focus { color:@accentHover; }

        /* 列表、树和表格 */
        QAbstractItemView { outline:0; selection-background-color:@selection; selection-color:@text;
            alternate-background-color:@chrome; }
        QTreeView::item { height:26px; border:none; padding-left:4px; }
        QTableView::item { padding:0 8px; border:none; }
        QTreeView::item:hover:!selected, QTableView::item:hover:!selected { background:@raised; }
        QTreeView::item:selected, QTableView::item:selected { background:@selection; color:@text; }
        QTreeView::branch:selected { background:@selection; }
        QTreeView::branch:hover:!selected { background:@raised; }
        QHeaderView { background:@panel; border:none; }
        QHeaderView::section { background:@panel; color:@muted; font-size:12px; padding:5px 8px;
            border:none; border-bottom:1px solid @line; }
        QTableView QHeaderView::section { padding-left:11px; }

        /* 输入 */
        QLineEdit, QComboBox, QAbstractSpinBox { background:@canvas; border:1px solid @outline; border-radius:5px;
            padding:4px 8px; min-height:18px; selection-background-color:@accent; selection-color:@canvas; }
        QLineEdit:hover, QComboBox:hover, QAbstractSpinBox:hover { border-color:@muted; }
        QLineEdit:focus, QComboBox:focus, QAbstractSpinBox:focus { border-color:@accent; }
        QAbstractItemView QLineEdit { border-radius:0; padding:0 6px; }
        QComboBox::drop-down { border:none; width:24px; }
        QComboBox::down-arrow { image:url(:/hefw/chevron-down.png); width:12px; height:12px; }
        QComboBox QAbstractItemView { background:@raised; border:1px solid @outline; padding:4px; }
        QComboBox { selection-background-color:@selection; selection-color:@text; }
        QPlainTextEdit, QTextBrowser { background:@canvas; border:none; padding:8px;
            selection-background-color:@accent; selection-color:@canvas; }
        QDialog QPlainTextEdit, QDialog QTextBrowser, QDialog QTreeView { border:1px solid @line; border-radius:5px; }
        QPlainTextEdit { font:13px "Consolas", "Microsoft YaHei UI", monospace; }
        QSlider::groove:horizontal { height:4px; background:@outline; border-radius:2px; }
        QSlider::sub-page:horizontal { background:@accent; border-radius:2px; }
        QSlider::handle:horizontal { width:12px; height:12px; margin:-4px 0; border-radius:6px; background:@text; }
        QProgressBar { background:@canvas; border:none; border-radius:3px; max-height:6px; }
        QProgressBar::chunk { background:@accent; border-radius:3px; }

        /* 按钮 */
        QPushButton, QToolButton[boxed="true"] { background:@raised; border:1px solid @outline; border-radius:5px; }
        QPushButton { padding:6px 16px; min-height:18px; }
        QToolButton[boxed="true"] { padding:3px 8px; }
        QPushButton:hover, QToolButton[boxed="true"]:hover { background:@hover; border-color:@muted; }
        QPushButton:pressed, QToolButton[boxed="true"]:pressed { background:@chrome; }
        QPushButton:default, QPushButton:focus, QToolButton[boxed="true"]:focus { border-color:@accent; }
        QPushButton:disabled, QToolButton[boxed="true"]:disabled { background:@chrome; color:@disabled; border-color:@line; }
        QPushButton[primary="true"]:enabled { background:@accent; border-color:@accent; color:@canvas; font-weight:600; }
        QPushButton[primary="true"]:enabled:hover { background:@accentHover; border-color:@accentHover; }
        QPushButton[primary="true"]:enabled:focus { border-color:@text; }

        /* 菜单 */
        QMenu { background:@raised; border:1px solid @outline; padding:5px; }
        QMenu::item { padding:6px 28px 6px 12px; border-radius:4px; }
        QMenu::item:selected { background:@selection; }
        QMenu::item:disabled { color:@disabled; background:transparent; }
        QMenu::icon { padding-left:8px; }
        QMenu::separator { height:1px; background:@outline; margin:5px 8px; }

        /* 状态栏 */
        QStatusBar { background:@chrome; border-top:1px solid @canvas; }
        QStatusBar::item { border:none; }
        QStatusBar QLabel { color:@muted; font-size:12px; padding:4px 8px; }
        QStatusBar QLabel#environment { color:@accent; }

        /* 辅助文字 */
        QLabel[role="muted"] { color:@muted; }
        QLabel[role="heading"] { font-size:16px; font-weight:600; }
        QLabel[role="time"] { color:@accent; font-weight:600; }

        /* 启动页 */
        QWidget#startPage { background:transparent; }
        #startPage QLabel#startTitle { font-size:26px; font-weight:600; }
        #startPage QLabel#startSub { color:@muted; }
        #startPage QLabel#startSection { color:@muted; font-size:12px; font-weight:600; }
        #startPage QLabel#keyHint { color:@muted; font:12px "Consolas", monospace; }
        #startPage QLabel#recentPath { color:@muted; font-size:12px; }
        #startPage QPushButton { background:transparent; border:1px solid transparent; border-radius:6px;
            padding:8px 12px; text-align:left; font-size:14px; }
        #startPage QPushButton:hover { background:@raised; }
        #startPage QPushButton:focus { border-color:@accent; }
    )");
}

static void applyPalette()
{
    QPalette p;
    p.setColor(QPalette::Window, kPanel);
    p.setColor(QPalette::Base, kPanel);
    p.setColor(QPalette::AlternateBase, kChrome);
    p.setColor(QPalette::Button, kRaised);
    p.setColor(QPalette::ToolTipBase, kRaised);
    p.setColor(QPalette::Mid, kLine);
    p.setColor(QPalette::Dark, kCanvas);
    p.setColor(QPalette::Highlight, kSelection);
    p.setColor(QPalette::HighlightedText, kText);
    p.setColor(QPalette::Accent, kAccent);
    p.setColor(QPalette::Link, kBlue);
    p.setColor(QPalette::PlaceholderText, kMuted);
    for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText, QPalette::ToolTipText})
        p.setColor(role, kText);
    for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText})
        p.setColor(QPalette::Disabled, role, kDisabled);
    QApplication::setPalette(p);
}

void install()
{
    static bool done = false;
    if (done) return;
    done = true;
    palette();
    QApplication::setStyle(new Style);
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    // 让系统标题栏和原生对话框跟随暗色。
    QGuiApplication::styleHints()->setColorScheme(Qt::ColorScheme::Dark);
#endif
    applyPalette();
}

Notifier *notifier()
{
    static Notifier only;
    return &only;
}

void style(QWidget *widget, const QString &sheet)
{
    widget->setProperty("themeSheet", sheet);
    widget->setStyleSheet(css(sheet));
}

Colors colors()
{
    Colors out;
    for (const auto &slot : palette()) out.insert(slot.name, *slot.color);
    return out;
}

void apply(const Colors &next)
{
    install();
    const auto before = colors();
    for (const auto &slot : palette()) {
        const auto color = next.value(slot.name);
        *slot.color = color.isValid() ? color : slot.initial;
    }
    if (before == colors()) return;
    applyPalette();
    // 列表条目保存的是颜色副本，按旧颜色找到对应的新颜色。
    auto renew = [&](const QBrush &old) {
        for (const auto &slot : palette())
            if (old.style() != Qt::NoBrush && old.color() == before.value(slot.name)) return QBrush(*slot.color);
        return old;
    };
    for (auto *widget : QApplication::allWidgets()) {
        if (const auto sheet = widget->property("themeSheet").toString(); !sheet.isEmpty()) widget->setStyleSheet(css(sheet));
        if (auto *tree = qobject_cast<QTreeWidget *>(widget)) {
            const QSignalBlocker quiet(tree);
            for (QTreeWidgetItemIterator it(tree); *it; ++it)
                for (int i = 0; i < tree->columnCount(); ++i)
                    if ((*it)->data(i, Qt::ForegroundRole).isValid()) (*it)->setForeground(i, renew((*it)->foreground(i)));
        } else if (auto *table = qobject_cast<QTableWidget *>(widget)) {
            const QSignalBlocker quiet(table);
            for (int row = 0; row < table->rowCount(); ++row)
                for (int i = 0; i < table->columnCount(); ++i)
                    if (auto *item = table->item(row, i); item && item->data(Qt::ForegroundRole).isValid())
                        item->setForeground(renew(item->foreground()));
        }
    }
    emit notifier()->changed();
}

double contrast(const QColor &a, const QColor &b)
{
    const double x = luminance(a), y = luminance(b);
    return (qMax(x, y) + .05) / (qMin(x, y) + .05);
}

Colors fromGame(const QByteArray &xml, QString *error, int *adjusted)
{
    QMap<QString, QColor> source;
    QXmlStreamReader reader(xml);
    static const QRegularExpression rgb(R"(^\s*(\d{1,3})\s*,\s*(\d{1,3})\s*,\s*(\d{1,3}))");
    if (!reader.readNextStartElement() || reader.name() != u"CustomTheme") {
        if (error) *error = QCoreApplication::translate("Theme", "此文件不是 Hacknet 主题（根元素应为 CustomTheme）。");
        return {};
    }
    while (reader.readNextStartElement()) {
        const auto tag = reader.name().toString();
        const auto text = reader.readElementText(QXmlStreamReader::SkipChildElements);
        const auto match = rgb.match(text);
        const auto part = [&](int i) { return match.captured(i).toInt(); };
        if (match.hasMatch() && qMax(part(1), qMax(part(2), part(3))) <= 255) source[tag] = QColor(part(1), part(2), part(3));
    }
    auto pick = [&](std::initializer_list<const char *> tags) {
        for (const char *tag : tags)
            if (source.contains(tag)) return source.value(tag);
        return QColor();
    };
    const auto highlight = pick({"defaultHighlightColor", "moduleColorSolidDefault", "moduleColorSolid"});
    if (reader.hasError() || !highlight.isValid()) {
        if (error) *error = reader.hasError() ? QCoreApplication::translate("Theme", "主题 XML 无效，第 %1 行 · %2").arg(reader.lineNumber()).arg(reader.errorString())
                                              : QCoreApplication::translate("Theme", "主题没有可用的强调色 defaultHighlightColor。");
        return {};
    }
    int count = 0;
    // 只提高亮度，色相不变。
    auto legible = [&](QColor color, const QColor &back, double wanted) {
        if (contrast(color, back) >= wanted) return color;
        ++count;
        const float h = qMax(0.f, color.hslHueF()), s = color.hslSaturationF();
        for (float l = color.lightnessF(); l < 1 && contrast(color, back) < wanted; l += .01f)
            color = QColor::fromHslF(h, s, qMin(1.f, l));
        return contrast(color, back) < wanted ? QColor(Qt::white) : color;
    };
    Colors out;
    const auto tint = pick({"backgroundColor", "darkBackgroundColor", "moduleColorBacking", "defaultTopBarColor"});
    const auto hue = tint.isValid() && tint.hslSaturationF() > .02f ? tint : highlight;
    for (const auto &slot : palette()) {
        static const QStringList surfaces{"canvas", "panel", "chrome", "raised", "hover", "line", "outline"};
        if (surfaces.contains(slot.name))
            out[slot.name] = QColor::fromHslF(qMax(0.f, hue.hslHueF()), qBound(.06f, hue.hslSaturationF() * .55f, .34f), slot.initial.lightnessF()).toRgb();
    }
    const auto raised = out.value("raised"), panel = out.value("panel");
    const auto text = pick({"terminalTextColor", "topBarTextColor"});
    out["text"] = text.isValid() ? legible(mix(text, Qt::white, .55), raised, 7) : QColor(0xdd, 0xe1, 0xe7);
    const auto subtle = pick({"subtleTextColor"});
    out["muted"] = legible(subtle.isValid() ? mix(subtle, out["text"], .7) : mix(out["text"], raised, .62), raised, 4.6);
    out["disabled"] = mix(out["muted"], panel, .62);
    out["accent"] = legible(highlight, raised, 4.6);
    out["accentHover"] = mix(out["accent"], Qt::white, .8);
    out["selection"] = mix(out["accent"], panel, .2);
    out["noticeBack"] = mix(out["accent"], panel, .15);
    // 统一为 8 位颜色，与保存后读回的值一致。
    for (auto &color : out) color = QColor(color.name());
    if (adjusted) *adjusted = count;
    return out;
}

}
