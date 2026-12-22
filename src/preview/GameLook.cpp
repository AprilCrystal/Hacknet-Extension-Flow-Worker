#include "GameLook.h"
#include <QRegularExpression>
#include <QScrollBar>
#include <QTextDocument>
#include <QTextFrame>
#include <QUrl>

namespace hefw {
QColor gameColor(const QString &text, const QColor &fallback)
{
    static const QRegularExpression gap("[,\\s/]+");
    const auto parts = text.split(gap, Qt::SkipEmptyParts);
    if (parts.size() < 3) return fallback;
    int v[3];
    for (int i = 0; i < 3; ++i) {
        bool ok;
        v[i] = qBound(0, int(parts.at(i).toDouble(&ok)), 255);
        if (!ok) return fallback;
    }
    return {v[0], v[1], v[2]};
}

QString gameText(QString text)
{
    static const QList<QPair<QString, QString>> names{{"#PLAYERNAME#", "Player"}, {"#PLAYER_IP#", "127.0.0.1"}, {"#PLAYER_ACCOUNT_PASSWORD#", "password"}};
    for (const auto &[key, value] : names) text.replace(key, value);
    return text;
}

GameLook GameLook::of(const Simulation &sim)
{
    GameLook out;
    auto set = [&](QColor highlight, QColor solid, QColor text = {213, 245, 255}) { out.highlight = highlight; out.solid = solid; out.text = text; };
    const auto name = sim.theme.trimmed().toLower();
    if (name == "hacknetteal") set({59, 134, 134}, {59, 134, 134});
    else if (name == "hacknetyellow") set({186, 98, 9}, {186, 170, 67});
    else if (name == "hackergreen") set({135, 222, 109}, {60, 160, 30}, {95, 255, 70});
    else if (name == "hacknetwhite") set({185, 219, 255}, {150, 152, 150}, {255, 255, 255});
    else if (name == "hacknetpurple") set({35, 158, 121}, {154, 119, 189});
    else if (name == "hacknetmint") set({35, 158, 121}, {150, 150, 150});
    else if (sim.index.disk) {
        const auto file = sim.index.files.constFind(sim.index.disk->names.value(QString(name).replace('\\', '/')));
        if (file != sim.index.files.cend())
            for (const auto &e : file->elements) {
                if (e.tag == "defaultHighlightColor") out.highlight = gameColor(e.text, out.highlight);
                else if (e.tag == "moduleColorSolidDefault" || e.tag == "moduleColorSolid") out.solid = gameColor(e.text, out.solid);
                else if (e.tag == "outlineColor") out.outline = gameColor(e.text, out.outline);
                else if (e.tag == "terminalTextColor") out.text = gameColor(e.text, out.text);
                else if (e.tag == "thisComputerNode") out.self = gameColor(e.text, out.self);
                else if (e.tag == "subtleTextColor") out.muted = gameColor(e.text, out.muted).lighter(130);
                else if (e.tag == "backgroundImagePath") out.wallpaper = sim.index.disk->names.value(QString(e.text.trimmed().toLower()).replace('\\', '/'));
            }
    }
    return out;
}

QString GameLook::sheet() const
{
    const auto wash = QString("rgba(%1,%2,%3,70)").arg(solid.red()).arg(solid.green()).arg(solid.blue());
    return QString("#gameScreen,#gameScreen QScrollArea,#gameCards{background:%1}"
                   "#gameScreen QLabel{color:%2;background:transparent}#gameScreen QLabel[quiet=\"true\"]{color:%6}"
                   "#gameScreen #gameNodeName{font-size:20px;font-weight:600}#gameScreen #gameMission{font-size:17px;font-weight:600}"
                   "#gameScreen QListWidget{background:transparent;color:%2;border:none}#gameScreen QListWidget::item{padding:5px 6px}"
                   "#gameScreen QListWidget::item:selected{background:%3;color:#ffffff}"
                   "#gameScreen QTextBrowser{background:%1;color:%2;border:none}"
                   "#gameCard{background:%3;border:1px solid %4;border-left:4px solid %5;border-radius:0}"
                   "#gameScreen QToolButton{background:%3;color:#f0f4f8;border:1px solid %4;border-left:5px solid %5;border-radius:0;padding:5px 12px}"
                   "#gameScreen QToolButton:hover{border-color:%5}#gameScreen QToolButton:disabled{color:%6;border-left-color:%4}"
                   "#gameScreen QToolButton:checked{background:%5;color:#ffffff}"
                   "#gameScreen QToolButton:focus{border-color:#ffffff}")
        .arg(back.name(), text.name(), wash, outline.name(), highlight.name(), muted.name());
}

ChatView::ChatView(QWidget *parent) : QTextBrowser(parent)
{
    setOpenLinks(false);
    setFrameShape(QFrame::NoFrame);
    setObjectName("gameChat");
}

void ChatView::display(const Simulation &sim, const QString &id, const GameLook &look, const QDateTime &began)
{
    const bool end = verticalScrollBar()->value() >= verticalScrollBar()->maximum() - 4;
    const auto *irc = sim.daemon(id, "IRCDaemon");
    const auto *host = irc ? irc : sim.daemon(id, "DHSDaemon");
    QMap<QString, QColor> users{{"Channel", {240, 234, 81}}, {Simulation::player(), look.highlight.lighter(140)}};
    if (host)
        for (const auto &e : sim.index.files.value(sim.index.computers.value(id)).elements)
            if (e.parent == host->ordinal && (e.tag == "user" || e.tag == "agent"))
                users.insert(e.attributes.value("name"), gameColor(e.attributes.value("color"), {144, 238, 144}));
    QString html = "<table cellspacing='0' cellpadding='3' width='100%'>";
    for (const auto &m : sim.lines.value(id)) {
        auto text = gameText(m.text);
        const auto user = users.value(m.author, {144, 238, 144});
        const auto mixed = QColor(int(255 * .78 + user.red() * .22), int(255 * .78 + user.green() * .22), int(255 * .78 + user.blue() * .22));
        QString body, row = "<tr>";
        if (text.trimmed().startsWith("!ATTACHMENT:")) {
            const auto parts = text.trimmed().mid(12).split("#%#");
            const auto kind = parts.value(0).toLower();
            const auto chip = [&](const QString &label, const QString &href) {
                return QString("<a href='%1' style='color:%2;text-decoration:none'><b>[+]</b> %3</a>").arg(href.toHtmlEscaped(), look.highlight.lighter(150).name(), label.toHtmlEscaped());
            };
            if (kind == "note") body = QString("<b style='color:%1'>%2</b><br>").arg(look.highlight.lighter(150).name(), parts.value(1).toHtmlEscaped()) + parts.value(2).toHtmlEscaped().replace("\n", "<br>");
            else {
                body = chip(parts.value(1), "node:" + QString::fromLatin1(QUrl::toPercentEncoding(parts.value(2))));
                if (kind == "account") body += QString(" &nbsp; %1 / %2").arg(parts.value(3).toHtmlEscaped(), parts.value(4).toHtmlEscaped());
            }
        } else {
            if (text.trimmed().startsWith("!ANNOUNCEMENT!")) {
                text = text.trimmed().mid(14);
                row = "<tr bgcolor='#5a1212'>";
            }
            body = text.toHtmlEscaped().replace("\n", "<br>");
        }
        const auto time = began.addMSecs(qint64(m.time * 1000)).toString("HH:mm");
        html += row + QString("<td width='52'><a href='src:%1%7C%2' style='color:%3;text-decoration:none'>[%4]</a></td>")
                          .arg(QString::fromLatin1(QUrl::toPercentEncoding(m.ref.path, "/"))).arg(m.ref.id).arg(look.muted.name(), time) +
                QString("<td width='110' align='right' style='color:%1'>&lt;%2&gt;</td><td style='color:%3'>%4</td></tr>")
                    .arg(user.name(), gameText(m.author).toHtmlEscaped(), mixed.name(), body);
    }
    setHtml(html + "</table>");
    align();
    // 停留在底部时跟随新消息，向上翻阅时保持位置。
    if (end) verticalScrollBar()->setValue(verticalScrollBar()->maximum());
}

void ChatView::resizeEvent(QResizeEvent *event)
{
    QTextBrowser::resizeEvent(event);
    align();
}

void ChatView::align()
{
    auto *frame = document()->rootFrame();
    auto format = frame->frameFormat();
    format.setTopMargin(4);
    frame->setFrameFormat(format);
    if (const auto gap = viewport()->height() - document()->size().height(); gap > 4) {
        format.setTopMargin(gap);
        frame->setFrameFormat(format);
    }
}
}
