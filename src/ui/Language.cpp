#include "Language.h"
#include <QCoreApplication>
#include <QFile>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTranslator>
#include <memory>

namespace hefw {
namespace {
class Catalogue final : public QTranslator
{
public:
    QHash<QByteArray, QString> texts;
    bool isEmpty() const override { return false; }
    // 缺少译文时返回空，由 Qt 显示中文原文。
    QString translate(const char *, const char *source, const char *, int) const override
    {
        return texts.value(QByteArray::fromRawData(source, qstrlen(source)));
    }
};
}

bool useLanguage(const QString &code)
{
    static std::unique_ptr<Catalogue> active;
    if (active) {
        QCoreApplication::removeTranslator(active.get());
        active.reset();
    }
    if (code.isEmpty() || code == "zh") return true;
    QFile file(":/hefw/" + code + ".json");
    if (!file.open(QIODevice::ReadOnly)) return false;
    auto next = std::make_unique<Catalogue>();
    for (const auto entries = QJsonDocument::fromJson(file.readAll()).object(); const auto &key : entries.keys())
        next->texts.insert(key.toUtf8(), entries.value(key).toString());
    if (next->texts.isEmpty()) return false;
    active = std::move(next);
    return QCoreApplication::installTranslator(active.get());
}
}
