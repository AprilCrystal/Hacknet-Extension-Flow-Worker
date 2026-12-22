#pragma once
#include <QColor>
#include <QFont>
#include <QIcon>
#include <QMap>
#include <QObject>
#include <QString>

class QPainter;
class QWidget;

// 界面颜色、字体和图标的唯一来源。新增界面请引用这里的名称，不要写死色值。
// 颜色可在运行时更换，不要保存副本。需要缓存时监听 notifier()->changed。
namespace hefw::theme {

// 表面由深到浅。编辑区最深，面板、工具条、浮层依次抬高。
inline QColor kCanvas{0x15, 0x17, 0x1b};
inline QColor kPanel{0x1b, 0x1e, 0x23};
inline QColor kChrome{0x22, 0x25, 0x2b};
inline QColor kRaised{0x2a, 0x2e, 0x35};
inline QColor kHover{0x31, 0x36, 0x3f};
inline QColor kLine{0x2e, 0x32, 0x3a};
inline QColor kOutline{0x42, 0x48, 0x53};

inline QColor kText{0xdd, 0xe1, 0xe7};
inline QColor kMuted{0x9d, 0xa5, 0xb1};
inline QColor kDisabled{0x6d, 0x74, 0x80};

inline QColor kAccent{0xf0, 0xa8, 0x55};
inline QColor kAccentHover{0xf8, 0xba, 0x73};
inline QColor kSelection{0x43, 0x37, 0x29};

// 语义色。画布、结构树、诊断和源码共用同一组。
inline QColor kBlue{0x82, 0xb8, 0xe8};
inline QColor kViolet{0xba, 0xa0, 0xee};
inline QColor kGreen{0x83, 0xcb, 0xa6};
inline QColor kRed{0xf4, 0x86, 0x7e};
inline QColor kNoticeBack{0x3a, 0x30, 0x22};
inline QColor kRemoved{0x46, 0x2d, 0x30};
inline QColor kAdded{0x25, 0x3f, 0x34};

enum class Icon {
    Flow, Folder, Float, Close, Layout, Reset, ZoomIn, ZoomOut, Fit, Split, Import, New, Save,
    Xml, Text, Image, Media, Binary, Plugin, Project, Dot, Warning, Error, Pin, Eye
};

// 矢量绘制，任意显示缩放下保持清晰。
// 传入上面的颜色变量时，图标随外观更新。
QIcon icon(Icon type, const QColor &color = kMuted);
QIcon fileIcon(const QString &fileName);

QFont font(int pixels, QFont::Weight weight = QFont::Normal);
QFont mono(int pixels);
// amount 为 1 时等于 a，为 0 时等于 b。
QColor mix(const QColor &a, const QColor &b, double amount);
// 源码控件的颜色按 BGR 排列。
int bgr(const QColor &color);
// 把 @名称 替换为上面的颜色。
QString css(QString sheet);
QString styleSheet();
// 设置应用级样式与调色板，可重复调用。
void install();

using Colors = QMap<QString, QColor>;
class Notifier final : public QObject
{
    Q_OBJECT
signals:
    void changed();
};
Notifier *notifier();
// 控件专用样式表，外观改变后自动重新套用。
void style(QWidget *widget, const QString &sheet);
// 更换外观。缺少的颜色取默认值，传空恢复默认。
void apply(const Colors &colors);
Colors colors();
// WCAG 对比度，范围 1 到 21。
double contrast(const QColor &a, const QColor &b);
// 由 Hacknet 主题 XML 推导外观。底色保持暗色，文字和强调色保证可读。
// adjusted 返回因对比度不足而调整的颜色数量。
Colors fromGame(const QByteArray &xml, QString *error, int *adjusted = nullptr);

}
