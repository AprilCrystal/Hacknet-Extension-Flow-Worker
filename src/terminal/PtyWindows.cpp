#include "Pty.h"
#include "game/Text.h"
#include <QDir>
#include <QWinEventNotifier>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <windows.h>

namespace hefw {
namespace {
// 运行时查找，旧版系统上只是终端不可用，不影响程序启动。
struct ConsoleApi
{
    using Create = HRESULT(WINAPI *)(COORD, HANDLE, HANDLE, DWORD, void **);
    using Resize = HRESULT(WINAPI *)(void *, COORD);
    using Close = void(WINAPI *)(void *);
    Create create = nullptr;
    Resize resize = nullptr;
    Close close = nullptr;
    ConsoleApi()
    {
        const auto kernel = GetModuleHandleW(L"kernel32.dll");
        create = reinterpret_cast<Create>(reinterpret_cast<void *>(GetProcAddress(kernel, "CreatePseudoConsole")));
        resize = reinterpret_cast<Resize>(reinterpret_cast<void *>(GetProcAddress(kernel, "ResizePseudoConsole")));
        close = reinterpret_cast<Close>(reinterpret_cast<void *>(GetProcAddress(kernel, "ClosePseudoConsole")));
    }
    bool valid() const { return create && resize && close; }
};
const ConsoleApi &console()
{
    static const ConsoleApi api;
    return api;
}

COORD coord(QSize cells)
{
    COORD size;
    size.X = SHORT(qBound(2, cells.width(), 1000));
    size.Y = SHORT(qBound(1, cells.height(), 1000));
    return size;
}

class WindowsPty final : public Pty
{
public:
    ~WindowsPty() override
    {
        blockSignals(true);
        delete m_exit;
        // 关闭伪控制台会结束其中的程序，并断开两条管道，读写线程随之退出。
        closeConsole();
        if (m_reader.joinable()) m_reader.join();
        {
            std::lock_guard guard(m_lock);
            m_stop = true;
        }
        m_wake.notify_all();
        if (m_writer.joinable()) m_writer.join();
        for (HANDLE handle : {m_input, m_output, m_process, m_job})
            if (handle) CloseHandle(handle);
    }

    QString start(const QStringList &command, const QString &folder, QSize cells) override
    {
        if (!console().valid())
            return tr("终端需要 Windows 10 1809 或更新的版本。");
        HANDLE inRead = nullptr, outWrite = nullptr;
        if (!CreatePipe(&inRead, &m_input, nullptr, 0) || !CreatePipe(&m_output, &outWrite, nullptr, 0)) {
            const auto error = qt_error_string();
            if (inRead) CloseHandle(inRead);
            return error;
        }
        const HRESULT made = console().create(coord(cells), inRead, outWrite, 0, &m_console);
        CloseHandle(inRead);
        CloseHandle(outWrite);
        if (FAILED(made)) {
            m_console = nullptr;
            return qt_error_string(int(made));
        }
        constexpr DWORD_PTR kPseudoConsole = 0x00020016;
        SIZE_T size = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
        QByteArray storage(qsizetype(size), 0);
        STARTUPINFOEXW info{};
        info.StartupInfo.cb = sizeof(info);
        // 明确不继承本程序的标准句柄，否则输出可能绕过伪控制台。
        info.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        info.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
        if (!InitializeProcThreadAttributeList(info.lpAttributeList, 1, 0, &size))
            return qt_error_string();
        QString line;
        for (const auto &part : command)
            line += (line.isEmpty() ? "" : " ") + (part.contains(' ') ? '"' + part + '"' : part);
        auto text = line.toStdWString();
        const auto where = QDir::toNativeSeparators(folder).toStdWString();
        PROCESS_INFORMATION process{};
        const bool ok = UpdateProcThreadAttribute(info.lpAttributeList, 0, kPseudoConsole, m_console,
                                                  sizeof(m_console), nullptr, nullptr)
            && CreateProcessW(nullptr, text.data(), nullptr, nullptr, FALSE,
                              EXTENDED_STARTUPINFO_PRESENT | CREATE_UNICODE_ENVIRONMENT, nullptr, where.c_str(),
                              &info.StartupInfo, &process);
        const auto error = ok ? QString() : qt_error_string();
        DeleteProcThreadAttributeList(info.lpAttributeList);
        if (!ok) return error;
        CloseHandle(process.hThread);
        m_process = process.hProcess;
        // 作业对象只用来统计子进程，不限制它们。
        m_job = CreateJobObjectW(nullptr, nullptr);
        if (m_job && !AssignProcessToJobObject(m_job, m_process)) {
            CloseHandle(m_job);
            m_job = nullptr;
        }
        m_reader = std::thread([this] { read(); });
        m_writer = std::thread([this] { send(); });
        m_exit = new QWinEventNotifier(m_process, this);
        connect(m_exit, &QWinEventNotifier::activated, this, [this] {
            m_exit->setEnabled(false);
            // shell 退出后管道仍然打开，关闭伪控制台才会送完剩余输出。
            closeConsole();
        });
        return {};
    }

    void write(const QByteArray &bytes) override
    {
        {
            std::lock_guard guard(m_lock);
            m_queue += bytes;
        }
        m_wake.notify_all();
    }

    void resize(QSize cells) override
    {
        if (m_console) console().resize(m_console, coord(cells));
    }

    bool busy() const override
    {
        JOBOBJECT_BASIC_ACCOUNTING_INFORMATION info{};
        return m_console && m_job && QueryInformationJobObject(m_job, JobObjectBasicAccountingInformation,
                                                              &info, sizeof(info), nullptr) && info.ActiveProcesses > 1;
    }

private:
    void closeConsole()
    {
        if (m_console) console().close(m_console);
        m_console = nullptr;
    }

    void read()
    {
        char data[16384];
        DWORD count = 0;
        while (ReadFile(m_output, data, sizeof(data), &count, nullptr) && count) {
            const QByteArray bytes(data, int(count));
            QMetaObject::invokeMethod(this, [this, bytes] { emit output(bytes); }, Qt::QueuedConnection);
        }
        QMetaObject::invokeMethod(this, [this] { emit finished(); }, Qt::QueuedConnection);
    }

    // 粘贴大段内容时管道可能写满，不能占用界面线程。
    void send()
    {
        std::unique_lock guard(m_lock);
        for (;;) {
            m_wake.wait(guard, [this] { return m_stop || !m_queue.isEmpty(); });
            if (m_stop) return;
            const auto bytes = std::exchange(m_queue, {});
            guard.unlock();
            for (qsizetype at = 0; at < bytes.size();) {
                DWORD count = 0;
                if (!WriteFile(m_input, bytes.constData() + at, DWORD(bytes.size() - at), &count, nullptr)) return;
                at += count;
            }
            guard.lock();
        }
    }

    void *m_console = nullptr;
    HANDLE m_input = nullptr, m_output = nullptr, m_process = nullptr, m_job = nullptr;
    QWinEventNotifier *m_exit = nullptr;
    std::thread m_reader, m_writer;
    std::mutex m_lock;
    std::condition_variable m_wake;
    QByteArray m_queue;
    bool m_stop = false;
};
}

std::unique_ptr<Pty> Pty::create() { return std::make_unique<WindowsPty>(); }
}
