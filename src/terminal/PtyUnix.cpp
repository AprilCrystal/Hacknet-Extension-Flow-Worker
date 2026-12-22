#include "Pty.h"
#include "game/Text.h"
#include <QFile>
#include <QProcessEnvironment>
#include <QSocketNotifier>
#include <QStandardPaths>
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>
#include <vector>

namespace hefw {
namespace {
winsize shape(QSize cells)
{
    winsize size{};
    size.ws_col = ushort(qBound(2, cells.width(), 1000));
    size.ws_row = ushort(qBound(1, cells.height(), 1000));
    return size;
}

class UnixPty final : public Pty
{
public:
    ~UnixPty() override
    {
        blockSignals(true);
        close();
        if (m_pid <= 0) return;
        ::kill(-m_pid, SIGHUP);
        // 给 shell 一点时间保存历史，仍不退出则强制结束。
        for (int i = 0; i < 20; ++i) {
            if (::waitpid(m_pid, nullptr, WNOHANG) != 0) return;
            ::usleep(5000);
        }
        ::kill(-m_pid, SIGKILL);
        ::waitpid(m_pid, nullptr, 0);
    }

    QString start(const QStringList &command, const QString &folder, QSize cells) override
    {
        const auto program = QFile::encodeName(QStandardPaths::findExecutable(command.value(0)));
        if (program.isEmpty()) return tr("找不到 %1。").arg(command.value(0));
        // fork 之后不能分配内存，参数全部提前准备好。
        QList<QByteArray> texts;
        for (const auto &part : command) texts.append(QFile::encodeName(part));
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert("TERM", "xterm-256color");
        env.insert("COLORTERM", "truecolor");
        QList<QByteArray> values;
        for (const auto &item : env.toStringList()) values.append(item.toLocal8Bit());
        std::vector<char *> argv, envp;
        for (auto &item : texts) argv.push_back(item.data());
        for (auto &item : values) envp.push_back(item.data());
        argv.push_back(nullptr);
        envp.push_back(nullptr);
        const auto where = QFile::encodeName(folder);
        m_master = ::posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC);
        const char *name = m_master < 0 || ::grantpt(m_master) || ::unlockpt(m_master) ? nullptr : ::ptsname(m_master);
        const int slave = name ? ::open(name, O_RDWR | O_NOCTTY | O_CLOEXEC) : -1;
        if (slave < 0) return qt_error_string();
        const auto size = shape(cells);
        ::ioctl(slave, TIOCSWINSZ, &size);
        m_pid = ::fork();
        if (m_pid == 0) {
            ::setsid();
            ::ioctl(slave, TIOCSCTTY, 0);
            for (int fd : {0, 1, 2}) ::dup2(slave, fd);
            for (int signal : {SIGINT, SIGQUIT, SIGPIPE, SIGCHLD, SIGTERM, SIGHUP}) ::signal(signal, SIG_DFL);
            sigset_t none;
            sigemptyset(&none);
            ::sigprocmask(SIG_SETMASK, &none, nullptr);
            if (::chdir(where.constData()) == 0) ::execve(program.constData(), argv.data(), envp.data());
            ::_exit(127);
        }
        const auto error = m_pid < 0 ? qt_error_string() : QString();
        ::close(slave);
        if (m_pid < 0) return error;
        ::fcntl(m_master, F_SETFL, ::fcntl(m_master, F_GETFL) | O_NONBLOCK);
        m_read = new QSocketNotifier(m_master, QSocketNotifier::Read, this);
        m_write = new QSocketNotifier(m_master, QSocketNotifier::Write, this);
        m_write->setEnabled(false);
        connect(m_read, &QSocketNotifier::activated, this, [this] { read(); });
        connect(m_write, &QSocketNotifier::activated, this, [this] { flush(); });
        return {};
    }

    void write(const QByteArray &bytes) override
    {
        m_queue += bytes;
        flush();
    }

    void resize(QSize cells) override
    {
        const auto size = shape(cells);
        if (m_master >= 0) ::ioctl(m_master, TIOCSWINSZ, &size);
    }

    bool busy() const override
    {
        const pid_t front = m_master >= 0 ? ::tcgetpgrp(m_master) : -1;
        return front > 0 && front != m_pid;
    }

private:
    void close()
    {
        delete m_read;
        delete m_write;
        m_read = m_write = nullptr;
        if (m_master >= 0) ::close(m_master);
        m_master = -1;
    }

    void read()
    {
        char data[16384];
        const auto count = ::read(m_master, data, sizeof(data));
        if (count > 0) {
            emit output(QByteArray(data, count));
            return;
        }
        if (count < 0 && (errno == EAGAIN || errno == EINTR)) return;
        m_read->setEnabled(false);
        m_write->setEnabled(false);
        // 处理函数结束后再清理，当前调用来自通知对象本身。
        QMetaObject::invokeMethod(this, [this] {
            close();
            if (m_pid > 0 && ::waitpid(m_pid, nullptr, WNOHANG) == m_pid) m_pid = -1;
            emit finished();
        }, Qt::QueuedConnection);
    }

    void flush()
    {
        while (m_master >= 0 && !m_queue.isEmpty()) {
            const auto count = ::write(m_master, m_queue.constData(), size_t(m_queue.size()));
            if (count > 0) m_queue.remove(0, count);
            else if (errno == EINTR) continue;
            else if (errno == EAGAIN) break;
            else m_queue.clear();
        }
        if (m_write) m_write->setEnabled(!m_queue.isEmpty());
    }

    int m_master = -1;
    pid_t m_pid = -1;
    QSocketNotifier *m_read = nullptr, *m_write = nullptr;
    QByteArray m_queue;
};
}

std::unique_ptr<Pty> Pty::create() { return std::make_unique<UnixPty>(); }
}
