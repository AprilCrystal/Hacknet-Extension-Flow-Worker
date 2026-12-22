#include "Screen.h"
#include <algorithm>
#include <iterator>

namespace hefw {
namespace {
struct Range { char32_t from, to; };
// 东亚宽字符与默认以图形显示的表情。
constexpr Range kWide[]{
    {0x1100, 0x115f}, {0x231a, 0x231b}, {0x2329, 0x232a}, {0x23e9, 0x23ec}, {0x23f0, 0x23f0}, {0x23f3, 0x23f3},
    {0x25fd, 0x25fe}, {0x2614, 0x2615}, {0x2648, 0x2653}, {0x267f, 0x267f}, {0x2693, 0x2693}, {0x26a1, 0x26a1},
    {0x26aa, 0x26ab}, {0x26bd, 0x26be}, {0x26c4, 0x26c5}, {0x26ce, 0x26ce}, {0x26d4, 0x26d4}, {0x26ea, 0x26ea},
    {0x26f2, 0x26f3}, {0x26f5, 0x26f5}, {0x26fa, 0x26fa}, {0x26fd, 0x26fd}, {0x2705, 0x2705}, {0x270a, 0x270b},
    {0x2728, 0x2728}, {0x274c, 0x274c}, {0x274e, 0x274e}, {0x2753, 0x2755}, {0x2757, 0x2757}, {0x2795, 0x2797},
    {0x27b0, 0x27b0}, {0x27bf, 0x27bf}, {0x2b1b, 0x2b1c}, {0x2b50, 0x2b50}, {0x2b55, 0x2b55}, {0x2e80, 0x303e},
    {0x3041, 0x33ff}, {0x3400, 0x4dbf}, {0x4e00, 0xa4cf}, {0xa960, 0xa97f}, {0xac00, 0xd7a3}, {0xf900, 0xfaff},
    {0xfe10, 0xfe19}, {0xfe30, 0xfe6f}, {0xff00, 0xff60}, {0xffe0, 0xffe6}, {0x16fe0, 0x18cff}, {0x1b000, 0x1b2ff},
    {0x1f004, 0x1f004}, {0x1f0cf, 0x1f0cf}, {0x1f18e, 0x1f18e}, {0x1f191, 0x1f19a}, {0x1f200, 0x1f320},
    {0x1f32d, 0x1f335}, {0x1f337, 0x1f37c}, {0x1f37e, 0x1f393}, {0x1f3a0, 0x1f3ca}, {0x1f3cf, 0x1f3d3},
    {0x1f3e0, 0x1f3f0}, {0x1f3f4, 0x1f3f4}, {0x1f3f8, 0x1f43e}, {0x1f440, 0x1f440}, {0x1f442, 0x1f4fc},
    {0x1f4ff, 0x1f53d}, {0x1f54b, 0x1f54e}, {0x1f550, 0x1f567}, {0x1f57a, 0x1f57a}, {0x1f595, 0x1f596},
    {0x1f5a4, 0x1f5a4}, {0x1f5fb, 0x1f64f}, {0x1f680, 0x1f6c5}, {0x1f6cc, 0x1f6cc}, {0x1f6d0, 0x1f6d2},
    {0x1f6d5, 0x1f6d7}, {0x1f6dc, 0x1f6df}, {0x1f6eb, 0x1f6ec}, {0x1f6f4, 0x1f6fc}, {0x1f7e0, 0x1f7eb},
    {0x1f90c, 0x1f93a}, {0x1f93c, 0x1f945}, {0x1f947, 0x1f9ff}, {0x1fa70, 0x1faff}, {0x20000, 0x3fffd}};

// DEC 线条字符集，从 ` 到 ~。
constexpr char32_t kDrawing[] = U"◆▒␉␌␍␊°±␤␋┘┐┌└┼⎺⎻─⎼⎽├┤┴┬│≤≥π≠£·";
}

int Screen::width(char32_t code)
{
    if (code < 0x300) return 1;
    const auto *found = std::upper_bound(std::begin(kWide), std::end(kWide), code,
                                         [](char32_t value, const Range &range) { return value < range.from; });
    if (found != std::begin(kWide) && code <= std::prev(found)->to) return 2;
    if (code == 0x200b || code == 0x200c || code == 0x200d || code == 0x2060 || code == 0xfeff) return 0;
    const auto category = QChar::category(code);
    return category == QChar::Mark_NonSpacing || category == QChar::Mark_Enclosing ? 0 : 1;
}

QString Screen::Line::text(int from, int to) const
{
    QString result;
    const int end = to < 0 ? int(cells.size()) : qMin(to, int(cells.size()));
    for (int i = qMax(0, from); i < end; ++i) {
        const auto &cell = cells.at(i);
        if (!cell.width) continue;
        result += QString::fromUcs4(&cell.code, 1);
        if (cell.mark) result += QString::fromUcs4(&cell.mark, 1);
    }
    return result;
}

Screen::Screen(QSize size) : m_size(size.expandedTo({2, 1}))
{
    m_lines.resize(m_size.height());
    m_bottom = m_size.height() - 1;
}

void Screen::reset()
{
    const auto size = m_size;
    auto history = std::move(m_history);
    const auto dropped = m_dropped;
    *this = Screen(size);
    m_history = std::move(history);
    m_dropped = dropped;
}

void Screen::clearHistory()
{
    m_dropped += m_history.size();
    m_history.clear();
    if (m_alternate) return;
    const auto current = row(m_y);
    m_dropped += m_y;
    m_lines.clear();
    m_lines.resize(m_size.height());
    m_lines.first() = current;
    m_y = 0;
}

const Screen::Line &Screen::line(int index) const
{
    return index < m_history.size() ? m_history.at(index) : m_lines.at(index - m_history.size());
}

Screen::Line &Screen::row(int y) { return m_lines[y]; }

Screen::Cell Screen::blank() const
{
    Cell cell;
    cell.style.back = m_style.back;
    return cell;
}

void Screen::resize(QSize size)
{
    size = size.expandedTo({2, 1});
    if (size == m_size) return;
    // 不重新折行。变矮时先去掉光标下方的空行，再把顶部的行移入历史。
    auto fit = [&](QList<Line> &lines, int &y, bool keep) {
        while (lines.size() > size.height()) {
            const auto &last = lines.last();
            if (lines.size() - 1 > y && last.text().trimmed().isEmpty()) {
                lines.removeLast();
                continue;
            }
            if (keep) m_history.append(lines.first());
            lines.removeFirst();
            y = qMax(0, y - 1);
        }
        lines.resize(size.height());
    };
    fit(m_lines, m_y, !m_alternate);
    if (m_alternate) fit(m_other, m_savedMain.y, true);
    while (m_history.size() > kHistory) {
        m_history.removeFirst();
        ++m_dropped;
    }
    m_size = size;
    m_top = 0;
    m_bottom = size.height() - 1;
    m_x = qMin(m_x, size.width() - 1);
    m_y = qMin(m_y, m_bottom);
}

void Screen::feed(const QByteArray &bytes)
{
    const QString decoded = m_decoder.decode(bytes);
    for (const char32_t code : decoded.toUcs4()) {
        // 取消与转义在任何状态下都有效，字符串内的转义可能是结束标记。
        if (code == 0x18 || code == 0x1a) {
            m_state = State::Ground;
            continue;
        }
        if (code == 0x1b) {
            m_state = m_state == State::Text ? State::TextEnd : m_state == State::Ignore ? State::IgnoreEnd : State::Escape;
            continue;
        }
        switch (m_state) {
        case State::Ground:
            if (code < 0x20 || code == 0x7f) control(code);
            else put(code);
            break;
        case State::Escape:
            if (code < 0x20) control(code);
            else escape(code);
            break;
        case State::Charset:
            if (m_charset == '(') m_drawing = code == '0';
            m_state = State::Ground;
            break;
        case State::Hash:
            m_state = State::Ground;
            break;
        case State::Control:
            if (code < 0x20) control(code);
            else if (code >= 0x40 && code <= 0x7e) {
                m_state = State::Ground;
                sequence(code);
            } else if (m_params.size() < 256) m_params += QChar(char16_t(code));
            break;
        case State::Text:
            if (code == 0x07) {
                m_state = State::Ground;
                const auto kind = m_text.section(';', 0, 0);
                if (kind == "0" || kind == "2") m_title = m_text.section(';', 1).left(256);
            } else if (m_text.size() < 4096) m_text += QString::fromUcs4(&code, 1);
            break;
        case State::TextEnd: {
            const auto kind = m_text.section(';', 0, 0);
            if (kind == "0" || kind == "2") m_title = m_text.section(';', 1).left(256);
            m_state = State::Ground;
            if (code != '\\') escape(code);
            break;
        }
        case State::Ignore:
            break;
        case State::IgnoreEnd:
            m_state = State::Ground;
            if (code != '\\') escape(code);
            break;
        }
    }
}

void Screen::put(char32_t code)
{
    if (m_drawing && code >= U'`' && code <= U'~') code = kDrawing[code - U'`'];
    const int cells = width(code);
    if (!cells) {
        // 组合符号归到前一个字符。
        auto &line = row(m_y).cells;
        int at = qMin(m_x, int(line.size())) - 1;
        if (at > 0 && !line.at(at).width) --at;
        if (at >= 0 && QChar::category(code) != QChar::Other_Format) line[at].mark = code;
        return;
    }
    if (m_x + cells > m_size.width()) {
        if (m_wrap) {
            row(m_y).wrapped = true;
            m_x = 0;
            lineFeed();
        } else m_x = qMax(0, m_size.width() - cells);
    }
    auto &line = row(m_y).cells;
    while (line.size() < m_x + cells) line.append(Cell());
    if (m_insert)
        for (int i = 0; i < cells; ++i) line.insert(m_x, blank());
    // 覆盖半个宽字符时，另一半改为空格。
    if (m_x > 0 && !line.at(m_x).width) line[m_x - 1] = blank();
    if (const int after = m_x + cells; after < line.size() && !line.at(after).width) line[after] = blank();
    line[m_x] = {code, 0, quint8(cells), m_style};
    if (cells == 2) line[m_x + 1] = {U' ', 0, 0, m_style};
    m_x += cells;
    m_last = code;
}

void Screen::control(char32_t code)
{
    switch (code) {
    case 0x08: m_x = qMax(0, qMin(m_x, m_size.width() - 1) - 1); break;
    case 0x09: m_x = qMin(m_size.width() - 1, (m_x / 8 + 1) * 8); break;
    case 0x0a: case 0x0b: case 0x0c:
        row(m_y).wrapped = false;
        lineFeed();
        break;
    case 0x0d: m_x = 0; break;
    default: break;
    }
}

void Screen::lineFeed()
{
    if (m_y == m_bottom) scroll(1);
    else if (m_y < m_size.height() - 1) ++m_y;
}

// count 为正时内容上移。整屏上移的行进入历史。
void Screen::scroll(int count)
{
    const int height = m_bottom - m_top + 1;
    for (int i = 0; i < qMin(qAbs(count), height); ++i) {
        Line fresh;
        if (m_style.back) fresh.cells.fill(blank(), m_size.width());
        if (count > 0) {
            if (!m_alternate && !m_top) {
                m_history.append(m_lines.first());
                if (m_history.size() > kHistory) {
                    m_history.removeFirst();
                    ++m_dropped;
                }
            }
            m_lines.move(m_top, m_bottom);
            m_lines[m_bottom] = fresh;
        } else {
            m_lines.move(m_bottom, m_top);
            m_lines[m_top] = fresh;
        }
    }
}

void Screen::insertLines(int count)
{
    if (m_y < m_top || m_y > m_bottom) return;
    for (int i = 0; i < qMin(count, m_bottom - m_y + 1); ++i) {
        m_lines.move(m_bottom, m_y);
        m_lines[m_y] = {};
    }
    m_x = 0;
}

void Screen::deleteLines(int count)
{
    if (m_y < m_top || m_y > m_bottom) return;
    for (int i = 0; i < qMin(count, m_bottom - m_y + 1); ++i) {
        m_lines.move(m_y, m_bottom);
        m_lines[m_bottom] = {};
    }
    m_x = 0;
}

void Screen::erase(int y, int from, int to)
{
    auto &line = row(y);
    to = qMin(to, m_size.width());
    from = qBound(0, from, to);
    if (to >= m_size.width()) line.wrapped = false;
    // 没有底色时直接截断，复制时不会带上多余的空格。
    if (to >= m_size.width() && !m_style.back) {
        if (line.cells.size() > from) {
            if (from > 0 && !line.cells.at(from).width) line.cells[from - 1] = blank();
            line.cells.resize(from);
        }
        return;
    }
    while (line.cells.size() < to) line.cells.append(Cell());
    if (from > 0 && from < line.cells.size() && !line.cells.at(from).width) line.cells[from - 1] = blank();
    if (to < line.cells.size() && !line.cells.at(to).width) line.cells[to] = blank();
    std::fill(line.cells.begin() + from, line.cells.begin() + to, blank());
}

void Screen::moveTo(int x, int y)
{
    m_x = qBound(0, x, m_size.width() - 1);
    m_y = m_origin ? qBound(m_top, y + m_top, m_bottom) : qBound(0, y, m_size.height() - 1);
}

void Screen::escape(char32_t code)
{
    m_state = State::Ground;
    switch (code) {
    case '[': m_params.clear(); m_state = State::Control; break;
    case ']': m_text.clear(); m_state = State::Text; break;
    case 'P': case 'X': case '^': case '_': m_state = State::Ignore; break;
    case '(': case ')': case '*': case '+': m_charset = QChar(char16_t(code)); m_state = State::Charset; break;
    case '#': case '%': case ' ': m_state = State::Hash; break;
    case '7': m_saved = {m_x, m_y, m_style, m_drawing, m_origin}; break;
    case '8':
        m_x = qMin(m_saved.x, m_size.width() - 1);
        m_y = qMin(m_saved.y, m_size.height() - 1);
        m_style = m_saved.style;
        m_drawing = m_saved.drawing;
        m_origin = m_saved.origin;
        break;
    case 'D': lineFeed(); break;
    case 'E': m_x = 0; lineFeed(); break;
    case 'M':
        if (m_y == m_top) scroll(-1);
        else if (m_y) --m_y;
        break;
    case 'c': reset(); break;
    default: break;
    }
}

void Screen::sequence(char32_t final)
{
    QChar prefix;
    auto body = m_params;
    if (!body.isEmpty() && QString("?><=").contains(body.front())) {
        prefix = body.front();
        body.remove(0, 1);
    }
    // 带中间字符的序列（如光标样式）不影响内容。
    if (std::any_of(body.cbegin(), body.cend(), [](QChar c) { return c < '0' && c >= ' '; })) return;
    QList<QList<int>> params;
    for (const auto &part : body.split(';')) {
        QList<int> values;
        for (const auto &value : part.split(':')) values.append(value.isEmpty() ? -1 : qBound(0, value.toInt(), 65535));
        params.append(values);
    }
    auto raw = [&](int i, int missing) {
        const int value = i < params.size() ? params.at(i).first() : -1;
        return value < 0 ? missing : value;
    };
    // 次数为 0 时按 1 处理。
    const int n = qMax(1, raw(0, 1));
    if (!prefix.isNull()) {
        if (prefix == '?' && (final == 'h' || final == 'l'))
            for (const auto &item : params) mode(item.first(), final == 'h');
        else if (prefix == '?' && (final == 'J' || final == 'K')) {
            // 选择性清除按普通清除处理。
            m_params.remove(0, 1);
            sequence(final);
        } else if (prefix == '>' && final == 'c') m_reply += "\x1b[>0;10;1c";
        return;
    }
    auto &line = row(m_y).cells;
    const int x = qMin(m_x, m_size.width() - 1), width = m_size.width(), height = m_size.height();
    switch (final) {
    case 'A': m_y = qMax(m_y >= m_top ? m_top : 0, m_y - n); m_x = x; break;
    case 'B': case 'e': m_y = qMin(m_y <= m_bottom ? m_bottom : height - 1, m_y + n); m_x = x; break;
    case 'C': case 'a': m_x = qMin(width - 1, x + n); break;
    case 'D': m_x = qMax(0, x - n); break;
    case 'E': m_y = qMin(m_y <= m_bottom ? m_bottom : height - 1, m_y + n); m_x = 0; break;
    case 'F': m_y = qMax(m_y >= m_top ? m_top : 0, m_y - n); m_x = 0; break;
    case 'G': case '`': m_x = qBound(0, n - 1, width - 1); break;
    case 'd': moveTo(x, n - 1); break;
    case 'H': case 'f': moveTo(qMax(1, raw(1, 1)) - 1, n - 1); break;
    case 'I': for (int i = 0; i < qMin(n, width); ++i) control(0x09); break;
    case 'Z': for (int i = 0; i < qMin(n, width); ++i) m_x = qMax(0, (qMin(m_x, width - 1) - 1) / 8 * 8); break;
    case 'J': {
        const int kind = raw(0, 0);
        if (kind == 3) {
            m_dropped += m_history.size();
            m_history.clear();
        } else {
            if (kind == 0) erase(m_y, x, width);
            if (kind == 1) erase(m_y, 0, x + 1);
            for (int y = kind == 0 ? m_y + 1 : 0; y < (kind == 1 ? m_y : height); ++y) erase(y, 0, width);
        }
        break;
    }
    case 'K': {
        const int kind = raw(0, 0);
        erase(m_y, kind == 0 ? x : 0, kind == 1 ? x + 1 : width);
        break;
    }
    case 'X': erase(m_y, x, x + n); break;
    case 'P':
        if (x < line.size()) line.remove(x, qMin(n, int(line.size()) - x));
        break;
    case '@':
        if (x < line.size())
            for (int i = 0; i < qMin(n, width); ++i) line.insert(x, blank());
        if (line.size() > width) line.resize(width);
        break;
    case 'L': insertLines(n); break;
    case 'M': deleteLines(n); break;
    case 'S': scroll(n); break;
    case 'T': if (params.size() < 2) scroll(-n); break;
    case 'b': if (m_last) for (int i = 0; i < qMin(n, width * height); ++i) put(m_last); break;
    case 'm': colors(params); break;
    case 'h': case 'l': if (raw(0, 0) == 4) m_insert = final == 'h'; break;
    case 'r': {
        const int top = qMax(1, raw(0, 1)) - 1, bottom = qMin(height, qMax(1, raw(1, height))) - 1;
        if (top < bottom) {
            m_top = top;
            m_bottom = bottom;
            moveTo(0, 0);
        }
        break;
    }
    case 's': escape('7'); break;
    case 'u': escape('8'); break;
    case 'n':
        if (raw(0, 0) == 5) m_reply += "\x1b[0n";
        if (raw(0, 0) == 6)
            m_reply += "\x1b[" + QByteArray::number((m_origin ? m_y - m_top : m_y) + 1) + ";" + QByteArray::number(x + 1) + "R";
        break;
    case 'c': if (raw(0, 0) == 0) m_reply += "\x1b[?62;22c"; break;
    default: break;
    }
}

void Screen::colors(const QList<QList<int>> &params)
{
    // 38 和 48 的参数可用分号或冒号分隔。
    auto extended = [&](int &i) -> quint32 {
        QList<int> values = params.at(i).mid(1);
        const bool joined = !values.isEmpty();
        if (!joined)
            for (int k = i + 1; k < params.size() && values.size() < 4; ++k) values.append(params.at(k).first());
        if (values.value(0) == 5) {
            if (!joined) i += 2;
            return kIndexed | quint32(qBound(0, values.value(1), 255));
        }
        if (values.value(0) == 2) {
            if (!joined) i += 4;
            // 冒号写法可能带一个色彩空间参数。
            const int at = values.size() > 4 ? 2 : 1;
            auto part = [&](int k) { return quint32(qBound(0, values.value(at + k), 255)); };
            return kRgb | part(0) << 16 | part(1) << 8 | part(2);
        }
        return 0;
    };
    for (int i = 0; i < params.size(); ++i) {
        const int code = qMax(0, params.at(i).first());
        auto set = [&](quint8 flag, bool on) { m_style.flags = on ? m_style.flags | flag : m_style.flags & ~flag; };
        if (code == 0) m_style = {};
        else if (code == 1) set(Bold, true);
        else if (code == 2) set(Dim, true);
        else if (code == 3) set(Italic, true);
        else if (code == 4) set(Underline, params.at(i).value(1, 1) != 0);
        else if (code == 7) set(Inverse, true);
        else if (code == 8) set(Hidden, true);
        else if (code == 9) set(Strike, true);
        else if (code == 21) set(Underline, true);
        else if (code == 22) set(Bold | Dim, false);
        else if (code == 23) set(Italic, false);
        else if (code == 24) set(Underline, false);
        else if (code == 27) set(Inverse, false);
        else if (code == 28) set(Hidden, false);
        else if (code == 29) set(Strike, false);
        else if (code >= 30 && code <= 37) m_style.fore = kIndexed | quint32(code - 30);
        else if (code == 38) m_style.fore = extended(i);
        else if (code == 39) m_style.fore = 0;
        else if (code >= 40 && code <= 47) m_style.back = kIndexed | quint32(code - 40);
        else if (code == 48) m_style.back = extended(i);
        else if (code == 49) m_style.back = 0;
        else if (code == 58) extended(i);
        else if (code >= 90 && code <= 97) m_style.fore = kIndexed | quint32(code - 82);
        else if (code >= 100 && code <= 107) m_style.back = kIndexed | quint32(code - 92);
    }
}

void Screen::mode(int number, bool on)
{
    switch (number) {
    case 1: m_applicationKeys = on; break;
    case 6: m_origin = on; moveTo(0, 0); break;
    case 7: m_wrap = on; break;
    case 25: m_cursorVisible = on; break;
    case 47: case 1047: case 1049: switchScreen(on); break;
    case 2004: m_bracketed = on; break;
    default: break;
    }
}

void Screen::switchScreen(bool alternate)
{
    if (alternate == m_alternate) return;
    if (alternate) {
        m_savedMain = {m_x, m_y, m_style, m_drawing, m_origin};
        m_other = std::exchange(m_lines, QList<Line>(m_size.height()));
    } else {
        m_lines = std::exchange(m_other, {});
        m_lines.resize(m_size.height());
        m_x = qMin(m_savedMain.x, m_size.width() - 1);
        m_y = qMin(m_savedMain.y, m_size.height() - 1);
        m_style = m_savedMain.style;
        m_drawing = m_savedMain.drawing;
        m_origin = m_savedMain.origin;
    }
    m_alternate = alternate;
    m_top = 0;
    m_bottom = m_size.height() - 1;
}
}
