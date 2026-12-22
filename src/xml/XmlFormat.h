#pragma once
#include <QByteArray>
#include <QList>

namespace hefw {
struct XmlGap { int from, to; QByteArray content; };
// 重新缩进元素之间的空白，返回需要替换的位置。
// 只含子元素和注释的部分才会调整，正文、混合内容、属性和标签本身保持原样。
// 输入须是语法有效的 XML。连续空行合并为一行，注释与条目的归属不变。
QList<XmlGap> formatXml(const QByteArray &source);
}
