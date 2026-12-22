#include "VanillaAdapter.h"
#include <QCoreApplication>
#include <QDirIterator>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QProcess>
#include <QCryptographicHash>
#include <QFile>
#include <cmath>
#include <QRegularExpression>

namespace hefw {
namespace {
bool xmlName(const QString &s)
{
    static const QRegularExpression valid(R"(^[\p{L}_][\p{L}\p{N}_.-]*\z)");
    return valid.match(s).hasMatch();
}

QString key(QString table, QString name)
{
    if (table == "goals")
        name = name.toLower();
    return table + "|" + name;
}

void classify(ModEntry &e)
{
    e.tag = e.name;
    if (e.kind == "Action") e.table = "actions";
    else if (e.kind == "Condition") e.table = "ConditionalActions";
    else if (e.kind == "Goal") { e.table = "goals"; e.tag = "goal"; }
    else if (e.kind == "Daemon") e.table = "Computer";
    else if (e.kind == "Administrator") { e.table = "Computer"; e.tag = "admin"; }
    else if (e.kind == "Executable") { e.table = "executable"; e.tag = "file"; }
    else if (e.kind == "Port") e.table = "Computer.PFPorts";
    else if (e.kind.endsWith("Executor")) {
        const auto root = e.kind == "ComputerExecutor" ? QString("Computer") :
                          e.kind == "MissionExecutor" ? QString("mission") : QString("ExtensionInfo");
        auto path = e.name.split('.');
        if (path.first() == root || (root == "ExtensionInfo" && path.first() == "HacknetExtension"))
            path.removeFirst();
        if (path.isEmpty())
            return; // Hooks on the document itself aren't new child tags.
        e.tag = path.takeLast();
        path.prepend(root == "ExtensionInfo" ? QString("extension") : root);
        e.table = path.join('.');
    }
    if (!e.table.isEmpty() && e.kind.endsWith("Executor")) {
        e.name = e.tag;
        if (e.table == "mission.goals" || e.table == "mission.email.attachments" || e.table == "mission.branchMissions")
            e.table = e.table.section('.',-1);
    }
    if (!xmlName(e.tag) || ((e.kind == "Goal" || e.kind == "Administrator") && !xmlName(e.name)))
        e.table.clear();
    e.fields.removeIf([](const QString &field) { return !xmlName(field); });
}
}

QString ModEntry::initial() const
{
    QString result = tag;
    if (kind == "Goal" || kind == "Administrator")
        result += " type=\"" + name + "\"";
    for (const auto &field : fields)
        if (field != "type" || (kind != "Goal" && kind != "Administrator"))
            result += " " + field + "=\"\"";
    return result;
}

const ModEntry *PfCatalog::find(const QString &table, const QString &name) const
{
    const int i = lookup.value(key(table, name), -1);
    return i < 0 ? nullptr : &entries.at(i);
}

QStringList PfCatalog::choices(const QString &table) const
{
    QStringList out;
    if (!table.isEmpty())
        for (const auto &e : entries)
            if (e.table == table && find(table, e.name) == &e)
                out << e.initial();
    out.sort(Qt::CaseInsensitive);
    return out;
}

PfCatalog PfCatalog::scan(const QString &root, const PfCatalog *previous)
{
    PfCatalog result;
    const QDir base(root);
    const auto bin = QCoreApplication::applicationDirPath();
    const auto helper = bin + "/PfReader.exe";
    QStringList files;
    for (const auto &dir : base.entryInfoList(QDir::Dirs | QDir::NoSymLinks | QDir::NoDotAndDotDot)) {
        if (dir.fileName().compare("plugins", Qt::CaseInsensitive) || dir.isJunction())
            continue;
        QDirIterator it(dir.absoluteFilePath(), {"*.dll"}, QDir::Files | QDir::NoSymLinks, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const auto path = it.next();
            if (it.fileInfo().size() > 128 * 1024 * 1024)
                result.warnings << base.relativeFilePath(path) + " · 超过 128 MiB，跳过";
            else
                files << path;
        }
    }
    files.sort();
    if (!files.isEmpty() && (!QFileInfo::exists(helper) || !QFileInfo::exists(bin + "/Mono.Cecil.dll"))) {
        result.warnings << "缺少 PfReader.exe 或 Mono.Cecil.dll";
        return result;
    }
    for (const auto &file : files) {
        const QString dll = base.relativeFilePath(file);
        // Reuse only successful metadata from the previous project snapshot.
        // A replacement DLL may have the same size and timestamp.
        QCryptographicHash hash(QCryptographicHash::Sha256);
        QFile input(file);
        QByteArray digest, bytes;
        if (input.open(QIODevice::ReadOnly) && hash.addData(&input)) digest = hash.result();
        input.close();
        if (previous && !digest.isEmpty()) {
            auto old = previous->metadata.constFind(dll);
            if (old != previous->metadata.cend() && old->digest == digest) {
                bytes = old->data;
                ++result.reused;
            }
        }
        if (bytes.isEmpty()) {
            QProcess reader;
            reader.setWorkingDirectory(bin);
            reader.start(helper, {file});
            if (!reader.waitForStarted(2000) || !reader.waitForFinished(6000)) {
                reader.kill();
                reader.waitForFinished(1000);
                result.warnings << dll + " · 读取器无法启动或超时";
                continue;
            }
            if (reader.exitStatus() == QProcess::NormalExit && !reader.exitCode())
                bytes = reader.readAllStandardOutput();
        }
        const auto data = QJsonDocument::fromJson(bytes).object();
        if (data.isEmpty()) {
            result.warnings << dll + " · 非托管 DLL 或无法读取元数据";
            continue;
        }
        result.metadata.insert(dll,{digest,bytes});
        const auto plugins = data["plugins"].toVariant().toStringList();
        if (plugins.isEmpty())
            continue;
        result.plugins[dll] = plugins.join(" / ");
        if (int count = data["unresolved"].toInt())
            result.warnings << dll + QString(" · %1 个动态注册未解析").arg(count);
        for (auto v : data["entries"].toArray()) {
            const auto obj = v.toObject();
            ModEntry e{obj["kind"].toString(), obj["name"].toString(), obj["cls"].toString(), dll,
                       obj["source"].toString(), obj["fields"].toVariant().toStringList()};
            e.delayable = obj["delayable"].toBool();
            e.content = obj["content"].toString();
            e.contentKind = obj["contentKind"].toString();
            classify(e);
            const auto kinds = obj["fieldKinds"].toObject();
            for (const auto &field : e.fields)
                e.fieldKinds[field] = kinds[field].toString("text");
            if (!e.table.isEmpty()) {
                auto k = key(e.table, e.name);
                if (result.lookup.contains(k)) {
                    result.warnings << e.name + " · 多重注册，请核对 " + dll;
                    result.lookup[k] = -1;
                } else {
                    result.lookup[k] = result.entries.size();
                }
            }
            result.entries.append(e);
        }
    }
    return result;
}

QStringList PathfinderAdapter::visibleNodes(const QString &text)
{
    static const QRegularExpression delimiters("[,/\\s]+");
    return text.split(delimiters,Qt::SkipEmptyParts);
}

namespace {
void resolvePorts(GameResource &doc, const Definitions &defs)
{
    // Only model explicit PFPorts overrides. Vanilla ports and runtime additions
    // may already exist when the loader applies this list.
    const auto protocols = defs.tables.value("Computer.PFPorts");
    QMap<QString,QString> state;
    QMap<int,QList<int>> children;
    for (const auto &e : std::as_const(doc.elements)) children[e.parent].append(e.ordinal);
    for (auto &group : doc.elements) {
        if (group.parent != 0 || group.tag != "PFPorts") continue;
        auto issue = [&](int line,QString message) { doc.issues.append({line,"PFPorts · " + message}); };
        if (group.attributes.value("replace").compare("true",Qt::CaseInsensitive)==0)
            state.clear();
        auto apply = [&](int line,QString protocol,QString number,QString display) {
            if (!number.isNull()) {
                bool ok = false;
                number.toInt(&ok);
                if (!ok) { issue(line,protocol + " 端口号必须是整数"); return; }
            }
            if (!protocols.contains(protocol) && (number.isNull() || display.isNull()))
                issue(line,"未识别协议 " + protocol + "，请检查插件或同时提供 Number 和 Display");
            state[protocol] = protocol + (number.isNull() ? "" : ":" + number)
                + (display.isEmpty() ? "" : " · " + display);
        };
        const auto ids = children.value(group.ordinal);
        if (ids.isEmpty()) {
            static const QRegularExpression separators("[ ,]+");
            for (const auto &token : group.text.split(separators,Qt::SkipEmptyParts)) {
                const auto parts = token.split(':',Qt::SkipEmptyParts);
                if (parts.isEmpty() || parts.size()>3) {
                    issue(group.line,"无法解析 " + token);
                    continue;
                }
                apply(group.line,parts.first(),parts.value(1),parts.value(2).replace('_',' '));
            }
        } else {
            if (!group.text.trimmed().isEmpty()) issue(group.line,"存在子元素，文本列表会被忽略");
            for (int id : ids) {
                const auto &p = doc.elements.at(id);
                if (p.attributes.value("Remove").compare("true",Qt::CaseInsensitive)==0) {
                    state.remove(p.tag);
                    continue;
                }
                QString number = p.attributes.value("Number");
                QString display = p.text.isEmpty() ? p.attributes.value("Display") : p.text;
                for (int child : children.value(id)) {
                    const auto &item = doc.elements.at(child);
                    if (item.tag == "Number") number = item.text;
                    if (item.tag == "Display") display = item.text;
                }
                apply(p.line,p.tag,number,display);
            }
        }
        group.portSummary = state.values();
    }
    if (!doc.elements.isEmpty()) doc.elements.first().portSummary = state.values();
}

bool validField(const QString &kind, const QString &value)
{
    if (kind == "bool") return value.compare("true",Qt::CaseInsensitive)==0 ||
                               value.compare("false",Qt::CaseInsensitive)==0;
    if (kind == "number") {
        bool ok;
        auto n = value.toDouble(&ok);
        return ok && std::isfinite(n);
    }
    if (kind.startsWith("enum:")) {
        bool numeric;
        value.toLongLong(&numeric);
        return numeric || kind.mid(5).split('|').contains(value);
    }
    return true;
}
}

void PathfinderAdapter::resolve(GameIndex &index)
{
    const auto &defs = index.disk->definitions;
    for (auto [path,doc] : index.files.asKeyValueRange()) {
        if (doc.malformed) continue;
        if (doc.kind == ResourceKind::Computer) resolvePorts(doc,defs);
        for (auto &e : doc.elements) {
            if (doc.kind == ResourceKind::Extension && e.parent == 0 && e.tag == "StartingVisibleNodes") {
                for (const auto &id : visibleNodes(e.text)) {
                    const auto target = index.computers.value(id.toCaseFolded());
                    if (target.isEmpty()) doc.issues.append({e.line,"PF · 无法定位初始节点 " + id});
                    else {
                        e.links[id] = target;
                        index.callers.insert(target,path);
                    }
                }
            }
            if (e.plugin.isEmpty() && !(doc.kind == ResourceKind::Extension && e.tag == "Language")) continue;
            const auto d = defs.get(Definitions::scope(doc,e),e.tag,e.attributes.value("type"));
            auto check = [&](QString name,QString kind,QString value) {
                if (!validField(kind,value)) doc.issues.append({e.line,
                    QString("PF · %1 的 %2 不符合 %3，请核对插件或定义").arg(e.tag,name,kind)});
            };
            for (auto [name,value] : std::as_const(e.attributes).asKeyValueRange())
                check(name,d.attributes.value(name),value);
            if (!e.text.isEmpty()) check("正文",d.value,e.text);
        }
    }
}
}
