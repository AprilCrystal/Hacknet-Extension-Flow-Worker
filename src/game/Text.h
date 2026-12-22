#pragma once
#include <QCoreApplication>
#include <QString>

namespace hefw {
// 供没有 QObject 的模块使用。译文按中文原文查找，不区分上下文。
inline QString tr(const char *text) { return QCoreApplication::translate("HEFW", text); }
}
