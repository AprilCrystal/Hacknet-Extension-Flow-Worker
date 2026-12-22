#pragma once
#include <QObject>
#include <QSize>
#include <QStringList>
#include <memory>

namespace hefw {
// 伪终端中的一个进程。Windows 使用 ConPTY（Windows 10 1809 起），其他平台使用 POSIX 伪终端。
class Pty : public QObject
{
    Q_OBJECT
public:
    static std::unique_ptr<Pty> create();
    // 返回失败原因，成功时为空。每个对象只启动一次。
    virtual QString start(const QStringList &command, const QString &folder, QSize cells) = 0;
    virtual void write(const QByteArray &bytes) = 0;
    virtual void resize(QSize cells) = 0;
    // 除 shell 外是否还有程序在运行。
    virtual bool busy() const = 0;

signals:
    void output(const QByteArray &bytes);
    // 全部输出送达之后发出。
    void finished();
};
}
