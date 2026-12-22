#pragma once
#include "Simulation.h"
#include <QColor>
#include <QDateTime>
#include <QTextBrowser>

namespace hefw {
// 游戏当前主题的主要颜色，自定义主题从其 XML 读取。
struct GameLook
{
    QColor highlight{0, 139, 199}, solid{50, 59, 90}, outline{68, 68, 68}, text{213, 245, 255}, self{95, 220, 83}, back{8, 8, 8}, panel{12, 12, 12}, muted{120, 120, 120};
    QString wallpaper;
    static GameLook of(const Simulation &sim);
    QString sheet() const;
};
// "r,g,b" 格式的颜色，写法不完整时返回 fallback。
QColor gameColor(const QString &text, const QColor &fallback);
// 替换正文中的 #PLAYERNAME# 等占位。
QString gameText(QString text);

// 频道内容。消息从底部向上排列，附件和来源可以点击。
class ChatView final : public QTextBrowser
{
public:
    explicit ChatView(QWidget *parent = nullptr);
    void display(const Simulation &sim, const QString &id, const GameLook &look, const QDateTime &began);

protected:
    void resizeEvent(QResizeEvent *event) override;

private:
    void align();
};
}
