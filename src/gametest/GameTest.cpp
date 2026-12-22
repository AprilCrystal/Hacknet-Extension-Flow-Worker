#include "GameTest.h"
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QTemporaryDir>
#include <QUuid>
#include <QtConcurrent/QtConcurrentRun>

namespace hefw {
namespace {
constexpr auto kProgram = "gameTest/program";

QStringList references(const QString &exe)
{
    const QDir game(QFileInfo(exe).absolutePath());
    return {QFileInfo(exe).absoluteFilePath(),game.filePath("FNA.dll"),game.filePath("BepInEx/core/0Harmony.dll"),
            game.filePath("BepInEx/core/BepInEx.Core.dll"),game.filePath("BepInEx/core/BepInEx.Hacknet.dll")};
}

QString compiler()
{
    const QDir windows(qEnvironmentVariable("SystemRoot"));
    for (const auto *folder : {"Framework64","Framework"}) {
        const auto path = windows.filePath(QString("Microsoft.NET/%1/v4.0.30319/csc.exe").arg(folder));
        if (!qEnvironmentVariableIsEmpty("SystemRoot") && QFileInfo(path).isFile()) return path;
    }
    return {};
}

bool put(const QString &path, const QByteArray &data)
{
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit();
}

GameTest::Phase phaseOf(const QString &name)
{
    static const QHash<QString,GameTest::Phase> names{{"starting",GameTest::Starting},{"loading",GameTest::Loading},
        {"confirm",GameTest::Confirm},{"jumping",GameTest::Jumping},{"ready",GameTest::Ready},{"menu",GameTest::Menu},{"failed",GameTest::Failed}};
    return names.value(name,GameTest::Starting);
}
}

GameTest::GameTest(QSettings &settings, QObject *parent) : QObject(parent), m_settings(settings)
{
    m_poll.setInterval(300);
    connect(&m_poll,&QTimer::timeout,this,&GameTest::poll);
    m_kill.setSingleShot(true);
    m_kill.setInterval(5000);
    connect(&m_kill,&QTimer::timeout,this,[this] { if (m_process) m_process->kill(); });
}

GameTest::~GameTest()
{
    if (!m_process) return;
    m_process->disconnect(this);
    if (m_process->state() == QProcess::NotRunning) return;
    m_process->terminate();
    if (m_process->waitForFinished(3000)) return;
    m_process->kill();
    m_process->waitForFinished(3000);
}

QString GameTest::program() const { return m_settings.value(kProgram).toString(); }

void GameTest::setProgram(const QString &exe)
{
    if (exe == program()) return;
    m_settings.setValue(kProgram,exe);
    emit programChanged();
}

QString GameTest::check(const QString &exe)
{
    if (exe.isEmpty()) return tr("还没有选择游戏。");
    const QFileInfo info(exe);
    if (!info.isFile()) return tr("找不到这个文件，游戏可能已移动或卸载。");
    if (info.suffix().compare("exe",Qt::CaseInsensitive)) return tr("请选择 HacknetPathfinder.exe。");
    QStringList missing;
    const QDir game(info.absolutePath());
    for (const auto &path : references(exe).mid(1))
        if (!QFileInfo(path).isFile()) missing << game.relativeFilePath(path);
    if (!missing.isEmpty()) return tr("所在文件夹中没有 Pathfinder，缺少 %1。").arg(missing.join(", "));
    // Pathfinder 的补丁会把 BepInEx 的路径写入程序，存为 UTF-16。
    if (info.fileName().contains("pathfinder",Qt::CaseInsensitive)) return {};
    QFile file(exe);
    if (!file.open(QIODevice::ReadOnly)) return tr("无法读取这个文件。");
    const QString mark = "BepInEx.Hacknet";
    if (file.readAll().contains(QByteArray(reinterpret_cast<const char *>(mark.utf16()),mark.size()*2))) return {};
    return tr("这是没有装 Pathfinder 的原版程序，请选择同一文件夹中的 HacknetPathfinder.exe。");
}

QStringList GameTest::libraries(const QString &vdf)
{
    static const QRegularExpression entry(R"RE("path"\s*"((?:[^"\\]|\\.)*)")RE");
    QStringList out;
    for (auto it = entry.globalMatch(vdf); it.hasNext();)
        out << QDir::fromNativeSeparators(it.next().captured(1).replace("\\\\","\\"));
    return out;
}

QString GameTest::detect()
{
#ifdef Q_OS_WIN
    const auto steam = QSettings("HKEY_CURRENT_USER\\Software\\Valve\\Steam",QSettings::NativeFormat).value("SteamPath").toString();
    if (steam.isEmpty()) return {};
    QStringList folders{steam};
    if (QFile file(QDir(steam).filePath("steamapps/libraryfolders.vdf")); file.open(QIODevice::ReadOnly))
        folders += libraries(QString::fromUtf8(file.readAll()));
    for (const auto &folder : std::as_const(folders))
        for (const auto *name : {"HacknetPathfinder.exe","Hacknet.exe"})
            if (const auto exe = QDir(folder).filePath(QString("steamapps/common/Hacknet/") + name); check(exe).isEmpty()) return exe;
#endif
    return {};
}

QString GameTest::pluginFolder(const QString &exe) { return QFileInfo(exe).absoluteDir().filePath("BepInEx/plugins/HEFW"); }
QString GameTest::logFile(const QString &exe) { return QFileInfo(exe).absoluteDir().filePath("BepInEx/LogOutput.log"); }

bool GameTest::clearsBranches(const QString &exe)
{
    QFile file(QFileInfo(exe).absoluteDir().filePath("BepInEx/plugins/PathfinderAPI.dll"));
    return !exe.isEmpty() && file.open(QIODevice::ReadOnly) && !file.readAll().contains("KeepBranchesOnMailMissionCompletion");
}

QString GameTest::install(const QString &exe)
{
    if (const auto error = check(exe); !error.isEmpty()) return error;
    QFile source(":/hefw/GameTestPlugin.cs");
    if (!source.open(QIODevice::ReadOnly)) return tr("程序不完整，缺少测试插件的源码。");
    const auto code = source.readAll();
    QCryptographicHash hash(QCryptographicHash::Sha256);
    hash.addData(code);
    for (const auto &path : references(exe)) {
        const QFileInfo info(path);
        hash.addData(QString("%1|%2").arg(info.size()).arg(info.lastModified().toMSecsSinceEpoch()).toUtf8());
    }
    const auto digest = hash.result().toHex();
    const QDir folder(pluginFolder(exe));
    const auto dll = folder.filePath("HefwGameTest.dll"), mark = folder.filePath("HefwGameTest.txt");
    if (QFile file(mark); QFileInfo(dll).isFile() && file.open(QIODevice::ReadOnly) && file.readAll().contains(digest)) return {};
    const auto csc = compiler();
    if (csc.isEmpty()) return tr("找不到系统自带的 .NET Framework 4 编译器，无法生成测试插件。");
    QTemporaryDir work;
    if (!work.isValid()) return tr("无法创建临时文件夹。");
    // 参数写入文件，避免命令行编码影响中文路径。
    QString options = "/nologo\n/utf8output\n/target:library\n/optimize+\n/langversion:5\n/codepage:65001\n/reference:System.Web.Extensions.dll\n";
    for (const auto &path : references(exe)) options += "/reference:\"" + QDir::toNativeSeparators(path) + "\"\n";
    options += "/out:\"" + QDir::toNativeSeparators(work.filePath("HefwGameTest.dll")) + "\"\n\"" +
        QDir::toNativeSeparators(work.filePath("GameTestPlugin.cs")) + "\"\n";
    if (!put(work.filePath("GameTestPlugin.cs"),code) || !put(work.filePath("build.rsp"),"\xEF\xBB\xBF" + options.toUtf8()))
        return tr("无法写入临时文件。");
    QProcess build;
    build.setProcessChannelMode(QProcess::MergedChannels);
    build.setWorkingDirectory(work.path());
    build.start(csc,{"@build.rsp"});
    if (!build.waitForStarted(10000) || !build.waitForFinished(60000)) {
        build.kill();
        build.waitForFinished(3000);
        return tr("无法运行系统自带的编译器。");
    }
    if (build.exitStatus() != QProcess::NormalExit || build.exitCode())
        return tr("测试插件与这个版本的游戏不兼容：") + "\n" + QString::fromUtf8(build.readAll()).trimmed().left(1500);
    if (!folder.mkpath(".") || (QFileInfo::exists(dll) && !QFile::remove(dll)) || !QFile::copy(work.filePath("HefwGameTest.dll"),dll))
        return tr("无法写入 %1。请先关闭正在运行的游戏，并确认对该文件夹有写入权限。").arg(QDir::toNativeSeparators(folder.path()));
    put(mark,tr("由 HEFW 安装，只在从 HEFW 启动游戏时工作。删除此文件夹即可移除。").toUtf8() + "\r\n" + digest + "\r\n");
    return {};
}

bool GameTest::running() const
{
    return m_state.phase == Preparing || (m_process && m_process->state() != QProcess::NotRunning);
}

void GameTest::start(const Route &route, const QString &root)
{
    if (m_process && m_process->state() != QProcess::NotRunning) {
        m_next = {route,root};
        stop();
        return;
    }
    m_next.reset();
    m_route = route;
    m_root = root;
    m_state = {};
    m_state.phase = Preparing;
    const int serial = ++m_serial;
    const auto exe = program();
    auto *watcher = new QFutureWatcher<QString>(this);
    connect(watcher,&QFutureWatcher<QString>::finished,this,[this,watcher,serial,exe] {
        watcher->deleteLater();
        if (serial != m_serial) return;
        if (const auto error = watcher->result(); !error.isEmpty()) fail("install",error);
        else launch(exe,{},m_route,m_root);
    });
    watcher->setFuture(QtConcurrent::run(&GameTest::install,exe));
    emit changed();
}

void GameTest::launch(const QString &exe, const QStringList &arguments, const Route &route, const QString &root)
{
    ++m_serial;
    m_route = route;
    m_root = root;
    m_state = {};
    m_state.phase = Starting;
    m_state.steps = int(route.steps.size());
    m_last.clear();
    m_seen = m_slow = m_stopping = false;
    m_id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    m_folder = std::make_unique<QTemporaryDir>();
    const auto plan = m_folder->filePath("plan.json");
    if (!m_folder->isValid() || !put(plan,QJsonDocument(route.plan(m_id,QDir(root).absolutePath(),m_folder->filePath("state.json"))).toJson()))
        return fail("install",tr("无法写入临时文件。"));
    m_process = std::make_unique<QProcess>();
    auto environment = QProcessEnvironment::systemEnvironment();
    environment.insert("HEFW_GAME_TEST",QDir::toNativeSeparators(plan));
    m_process->setProcessEnvironment(environment);
    m_process->setWorkingDirectory(QFileInfo(exe).absolutePath());
    m_process->setStandardOutputFile(QProcess::nullDevice());
    m_process->setStandardErrorFile(QProcess::nullDevice());
    connect(m_process.get(),&QProcess::finished,this,&GameTest::finished);
    connect(m_process.get(),&QProcess::errorOccurred,this,[this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) fail("start",m_process->errorString());
    });
    m_clock.start();
    m_poll.start();
    m_process->start(exe,arguments);
    emit changed();
}

void GameTest::stop()
{
    if (m_state.phase == Preparing) {
        ++m_serial;
        m_state.phase = Ended;
        emit changed();
        return;
    }
    if (!m_process || m_process->state() == QProcess::NotRunning) return;
    m_stopping = true;
    m_process->terminate();
    m_kill.start();
}

void GameTest::fail(const QString &code, const QString &detail)
{
    m_poll.stop();
    m_state.phase = Failed;
    m_state.error = code;
    m_state.detail = detail;
    emit changed();
}

void GameTest::finished()
{
    m_kill.stop();
    m_poll.stop();
    poll();
    if (m_next) {
        const auto [route,root] = *m_next;
        start(route,root);
        return;
    }
    const bool broken = m_process->exitStatus() != QProcess::NormalExit || m_process->exitCode();
    if (!m_stopping && !m_seen) return fail("silent");
    if (!m_stopping && broken) return fail("crash",QString::number(m_process->exitCode()));
    m_state.phase = Ended;
    emit changed();
}

void GameTest::poll()
{
    QFile file(m_folder->filePath("state.json"));
    if (!file.open(QIODevice::ReadOnly)) {
        if (!m_seen && !m_slow && m_clock.elapsed() > 60000) {
            m_slow = true;
            emit changed();
        }
        return;
    }
    const auto bytes = file.readAll();
    if (bytes == m_last) return;
    const auto data = QJsonDocument::fromJson(bytes).object();
    if (data["id"].toString() != m_id) return;
    m_last = bytes;
    m_seen = true;
    State next;
    next.phase = phaseOf(data["phase"].toString());
    next.step = data["step"].toInt();
    next.steps = data["steps"].toInt();
    next.mission = data["mission"].toString();
    next.faction = data["faction"].toString();
    next.branches = data["branches"].toVariant().toStringList();
    next.flags = data["flags"].toVariant().toStringList();
    const auto list = [&data](const char *key) {
        QList<QJsonObject> out;
        for (const auto &v : data[QLatin1String(key)].toArray()) out << v.toObject();
        return out;
    };
    for (const auto &v : list("factions")) next.factions.append({v["id"].toString(),v["name"].toString(),v["value"].toInt()});
    for (const auto &v : list("nodes"))
        next.nodes.append({v["id"].toString(),v["name"].toString(),v["ip"].toString(),v["admin"].toBool()});
    for (const auto &v : list("skipped")) next.skipped.append({v["action"].toString(),v["target"].toString()});
    for (const auto &v : list("notes")) next.notes.append({v["code"].toString(),v["target"].toString()});
    const auto error = data["error"].toObject();
    next.error = error["code"].toString();
    next.expected = error["expected"].toString();
    next.actual = error["actual"].toString();
    next.detail = error["message"].toString();
    m_state = next;
    emit changed();
}

QString GameTest::summary() const
{
    switch (m_state.phase) {
    case Idle: return tr("还没有开始测试。在流程图中右键任务，选择「从这里开始测试」。");
    case Preparing: return tr("正在准备测试插件…");
    case Starting:
        return m_slow ? tr("测试插件一直没有响应。如果游戏已显示主菜单，说明 BepInEx 没有加载它，请查看游戏日志。") : tr("正在启动游戏…");
    case Loading: return m_route.jump() ? tr("正在载入扩展…") : tr("正在载入扩展。有片头时，播完后才显示状态。");
    case Confirm: return tr("扩展自带插件，请在游戏里点 Continue 允许加载。");
    case Jumping: return tr("正在跳到所选任务，第 %1 步，共 %2 步…").arg(qMin(m_state.step+1,m_state.steps)).arg(m_state.steps);
    case Ready: return m_state.mission.isEmpty() ? tr("游戏中，目前没有任务。") : tr("游戏中，当前任务 %1").arg(m_state.mission);
    case Menu: return tr("已回到主菜单。");
    case Failed: return tr("测试没有完成。");
    case Ended: return tr("测试已结束。");
    }
    return {};
}

QString GameTest::problem() const
{
    const auto &s = m_state;
    auto name = [](const QString &mission) { return mission.isEmpty() ? tr("没有任务") : mission; };
    if (s.error.isEmpty()) return {};
    if (s.error == "install" || s.error == "exception") return s.detail;
    if (s.error == "start") return tr("无法启动游戏：") + s.detail;
    if (s.error == "crash") return tr("游戏意外退出，代码 %1。请查看游戏日志。").arg(s.detail);
    if (s.error == "silent") return tr("游戏已退出，测试插件没有运行。请直接启动一次 Pathfinder，确认它本身能正常使用。");
    if (s.error == "left") return tr("跳转途中离开了扩展。");
    if (s.error == "contract") return tr("游戏里没有找到合约 %1（节点 %2），跳转停在这里。").arg(s.expected,s.actual);
    if (s.error == "deviated") return tr("游戏的走向与推算不同：应当是 %1，实际是 %2。跳转停在这里，可以继续手动玩。").arg(name(s.expected),name(s.actual));
    return s.error;
}
}
