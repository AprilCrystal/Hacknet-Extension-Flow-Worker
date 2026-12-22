#pragma once
#include "terminal/Pty.h"
#include "terminal/Screen.h"
#include <QAbstractScrollArea>
#include <QBasicTimer>
#include <QTimer>

class QComboBox;
class QLabel;
class QSettings;
class QToolButton;

namespace hefw {
// 终端画面与输入。不知道进程如何启动，只收发字节。
class TerminalView final : public QAbstractScrollArea
{
    Q_OBJECT
public:
    explicit TerminalView(QWidget *parent = nullptr);
    void receive(const QByteArray &bytes);
    void restart();
    void clear();
    void copy();
    void paste();
    void selectAll();
    // 直接写入一行提示，不经过进程。
    void notice(const QString &text);
    const Screen &screen() const { return m_screen; }
    QString selectedText() const;
    QSize cells() const { return m_screen.size(); }

signals:
    void typed(const QByteArray &bytes);
    void resized(QSize cells);
    void titleChanged(const QString &title);

protected:
    bool event(QEvent *event) override;
    bool focusNextPrevChild(bool) override { return false; }
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void scrollContentsBy(int dx, int dy) override;
    void keyPressEvent(QKeyEvent *event) override;
    void inputMethodEvent(QInputMethodEvent *event) override;
    QVariant inputMethodQuery(Qt::InputMethodQuery query) const override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void focusInEvent(QFocusEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;

private:
    // 行号从首次输出算起，历史被丢弃后仍指向同一行。
    struct Spot
    {
        qint64 line = 0;
        int column = 0;
        auto operator<=>(const Spot &) const = default;
    };
    void measure();
    void fit();
    void refresh(bool follow);
    void send(const QByteArray &bytes);
    Spot spotAt(QPointF pos) const;
    QRect cursorRect() const;
    QColor color(quint32 value, bool back) const;
    Screen m_screen;
    QTimer m_repaint;
    int m_cellWidth = 8, m_cellHeight = 16, m_ascent = 12;
    Spot m_from, m_to;
    bool m_selecting = false;
    int m_wheel = 0;
    QString m_preedit;
};

// 底部的终端页。首次显示时在项目目录启动 shell。
class TerminalPanel final : public QWidget
{
    Q_OBJECT
public:
    TerminalPanel(QSettings &settings, QWidget *parent = nullptr);
    void setFolder(const QString &folder);
    void begin();
    bool busy() const { return m_pty && m_pty->busy(); }
    bool running() const { return m_pty != nullptr; }
    void stop();
    TerminalView *view() const { return m_view; }
    // 名称与启动命令。
    static QList<QPair<QString, QStringList>> shells();

protected:
    void showEvent(QShowEvent *event) override;

private:
    void start();
    void update();
    QSettings &m_settings;
    std::unique_ptr<Pty> m_pty;
    TerminalView *m_view;
    QComboBox *m_shell;
    QLabel *m_where;
    QToolButton *m_restart, *m_stop;
    QString m_folder, m_started;
    // 用户输入过内容后，切换项目不再自动重启。
    bool m_used = false;
};
}
