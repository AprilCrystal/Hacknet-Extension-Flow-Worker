#pragma once
#include <QString>

namespace hefw {
// 界面语言。源码中的中文即原文，译文在 resources/en.json，按原文查找。
// 切换后需要重启，已建立的界面不会改写。code 为空或 zh 时使用中文。
bool useLanguage(const QString &code);
}
