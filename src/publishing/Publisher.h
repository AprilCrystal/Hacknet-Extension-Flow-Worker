#pragma once
#include "game/VanillaAdapter.h"
#include <QTemporaryDir>
#include <QStringList>
#include <atomic>
#include <memory>

namespace hefw {
struct Publication {
    QString destination, error;
    QStringList files, excluded, warnings, errors;
    // 与编辑器问题列表同源的检查结果，路径相对扩展目录。
    QList<GameIndex::Report> findings;
    struct Entry { QString path; enum State { Checked, Copied, Unread, Generated } state; QString note; };
    QList<Entry> manifest;
    qint64 bytes = 0;
    int plugins = 0, registrations = 0;
    static Publication prepare(QString root, QString parent, bool pf,
                               const std::atomic_bool *cancel = nullptr);
    // omit 中的文件不进入最终副本，只接受 Generated 项。
    QString commit(bool acknowledgeErrors = false, const QStringList &omit = {});
private:
    std::shared_ptr<QTemporaryDir> stage;
};
}
