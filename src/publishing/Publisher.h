#pragma once
#include <QTemporaryDir>
#include <QStringList>
#include <atomic>
#include <memory>

namespace hefw {
struct Publication {
    QString destination, error;
    QStringList files, excluded, warnings, errors;
    qint64 bytes = 0;
    int plugins = 0, registrations = 0;
    static Publication prepare(QString root, QString parent, bool pf,
                               const std::atomic_bool *cancel = nullptr);
    QString commit(bool acknowledgeErrors = false);
private:
    std::shared_ptr<QTemporaryDir> stage;
};
}
