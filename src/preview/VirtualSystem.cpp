#include "Simulation.h"
#include "game/Text.h"
#include <algorithm>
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

QStringList Simulation::completions(QString line) const
{
    const int split = line.indexOf(' ');
    const auto verb = line.left(split).toLower();
    QString prefix = line.left(split+1);
    QStringList choices;
    if (split < 0 || verb == "run") {
        if (split < 0)
            choices = {"help","scan","probe","connect","dc","ls","dir","pwd","cd","cat",
                       "scp","rm","upload","clear","programs","ps","ram","kill","run"};
        choices << "TraceFile.exe" << "MemView.exe" << "LinkScan.exe";
        if (index.disk)
            for (const auto &mod : index.disk->mods.entries)
                if (mod.kind == "Executable" && !mod.name.contains(' ')) choices << mod.name;
        for (const auto &owner : QStringList{"playercomp",currentNode()})
            for (const auto &name : entries(volumes.value(owner),"/bin"))
                if (name.endsWith(".exe",Qt::CaseInsensitive) && !name.contains(' ')) choices << name;
    } else if (verb == "connect") {
        choices << "playercomp" << "127.0.0.1";
        for (const auto &id : shown)
            if (!hidden.contains(id)) choices << id << network.nodes.value(id).ip;
    } else if (verb == "kill") {
        for (const auto &job : processes) choices << QString::number(job.pid);
    } else if (QStringList{"ls","dir","cd","cat","rm","scp","upload","tracefile.exe"}.contains(verb)) {
        const bool upload = verb == "upload";
        const auto arg = line.mid(split+1);
        const auto folder = arg.left(arg.lastIndexOf('/')+1);
        prefix += folder;
        const auto path = location(upload ? "/home" : cwd,folder);
        for (const auto &name : entries(volumes.value(upload ? "playercomp" : currentNode()),path))
            if (verb != "cd" || name.endsWith('/')) choices << name;
    }
    QStringList result;
    for (const auto &name : choices)
        if (!name.isEmpty() && (prefix+name).startsWith(line,Qt::CaseInsensitive)) result << prefix+name;
    result.removeDuplicates();
    result.sort(Qt::CaseInsensitive);
    return result;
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

int Simulation::usedRam() const
{
    int total = 0;
    for (const auto &job : processes) total += job.ram;
    return total;
}

void Simulation::launch(QString program, QString argument)
{
    if (program.endsWith(".exe",Qt::CaseInsensitive)) program.chop(4);
    const auto id = currentNode();
    const auto name = program.toCaseFolded();
    Process job{lastPid+1,96,now,now+2,program+".exe",id,{}, {},{index.computers.value(id),0},Process::Preview};
    if (name == "tracefile") {
        job.input = location(cwd,argument);
        const auto disk = volumes.value(id);
        if (!disk.contains(job.input)) return print(tr("节点或文件不存在"));
        const auto &file = disk.value(job.input);
        if (file.sealed) return print(tr("加密文件"));
        job.origin = file.origin;
        job.data = file.text;
        job.kind = Process::Analyse;
        job.ram = 128;
        job.end = now+3;
    } else if (name == "memview") {
        job.kind = Process::Memory;
        job.input = "Memory";
        job.ram = 256;
        job.end = now+4;
        const auto doc = index.files.value(index.computers.value(id));
        for (const auto &e : doc.elements) {
            if (e.parent != 0 || e.tag != "Memory") continue;
            job.origin.id = e.ordinal;
            job.data += e.text;
            for (int i=e.ordinal+1;i<doc.elements.size() && doc.elements.at(i).parent>=e.ordinal;++i) {
                const auto &part = doc.elements.at(i);
                job.data += "\n" + part.text + " " + part.attributes.values().join(' ');
            }
        }
    } else if (name == "linkscan") {
        job.kind = Process::Links;
        job.input = "link / dlink";
        job.ram = 64;
    } else {
        // 自定义执行程序只展示注册信息和虚拟文件元数据，不启动宿主进程。
        const auto local = volumes.value("playercomp");
        const auto remote = volumes.value(id);
        bool known = false;
        for (const auto &disk : {local,remote}) {
            for (const auto &[path,file] : disk.asKeyValueRange()) {
                if (path.compare("/bin/"+job.name,Qt::CaseInsensitive) || file.sealed) continue;
                job.input = path;
                job.origin = file.origin;
                job.data = file.text.left(100);
                known = true;
                break;
            }
            if (known) break;
        }
        if (index.disk) {
            for (const auto &mod : index.disk->mods.entries) {
                if (mod.kind != "Executable") continue;
                if (mod.name.compare(program,Qt::CaseInsensitive) && mod.name.compare(job.name,Qt::CaseInsensitive)
                    && (job.data.isEmpty() || mod.name.compare(job.data,Qt::CaseInsensitive))) continue;
                job.data = mod.name + " · " + mod.dll;
                known = true;
                break;
            }
        }
        if (!known) return print(tr("找不到模拟程序"));
    }
    if (usedRam()+job.ram > ramCapacity) return print(tr("模拟内存不足，等待进程结束或使用 kill"));
    ++lastPid;
    processes << job;
    print(QString("[%1] %2   %3 MB   %4").arg(job.pid).arg(job.name).arg(job.ram).arg(id));
    record(job.origin,job.name + " · " + id);
}

void Simulation::finishProcess(const Process &job)
{
    print(QString("[%1] %2   ✓   %3").arg(job.pid).arg(job.name,job.node));
    if (job.kind == Process::Preview) {
        print(tr("仅模拟进程，不执行程序代码") + "\n" + job.data);
        return;
    }
    QStringList found;
    if (job.kind == Process::Links) found = network.nodes.value(job.node).links;
    else {
        // 只查已索引的虚拟节点。允许 IP、@id 和 node:id，避免把常见单词当作线索。
        static const QRegularExpression token(R"((?<![\w.])(?:\d{1,3}\.){3}\d{1,3}(?![\w.])|(?:@|node:)([\w.-]+))",
            QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
        for (auto it=token.globalMatch(job.data); it.hasNext();) {
            const auto match=it.next();
            const auto id = nodeId(match.hasCaptured(1) ? match.captured(1) : match.captured());
            if (id != job.node && network.nodes.contains(id) && !found.contains(id)) found << id;
            if (found.size()>=128) break;
        }
    }
    found.removeDuplicates();
    if (found.isEmpty()) print(tr("未发现关联节点"));
    for (const auto &id : std::as_const(found)) {
        if (!shown.contains(id) && id != "playercomp") discover(id);
        if (std::none_of(clues.cbegin(),clues.cend(),[&](const Clue &c) {
                return c.node == id && c.from == job.node && c.path == job.input;
            })) clues << Clue{id,job.node,job.input,job.origin};
        print("  → " + id + "   " + network.nodes.value(id).ip);
    }
    record(job.origin,job.name + " · " + tr("线索") + " " + QString::number(found.size()));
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
    if (verb == "help") return print("scan   probe   connect <id|ip>   dc\nls   cd   pwd   cat <file>   scp <file>\nupload <local-path>   rm <file>   clear\nprograms   ps   kill <pid>   run <name>\nTraceFile.exe <file>   MemView.exe   LinkScan.exe");
    if (verb == "ps" || verb == "ram") {
        print(QString("RAM  %1 / %2 MB").arg(usedRam()).arg(ramCapacity));
        for (const auto &p : std::as_const(processes))
            print(QString("[%1] %2   %3 MB   %4 s").arg(p.pid).arg(p.name).arg(p.ram).arg(p.end-now,0,'f',1));
        return;
    }
    if (verb == "kill") {
        const int pid = arg.toInt();
        if (processes.removeIf([pid](const Process &p){ return p.pid==pid; })) print("■ PID " + arg);
        else print(tr("未找到进程"));
        return;
    }
    if (verb == "programs") {
        print("TraceFile.exe   MemView.exe   LinkScan.exe");
        for (const auto &mod : index.disk->mods.entries)
            if (mod.kind == "Executable") print(mod.name + "   " + mod.dll);
        for (const auto &owner : QStringList{"playercomp",id}) {
            const auto volume = volumes.value(owner);
            for (const auto &key : volume.keys())
                if (key.startsWith("/bin/") && key.endsWith(".exe",Qt::CaseInsensitive)) print(owner+":"+key);
            if (id=="playercomp") break;
        }
        return;
    }
    if (verb == "run") {
        auto argument = arg.section(' ',1).trimmed();
        if (argument.size()>1 && argument.startsWith('"') && argument.endsWith('"')) argument = argument.mid(1,argument.size()-2);
        return launch(arg.section(' ',0,0),argument);
    }
    if (verb.endsWith(".exe")) return launch(line.section(' ',0,0),arg);
    if (verb == "scan") return scan();
    if (verb == "probe") return print(id + "   " + network.nodes.value(id).ip + "\nPORTS   " + ports(id).join("  "));
    if (verb == "dc") return connectTo({});
    if (verb == "connect") {
        const auto other = arg == "127.0.0.1" ? QStringLiteral("playercomp") : nodeId(arg);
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
