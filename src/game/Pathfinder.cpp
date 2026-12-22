#include "VanillaAdapter.h"
#include <QCoreApplication>
#include <QDirIterator>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QProcess>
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
        if (path.first() == root)
            path.removeFirst();
        if (path.isEmpty())
            return; // Hooks on the document itself aren't new child tags.
        e.tag = path.takeLast();
        path.prepend(root == "ExtensionInfo" ? QString("extension") : root);
        e.table = path.join('.');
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

PfCatalog PfCatalog::scan(const QString &root)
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
        QProcess reader;
        reader.setWorkingDirectory(bin);
        reader.start(helper, {file});
        if (!reader.waitForStarted(2000) || !reader.waitForFinished(6000)) {
            reader.kill();
            reader.waitForFinished(1000);
            result.warnings << dll + " · 读取器无法启动或超时";
            continue;
        }
        const auto data = QJsonDocument::fromJson(reader.readAllStandardOutput()).object();
        if (reader.exitStatus() != QProcess::NormalExit || reader.exitCode() || data.isEmpty()) {
            result.warnings << dll + " · 非托管 DLL 或无法读取元数据";
            continue;
        }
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
            classify(e);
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
}
