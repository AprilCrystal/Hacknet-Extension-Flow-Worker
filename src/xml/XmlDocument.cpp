#include "XmlDocument.h"

#include <QCoreApplication>
#include <QXmlStreamReader>
#include <tree_sitter/api.h>
#include <algorithm>
#include <cstring>

extern "C" const TSLanguage *tree_sitter_xml();

namespace hefw {
namespace {
bool continuation(char c)
{
    return (static_cast<unsigned char>(c) & 0xc0) == 0x80;
}

TSPoint point(QByteArrayView text, int index)
{
    auto prefix = text.first(index);
    return {uint32_t(prefix.count('\n')), uint32_t(index - prefix.lastIndexOf('\n') - 1)};
}

// 将连续输入合并为一次替换。公共前后缀不能在 UTF-8 字符内部截断。
TSInputEdit difference(QByteArrayView before, QByteArrayView after)
{
    int start = 0, oldEnd = before.size(), newEnd = after.size();
    while (start < oldEnd && start < newEnd && before[start] == after[start])
        ++start;
    while (start > 0 && start < oldEnd && continuation(before[start]))
        --start;
    while (oldEnd > start && newEnd > start && before[oldEnd - 1] == after[newEnd - 1]) {
        --oldEnd;
        --newEnd;
    }
    while (oldEnd < before.size() && continuation(before[oldEnd])) {
        ++oldEnd;
        ++newEnd;
    }
    return {uint32_t(start), uint32_t(oldEnd), uint32_t(newEnd),
            point(before, start), point(before, oldEnd), point(after, newEnd)};
}

void highlight(XmlDocument &doc)
{
    auto cursor = ts_tree_cursor_new(ts_tree_root_node(doc.tree.get()));
    char *styles = doc.styles.data();
    // 迭代遍历，深层嵌套不使用 C++ 调用栈。
    for (;;) {
        auto node = ts_tree_cursor_current_node(&cursor);
        const QByteArrayView kind(ts_node_type(node));
        const int begin = ts_node_start_byte(node);
        const int end = ts_node_end_byte(node);
        auto style = XmlDocument::Plain;
        if (kind == "element") {
            const int first = ts_node_start_point(node).row, last = ts_node_end_point(node).row;
            if (last > first)
                doc.folds.append({first, last});
        } else if (kind == "STag" || kind == "ETag" || kind == "EmptyElemTag" || kind == "XMLDecl")
            style = XmlDocument::Tag;
        else if (kind == "Attribute")
            style = XmlDocument::Attribute;
        else if (kind == "AttValue" || kind == "VersionNum" || kind == "EncName")
            style = XmlDocument::Value;
        else if (kind == "Comment")
            style = XmlDocument::Comment;
        else if (kind == "CDSect")
            style = XmlDocument::CData;
        else if (kind == "EntityRef" || kind == "CharRef")
            style = XmlDocument::Entity;
        if (style && end > begin && end <= doc.styles.size())
            std::memset(styles + begin, style, end - begin);
        if (ts_tree_cursor_goto_first_child(&cursor))
            continue;
        while (!ts_tree_cursor_goto_next_sibling(&cursor)) {
            if (!ts_tree_cursor_goto_parent(&cursor)) {
                ts_tree_cursor_delete(&cursor);
                return;
            }
        }
    }
}
}

int XmlDocument::byteOffset(QByteArrayView data, int utf16)
{
    const auto text = QString::fromUtf8(data);
    int end = qBound(0, utf16, int(text.size()));
    if (end < text.size() && end && text[end].isLowSurrogate())
        --end;
    return text.first(end).toUtf8().size();
}

int XmlDocument::utf16Offset(QByteArrayView data, int byte)
{
    int end = qBound(0, byte, int(data.size()));
    while (end && end < data.size() && continuation(data[end]))
        --end;
    return QString::fromUtf8(data.first(end)).size();
}

XmlDocument XmlDocument::parse(const QByteArray &utf8, const XmlDocument &previous)
{
    XmlDocument doc;
    doc.source = utf8;
    std::unique_ptr<TSParser, decltype(&ts_parser_delete)> parser(ts_parser_new(), ts_parser_delete);
    if (ts_parser_set_language(parser.get(), tree_sitter_xml())) {
        std::unique_ptr<TSTree, decltype(&ts_tree_delete)> old(nullptr, ts_tree_delete);
        if (previous.tree) {
            old.reset(ts_tree_copy(previous.tree.get()));
            const auto change = difference(previous.source, utf8);
            ts_tree_edit(old.get(), &change);
            doc.incremental = true;
        }
        doc.tree = std::shared_ptr<TSTree>(ts_parser_parse_string(parser.get(), old.get(),
            utf8.constData(), utf8.size()), ts_tree_delete);
        if (doc.tree) {
            doc.styles.fill(Plain, utf8.size());
            highlight(doc);
        }
    }

    // 解码后的文本交给严格检查器，避免按 XML 声明再次解码。
    const auto text = QString::fromUtf8(utf8);
    QXmlStreamReader reader(text);
    while (!reader.atEnd())
        reader.readNext();
    if (reader.hasError()) {
        const int line = qMax(1, int(reader.lineNumber()));
        int begin = 0;
        for (int i = 1; i < line && begin < text.size(); ++i) {
            while (begin < text.size() && text[begin] != '\n' && text[begin] != '\r')
                ++begin;
            if (begin < text.size() && text[begin++] == '\r' && begin < text.size() && text[begin] == '\n')
                ++begin;
        }
        int offset = byteOffset(utf8, begin + qMax(0, int(reader.columnNumber()) - 1));
        if (offset >= utf8.size() && offset) {
            --offset;
            while (offset && continuation(utf8[offset]))
                --offset;
        }
        int end = qMin(offset + 1, int(utf8.size()));
        while (end < utf8.size() && continuation(utf8[end]))
            ++end;
        auto message = reader.errorString();
        int column = qMax(1, int(reader.columnNumber()));
        if (message == "Opening and ending tag mismatch.") {
            message = QCoreApplication::translate("XmlDocument", "结束标签与开始标签不匹配。");
            const int tag = utf8.lastIndexOf("</", offset);
            if (tag >= 0 && tag >= utf8.lastIndexOf('\n', offset)) {
                offset = tag + 2;
                end = offset;
                while (end < utf8.size() && !QByteArrayView("> \t\r\n").contains(utf8[end]))
                    ++end;
                column = utf16Offset(utf8, offset) - begin + 1;
            }
        } else if (reader.error() == QXmlStreamReader::PrematureEndOfDocumentError) {
            message = QCoreApplication::translate("XmlDocument", "XML 文档提前结束，请检查未闭合的标签或引号。");
        } else if (message == "Extra content at end of document.") {
            message = QCoreApplication::translate("XmlDocument", "根元素结束后存在多余内容。");
        }
        doc.error = {message, line, column, offset, end - offset};
    }
    return doc;
}
}
