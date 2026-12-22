#include "Publisher.h"
#include "game/Text.h"
#include <QDir>
#include <QDateTime>
#include <QFile>
#include <QSet>

namespace hefw {
namespace {
bool ignored(const QFileInfo &info)
{
    const auto name = info.fileName().toCaseFolded();
    if (name == ".hefw" || name == ".git" || name == ".gitignore" ||
        name == ".gitmodules" || name == ".gitattributes" || name == ".github" ||
        name == ".vs" || name == ".idea" || name == ".vscode") return true;
    if (info.isDir()) return false;
    return name.endsWith(".hefw") || name.endsWith(".bak") || name.endsWith(".autosave") ||
           name.endsWith(".hefw.tmp") || name.endsWith('~') || name == "thumbs.db" ||
           name == ".ds_store";
}

// 游戏运行时写入扩展目录的日志与缓存。
bool generated(const QString &path)
{
    static const QSet<QString> names{"web/cache/hn_os_webcache.html", "report.txt", "error_report.txt",
                                     "warnings.txt", "xserver_error.txt"};
    return names.contains(path.toCaseFolded());
}

// 资源按发布副本检查。项目定义库不会发布，仍从源项目读取，避免与编辑器结论不同。
void inspect(Publication &out, const QString &dir, const QString &project, bool pf)
{
    const auto index = VanillaAdapter::scan(dir,{}, {},pf,false,project);
    const auto &disk = *index.disk;
    const auto entry = index.files.constFind(disk.names.value("extensioninfo.xml"));
    if (entry == index.files.cend() || entry->malformed || entry->elements.isEmpty()) {
        out.error = tr("根目录缺少可解析的 ExtensionInfo.xml，请检查文件、编码和 XML 语法。");
        return;
    }
    const auto tag = entry->elements.first().tag;
    if (tag != "HacknetExtension" && tag != "ExtensionInfo")
        out.warnings << tr("ExtensionInfo.xml · 非标准入口标签 ") + tag;
    bool start = false;
    for (const auto &e : entry->elements) {
        if (e.parent != 0) continue;
        if (e.tag == "StartingMission") start = !e.text.isEmpty() && e.text != "NONE";
        if (e.tag == "IntroStartupSong" && !e.text.isEmpty()) {
            auto song = QDir::cleanPath(QDir::fromNativeSeparators(e.text)).toCaseFolded();
            if (!song.endsWith(".ogg")) song += ".ogg";
            if (!disk.names.contains(song))
                out.warnings << tr("IntroStartupSong · 请确认游戏内置音乐库中存在 ") + song;
        }
        if (e.tag == "WorkshopPreviewImagePath" && !e.text.isEmpty()) {
            auto path = disk.names.value(QDir::cleanPath(QDir::fromNativeSeparators(e.text)).toCaseFolded());
            if (path.isEmpty() || QFileInfo(QDir(dir).filePath(path)).size() >= 1000000)
                out.warnings << tr("WorkshopPreviewImagePath · 预览图不存在或大小达到 1,000,000 字节");
        }
    }
    if (!pf && !start) out.warnings << tr("StartingMission · 无起始任务，原版 VerifyExtensionInfo 仍可能检查文件");
    if (!pf)
        for (const auto &folder : {"Nodes","Missions"})
            if (!QDir(dir).exists(folder)) out.warnings << tr("%1 · 缺少目录，原版扩展测试可能无法枚举").arg(folder);
    out.plugins = disk.mods.plugins.size();
    out.registrations = disk.mods.entries.size();
    out.findings = index.findings();
    for (const auto &r : std::as_const(out.findings))
        (r.error() ? out.errors : out.warnings) << (r.path.isEmpty() ? r.message
            : QString("%1:%2  %3").arg(r.path).arg(r.line).arg(r.message));
    for (const auto &path : std::as_const(out.files)) {
        using E = Publication::Entry;
        const auto unread = disk.unread.constFind(path);
        const auto doc = index.files.constFind(path);
        if (generated(path) && !index.callers.contains(path))
            out.manifest.append({path,E::Generated,tr("游戏运行时生成")});
        else if (unread != disk.unread.cend()) out.manifest.append({path,E::Unread,*unread});
        else if (doc != index.files.cend())
            out.manifest.append({path,E::Checked,doc->malformed ? tr("XML 语法错误，仅检查了语法") : ""});
        else out.manifest.append({path,E::Copied,path.endsWith(".xml",Qt::CaseInsensitive) ? tr("未识别的根标签") : ""});
    }
    for (auto [key,path] : disk.names.asKeyValueRange()) {
        if (key.startsWith("plugins/") && key.endsWith(".dll") && !pf)
            out.warnings << path + tr(" · 原版模式不解析插件，仍按原样复制");
        if (!key.endsWith(".xml")) continue;
        if (key.startsWith("people/") && key.count('/') > 1)
            out.warnings << path + tr(" · People 仅扫描第一层");
        const auto doc = index.files.constFind(path);
        if (key.startsWith("missions/") && (doc == index.files.cend() || doc->kind != ResourceKind::Mission))
            out.warnings << path + tr(" · 任务扫描目录内未识别到 mission");
        if (pf && key.startsWith("themes/") && (doc == index.files.cend() || doc->kind != ResourceKind::Theme))
            out.warnings << path + tr(" · PF 预加载可能无法识别此主题");
    }
}
}

Publication Publication::prepare(QString root, QString parent, bool pf, const std::atomic_bool *cancel)
{
    Publication out;
    auto fail = [&](QString reason) {
        out.error = reason;
        out.stage.reset();
        return out;
    };
    if (root.isEmpty() || parent.isEmpty()) return fail(tr("未指定项目或发布目录。"));
    const QDir src(QDir(root).canonicalPath()), base(QDir(parent).canonicalPath());
    if (!QFileInfo(root).isDir() || !QFileInfo(parent).isDir() || src.isRoot() ||
        src.canonicalPath().isEmpty() || base.canonicalPath().isEmpty()) return fail(tr("目录不存在或不可用。"));
    const auto relative = src.relativeFilePath(base.path());
    if (!QDir::isAbsolutePath(relative) && relative != ".." && !relative.startsWith("../"))
        return fail(tr("请选择项目目录之外的输出位置。"));
    out.destination = base.filePath(src.dirName());
    if (QFileInfo::exists(out.destination)) return fail(tr("目标已存在，请另选一个父目录。\n") + out.destination);
    out.stage = std::make_shared<QTemporaryDir>(base.filePath(".hefw-stage-XXXXXX"));
    if (!out.stage->isValid()) return fail(out.stage->errorString());
    QDir dest(out.stage->filePath("extension"));
    if (!dest.mkpath(".")) return fail(tr("无法创建发布暂存目录。"));
    QStringList pending{""};
    auto stopped = [&] { return cancel && cancel->load(); };
    while (!pending.isEmpty()) {
        const QDir dir(src.filePath(pending.takeLast()));
        if (!dir.exists() || !dir.isReadable()) return fail(tr("无法读取目录 ") + dir.path());
        for (const auto &info : dir.entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot)) {
            if (stopped()) return fail(tr("已取消发布"));
            const auto rel = src.relativeFilePath(info.absoluteFilePath());
            if (ignored(info)) {
                out.excluded << rel;
                continue;
            }
            if (info.isSymLink() || info.isJunction() || !info.isNativePath()) {
                out.excluded << rel;
                out.warnings << rel + tr(" · 已跳过链接");
                continue;
            }
            if (info.isDir()) {
                if (!dest.mkpath(rel)) return fail(tr("无法创建目录 ") + rel);
                pending << rel;
                continue;
            }
            if (!info.isFile()) return fail(tr("无法复制特殊文件 ") + rel);
            const auto size = info.size();
            const auto modified = info.lastModified();
            QFile file(info.absoluteFilePath());
            if (!file.copy(dest.filePath(rel))) return fail(rel + "\n" + file.errorString());
            const QFileInfo now(info.absoluteFilePath());
            if (!now.isFile() || now.size() != size || now.lastModified() != modified ||
                QFileInfo(dest.filePath(rel)).size() != size)
                return fail(tr("复制时文件发生变化，请重新发布 ") + rel);
            out.files << rel;
            out.bytes += size;
        }
    }
    if (stopped()) return fail(tr("已取消发布"));
    inspect(out,dest.path(),src.path(),pf);
    if (stopped()) return fail(tr("已取消发布"));
    if (!out.error.isEmpty()) out.stage.reset();
    return out;
}

QString Publication::commit(bool acknowledgeErrors, const QStringList &omit)
{
    if (!error.isEmpty()) return error;
    if (!stage) return tr("没有待发布的副本。");
    if (!errors.isEmpty() && !acknowledgeErrors) return tr("请先确认发布检查中的错误。");
    for (const auto &path : omit) {
        const bool known = std::any_of(manifest.cbegin(),manifest.cend(),[&](const Entry &e) {
            return e.path == path && e.state == Entry::Generated; });
        const auto copy = stage->filePath("extension/" + path);
        if (!known || (QFileInfo::exists(copy) && !QFile::remove(copy))) return tr("无法从发布副本中移除 ") + path;
    }
    if (QFileInfo::exists(destination) || !QDir().rename(stage->filePath("extension"),destination))
        return tr("无法完成发布，请检查权限或同名目录。\n") + destination;
    stage.reset();
    return {};
}
}
