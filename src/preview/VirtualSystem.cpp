#include "Simulation.h"
#include "game/Text.h"
#include <QDir>
#include <QRegularExpression>

namespace hefw {
namespace {
// 不将虚拟路径传给宿主文件 API。根目录之外的 .. 留在根目录。
QString location(QString folder, QString name)
{
    name.replace('\\','/');
    const auto raw = name.startsWith('/') ? name : folder + "/" + name;
    QStringList parts;
    for (const auto &part : raw.split('/',Qt::SkipEmptyParts)) {
        if (part == "..") { if (!parts.isEmpty()) parts.removeLast(); }
        else if (part != ".") parts << part;
    }
    return "/" + parts.join('/');
}

QStringList entries(const Simulation::Volume &volume, QString directory)
{
    if (!directory.endsWith('/')) directory += '/';
    QStringList list;
    if (directory == "/") list = {"bin/", "home/", "log/", "sys/"};
    for (auto it = volume.lowerBound(directory); it != volume.end() && it.key().startsWith(directory); ++it) {
        const auto name = it.key().mid(directory.size());
        const int slash = name.indexOf('/');
        list << (slash < 0 ? name : name.left(slash+1));
    }
    list.removeDuplicates();
    list.sort();
    return list;
}
}

void Simulation::mount(const QString &id, const QString &path, const GameResource &doc)
{
    auto &disk = volumes[id];
    for (const auto &e : doc.elements) {
        if (e.parent != 0 || (e.tag != "file" && e.tag != "encryptedFile" && e.tag != "memoryDumpFile")) continue;
        const auto name = e.attributes.value("name");
        if (name.isEmpty()) continue;
        QString data = e.text;
        if (e.tag == "memoryDumpFile") {
            for (int i = e.ordinal+1; i < doc.elements.size() && doc.elements.at(i).parent >= e.ordinal; ++i) {
                const auto &part = doc.elements.at(i);
                if (!part.text.isEmpty()) data += part.tag + "  " + part.text + "\n";
            }
        }
        disk[location(e.attributes.value("path"),name)] = {data,{path,e.ordinal},e.tag == "encryptedFile"};
    }
}

bool Simulation::fileAction(ElementRef ref, const GameElement &e, const QString &target)
{
    const auto &a = e.attributes;
    const bool copy = e.tag == "CopyAsset", remove = e.tag == "DeleteFile", append = e.tag == "AppendToFile";
    if (!copy && !remove && !append && e.tag != "AddAsset") return false;
    const auto id = copy ? nodeId(a.value("DestComp")) : target;
    const auto name = a.value(copy ? "SourceFileName" : append ? "TargetFilename" : "FileName");
    const auto path = location(a.value(copy ? "DestFilePath" : remove ? "FilePath" : "TargetFolderpath"),name);
    auto missing = [&] {
        record(ref,e.tag + " · " + tr("节点或文件不存在") + " · " + id + path);
        return true;
    };
    if (!network.nodes.contains(id) || name.isEmpty()) return missing();
    auto &disk = volumes[id];
    if (copy) {
        const auto source = volumes.value(nodeId(a.value("SourceComp")));
        const auto file = source.constFind(location(a.value("SourceFilePath"),name));
        if (file == source.cend()) return missing();
        disk[path] = file.value();
    } else if (remove) {
        if (!disk.remove(path)) return missing();
    } else if (append) {
        if (!disk.contains(path)) return missing();
        disk[path].text += e.text;
    } else disk[path] = {a.value("FileContents",e.text),ref,false};
    ++filesRevision;
    record(ref,e.tag + " · " + id + path);
    return true;
}

bool Simulation::fileGoal(const GameElement &e) const
{
    const auto &a = e.attributes;
    const auto type = a.value("type").toLower();
    if (!type.startsWith("file") && type != "clearfolder") return false;
    const auto id = targetOf(e);
    if (!network.nodes.contains(id)) return false;
    const auto disk = volumes.value(id);
    const auto path = location(a.value("path"),a.value("file"));
    if (type == "clearfolder") return entries(disk,path).isEmpty();
    if (a.value("file").isEmpty()) return false;
    const auto file = disk.constFind(path);
    if (type == "filedeletion") return file == disk.cend();
    if (file == disk.cend()) return false;
    if (type == "filedownload") {
        for (const auto &local : volumes.value("playercomp"))
            if (local.origin == file->origin && local.text == file->text) return true;
    } else if (type == "filechange" && !file->sealed && !a.value("keyword").isEmpty()) {
        return file->text.contains(a.value("keyword"),a.value("caseSensitive").toLower()=="true" ?
            Qt::CaseSensitive : Qt::CaseInsensitive) != (a.value("removal").toLower()=="true");
    } else if (type == "fileupload" && a.value("decrypt").toLower() != "true") {
        const auto dest = volumes.value(nodeId(a.value("destTarget")));
        const auto uploaded = dest.constFind(location(a.value("destPath"),a.value("file")));
        return uploaded != dest.cend() && uploaded->text == file->text && uploaded->sealed == file->sealed;
    }
    return false;
}

void Simulation::print(QString text)
{
    if (console.size() >= 240) console.removeFirst();
    console << text.left(8192);
    ++revision;
}

QStringList Simulation::ports(const QString &id) const
{
    QStringList result;
    const auto doc = index.files.constFind(index.computers.value(id));
    if (doc == index.files.cend() || doc->elements.isEmpty()) return {};
    for (const auto &e : doc->elements) {
        if (e.parent != 0) continue;
        if (e.tag == "ports") result += e.text.split(QRegularExpression("[,\\s]+"),Qt::SkipEmptyParts);
        if (e.tag == "portRemap") result << e.text;
        if (e.tag == "PFPorts" && e.attributes.value("replace").toLower()=="true") result.clear();
    }
    result += doc->elements.first().portSummary;
    result.removeDuplicates();
    return result;
}

void Simulation::scan()
{
    const auto id = currentNode();
    auto links = network.nodes.value(id).links;
    links.removeDuplicates();
    print("SCAN  " + id + "  /  " + QString::number(links.size()));
    for (const auto &other : links) {
        const auto &node = network.nodes.value(other);
        if (!shown.contains(other) && other != "playercomp") discover(other);
        print("  → " + other + "   " + node.ip + "   " + node.name);
    }
}

void Simulation::command(QString line)
{
    if (stopped || !index.disk || line.trimmed().isEmpty()) return;
    const auto id = currentNode();
    line = line.trimmed();
    auto verb = line.section(' ',0,0).toLower();
    auto arg = line.section(' ',1).trimmed();
    if (arg.size()>1 && arg.startsWith('"') && arg.endsWith('"')) arg = arg.mid(1,arg.size()-2);
    print(id + ":" + cwd + " > " + line);
    const auto disk = volumes.value(id);
    const auto path = location(cwd,arg);
    const auto file = disk.constFind(path);
    if (verb == "clear") { console.clear(); return; }
    if (verb == "help") return print("scan   probe   connect <id|ip>   dc\nls   cd   pwd   cat <file>   scp <file>\nupload <local-path>   rm <file>   clear");
    if (verb == "scan") return scan();
    if (verb == "probe") return print(id + "   " + network.nodes.value(id).ip + "\nPORTS   " + ports(id).join("  "));
    if (verb == "dc") return connectTo({});
    if (verb == "connect") {
        const auto other = nodeId(arg);
        if (!network.nodes.contains(other)) return print(tr("节点或文件不存在"));
        return connectTo(other);
    }
    if (verb == "pwd") return print(cwd);
    if (verb == "ls" || verb == "dir") {
        if (file != disk.cend()) return print(path);
        const auto list = entries(disk,path);
        return print(list.isEmpty() ? tr("目录为空或不存在") : list.join("  "));
    }
    if (verb == "cd") {
        if (path != "/" && !QStringList{"/bin","/home","/log","/sys"}.contains(path) && entries(disk,path).isEmpty())
            return print(tr("目录为空或不存在"));
        cwd = path;
        return;
    }
    if (verb == "cat" || verb == "scp" || verb == "rm" || verb == "upload") {
        const bool upload = verb == "upload";
        const auto local = volumes.value("playercomp");
        const auto source = upload ? local : disk;
        const auto src = upload ? location("/home",arg) : path;
        if (!source.contains(src)) return print(tr("节点或文件不存在"));
        const auto item = source.value(src);
        if (verb == "cat") return print(item.sealed ? tr("加密文件") : item.text);
        if (verb == "rm") volumes[id].remove(path);
        else {
            const auto dest = upload ? cwd : src.endsWith(".exe",Qt::CaseInsensitive) ? "/bin" : "/home";
            const auto output = location(dest,src.section('/',-1));
            volumes[upload ? id : "playercomp"][output] = item;
            print("→ " + output);
        }
        ++filesRevision;
        record(item.origin,verb + " · " + id + path);
        drain();
        return;
    }
    print(tr("未识别的模拟命令，输入 help 查看用法"));
}
}
