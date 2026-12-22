#include "XmlFormat.h"

namespace hefw {
QList<XmlGap> formatXml(const QByteArray &s)
{
    struct Frame { bool mixed; int children, first; };
    const QByteArray eol = s.contains("\r\n") ? "\r\n" : "\n";
    QList<Frame> stack;
    QList<XmlGap> gaps;
    int at = 0, blank = 0;
    auto until = [&](const char *end, int from) {
        const int found = s.indexOf(end, from);
        return found < 0 ? int(s.size()) : found + int(qstrlen(end));
    };
    // 当前位置之前的空白属于 blank 到 at。
    auto gap = [&](int depth, bool comment, bool closing) {
        if (stack.isEmpty()) return;
        const auto old = s.mid(blank, at - blank);
        const int lines = old.count('\n');
        const bool first = !stack.last().children;
        // 与上一条目同行的注释留在原处。
        if (comment && !lines && !first) return;
        const auto next = (lines > 1 && !first && !closing ? eol + eol : eol) + QByteArray(depth * 4, ' ');
        if (next != old) gaps.append({blank, at, next});
    };
    while (at < s.size()) {
        if (s.at(at) != '<') {
            const int end = s.indexOf('<', at) < 0 ? int(s.size()) : int(s.indexOf('<', at));
            if (!stack.isEmpty() && !s.mid(at, end - at).trimmed().isEmpty()) stack.last().mixed = true;
            at = end;
            continue;
        }
        const auto rest = QByteArrayView(s).sliced(at);
        int end;
        if (rest.startsWith("<![CDATA[")) {
            if (!stack.isEmpty()) stack.last().mixed = true;
            end = until("]]>", at);
        } else if (rest.startsWith("</")) {
            end = until(">", at);
            if (stack.isEmpty()) return {};
            if (stack.last().children) gap(stack.size() - 1, false, true);
            const auto frame = stack.takeLast();
            // 混合内容整段保留，包括其中的子元素。
            if (frame.mixed) gaps.resize(frame.first);
        } else {
            const bool comment = rest.startsWith("<!--"), note = comment || rest.startsWith("<?") || rest.startsWith("<!");
            gap(stack.size(), comment, false);
            if (!stack.isEmpty()) ++stack.last().children;
            if (comment) end = until("-->", at + 4);
            else if (rest.startsWith("<?")) end = until("?>", at);
            else if (note) {
                const int subset = s.indexOf('[', at), close = s.indexOf('>', at);
                end = subset >= 0 && subset < close ? until("]>", at) : until(">", at);
            } else {
                char quote = 0;
                for (end = at; end < s.size(); ++end) {
                    const char c = s.at(end);
                    if (quote) { if (c == quote) quote = 0; }
                    else if (c == '"' || c == '\'') quote = c;
                    else if (c == '>') break;
                }
                const bool single = end > at && s.at(end - 1) == '/';
                const auto tag = s.mid(at, end - at);
                if (!single) stack.append({tag.contains("xml:space"), 0, int(gaps.size())});
                ++end;
            }
        }
        at = blank = end;
    }
    return stack.isEmpty() ? gaps : QList<XmlGap>();
}
}
