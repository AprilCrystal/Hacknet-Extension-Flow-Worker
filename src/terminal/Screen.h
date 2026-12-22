#pragma once
#include <QList>
#include <QPoint>
#include <QSize>
#include <QString>
#include <QStringDecoder>

namespace hefw {
// 终端屏幕模型：解析 VT 控制序列并保存字符格，不涉及界面和进程。
class Screen
{
public:
    enum Flag : quint8 { Bold = 1, Dim = 2, Italic = 4, Underline = 8, Inverse = 16, Strike = 32, Hidden = 64 };
    // 颜色：0 为默认，kIndexed 加 0-255 为调色板，kRgb 加 0xRRGGBB 为直接指定。
    static constexpr quint32 kIndexed = 0x01000000, kRgb = 0x02000000;
    struct Style
    {
        quint32 fore = 0, back = 0;
        quint8 flags = 0;
        bool operator==(const Style &) const = default;
    };
    struct Cell
    {
        char32_t code = U' ';
        // 叠加在字符上的组合符号。
        char32_t mark = 0;
        // 宽字符占两格，后一格宽度为 0。
        quint8 width = 1;
        Style style;
    };
    struct Line
    {
        QList<Cell> cells;
        // 因超出宽度而折到下一行，复制时不加换行。
        bool wrapped = false;
        QString text(int from = 0, int to = -1) const;
    };

    explicit Screen(QSize size = {80, 24});
    void feed(const QByteArray &bytes);
    void resize(QSize size);
    void reset();
    // 清除内容和历史，保留光标所在行。
    void clearHistory();

    QSize size() const { return m_size; }
    // 历史与当前屏幕的总行数。
    int lines() const { return int(m_history.size() + m_lines.size()); }
    int history() const { return int(m_history.size()); }
    const Line &line(int index) const;
    // 历史达到上限后被丢弃的行数，用于换算固定的行号。
    qint64 dropped() const { return m_dropped; }
    // 列与屏幕内的行。
    QPoint cursor() const { return {qMin(m_x, m_size.width() - 1), m_y}; }
    bool cursorVisible() const { return m_cursorVisible; }
    bool alternate() const { return m_alternate; }
    bool applicationKeys() const { return m_applicationKeys; }
    bool bracketedPaste() const { return m_bracketed; }
    const QString &title() const { return m_title; }
    // 需要回复给程序的内容，读取后清空。
    QByteArray takeReply() { return std::exchange(m_reply, {}); }

    static int width(char32_t code);

private:
    enum class State { Ground, Escape, Charset, Control, Text, TextEnd, Ignore, IgnoreEnd, Hash };
    void put(char32_t code);
    void control(char32_t code);
    void escape(char32_t code);
    void sequence(char32_t final);
    void colors(const QList<QList<int>> &params);
    void mode(int number, bool on);
    void lineFeed();
    void scroll(int count);
    void insertLines(int count);
    void deleteLines(int count);
    void erase(int row, int from, int to);
    void moveTo(int x, int y);
    void switchScreen(bool alternate);
    Line &row(int y);
    Cell blank() const;

    static constexpr int kHistory = 5000;
    QSize m_size;
    QList<Line> m_history, m_lines, m_other;
    qint64 m_dropped = 0;
    int m_x = 0, m_y = 0, m_top = 0, m_bottom = 0;
    Style m_style;
    struct Saved { int x = 0, y = 0; Style style; bool drawing = false, origin = false; } m_saved, m_savedMain;
    bool m_cursorVisible = true, m_alternate = false, m_applicationKeys = false, m_bracketed = false;
    bool m_wrap = true, m_insert = false, m_origin = false, m_drawing = false;
    char32_t m_last = 0;
    State m_state = State::Ground;
    QString m_params, m_text;
    QChar m_charset;
    QString m_title;
    QByteArray m_reply;
    QStringDecoder m_decoder{QStringDecoder::Utf8};
};
}
