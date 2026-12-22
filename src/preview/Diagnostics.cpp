#include "Simulation.h"
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>

namespace hefw {
void diagnose(GameIndex &index)
{
    const bool pf = index.disk && index.disk->pathfinder;
    const auto &names = index.disk->names;
    QMap<QString,QStringList> instant;
    QMap<QString,int> color;
    QSet<QString> scriptCommands;
    for (const auto &cmd : Content::entries("HackScript",pf))
        scriptCommands.insert(cmd.section(' ',0,0));
    auto report = [&](QString path, int line, QString text, bool error = false) {
        index.reports.append({path,line,text,error});
    };
    for (const auto &message : index.disk->mods.warnings) {
        auto path = message.section(" · ",0,0);
        report(names.value(path.toCaseFolded()),1,"PF · " + message);
    }
    for (const auto &path : names) {
        if (!path.startsWith("Nodes/",Qt::CaseInsensitive) || !path.endsWith(".xml",Qt::CaseInsensitive)) continue;
        if (!path.endsWith(".xml") && !pf)
            report(path,1,"原版 Nodes 扫描要求小写 .xml 后缀");
        const auto it = index.files.constFind(path);
        if (it == index.files.cend() || (!it->malformed && it->kind != ResourceKind::Computer))
            report(path,1,"Nodes 目录内未识别到 Computer 根元素",true);
    }

    for (auto [path,doc] : std::as_const(index.files).asKeyValueRange()) {
        if (doc.malformed || doc.elements.isEmpty()) continue;
        const auto &root = doc.elements.first();
        if (doc.kind == ResourceKind::Computer && !path.startsWith("Nodes/",Qt::CaseInsensitive))
            report(path,1,"计算机在 Nodes 之外，常规节点扫描可能跳过");
        const auto &objects = doc.kind == ResourceKind::Computer ? index.computers : index.factions;
        const auto id = root.attributes.value("id").toCaseFolded();
        if ((doc.kind == ResourceKind::Computer || doc.kind == ResourceKind::Faction) &&
            objects.contains(id) && objects.value(id).isEmpty())
            report(path,root.line,"ID 不唯一，无法可靠定位 · " + id,true);
        for (const auto &e : doc.elements) {
            const auto &a = e.attributes;
            auto fail = [&](QString why){report(path,e.line,e.tag + " · " + why,true);};
            auto warn = [&](QString why){report(path,e.line,e.tag + " · " + why);};
            // SAAddIRCMessage.Trigger accepts signed time offsets for log timestamps.
            if (e.delay < 0 && e.tag != "AddIRCMessage" && e.plugin.isEmpty()) fail("延迟不能为负数");
            if (e.role == Role::Script && !scriptCommands.contains(e.tag))
                warn("未识别的 HackScript 指令");
            if (e.role == Role::Trigger && e.parent == 0 && e.tag != "Action" && !pf)
                warn("非标准阵营触发器名称");
            if (e.tag == "Faction" && e.parent == 0 && doc.kind == ResourceKind::Extension && e.text.isEmpty())
                fail("缺少阵营文件");
            if (e.tag == "StartingTheme" && e.text.endsWith(".xml",Qt::CaseInsensitive)
                && !names.contains(QDir::cleanPath(e.text).toCaseFolded()))
                fail("未找到主题 " + e.text);
            if (!e.plugin.isEmpty()) {
                // XMLStorage tells us field names, not which fields are mandatory.
                for (const auto &key : a.keys())
                    for (const auto &field : e.customFields)
                        if (key != field && !key.compare(field,Qt::CaseInsensitive))
                            warn("字段大小写与 DLL 声明不同 · " + key + " → " + field);
            } else {
                if (e.role == Role::Action && e.tag == "AddIRCMessage" && e.text.trimmed().isEmpty())
                    fail("消息内容为空");
                if (e.role == Role::Action && e.tag == "RunFunction" && a.value("FunctionName").trimmed().isEmpty())
                    fail("缺少 FunctionName");
                if (e.role == Role::Condition && e.tag == "HasFlags" && a.contains("Flags") && !a.contains("requiredFlags"))
                    warn("应使用 requiredFlags，游戏可能忽略 Flags");
                if (e.role == Role::Condition && (e.tag == "OnConnect" || e.tag == "OnAdminGained") && a.value("target").isEmpty())
                    fail("缺少目标 target");
                if (e.tag == "post" && doc.kind == ResourceKind::Computer && a.value("user").isEmpty())
                    warn("未指定消息发送者 user");
                if (e.tag == "AddConditionalActions" && e.delay == 0 && !e.target.isEmpty() && e.parent >= 0 &&
                    doc.elements.at(e.parent).tag == "Instantly" && !doc.elements.at(e.parent).attributes.contains("needsMissionComplete"))
                    instant[path].append(e.target);
            }
            if (!index.computers.isEmpty()) {
                for (const QString key : {"DelayHost","TargetComp","SourceComp","DestComp","target","Target","comp"}) {
                    if (!a.contains(key) || e.links.contains(key) || e.tag == "link" || e.tag == "dlink") continue;
                    if (key == "target" && e.role == Role::Goal &&
                        index.disk->definitions.get("goals","goal",a.value("type")).attributes.value(key) == "text") continue;
                    const auto v = a.value(key).trimmed();
                    if (v.isEmpty() || v.startsWith('#') || v.startsWith('[') || v.contains('.') ||
                        v.toLower() == "playercomp" || v.toLower() == "player" || v == "NONE") continue;
                    if (e.role == Role::Action || e.role == Role::Condition || e.role == Role::Goal)
                        warn("未解析节点 " + key + " = " + v);
                }
            }
        }
    }
    // Iterative DFS, including files outside the main mission chain.
    for (const auto &path : instant.keys()) {
        if (color.value(path)) continue;
        QList<QPair<QString,int>> stack{{path,0}};
        while (!stack.isEmpty()) {
            auto &frame = stack.last();
            const auto src = frame.first;
            color[src] = 1;
            const auto it = instant.constFind(src);
            if (it == instant.cend() || frame.second == it->size()) {
                color[src] = 2;
                stack.removeLast();
                continue;
            }
            const auto dst = it->at(frame.second++);
            if (color.value(dst) == 0) stack.append({dst,0});
            else if (color.value(dst) == 1) {
                for (const auto &e : index.files.constFind(src)->elements)
                    if (e.target == dst && e.delay == 0) {
                        report(src,e.line,"即时动作循环 · " + dst + "，请检查触发条件");
                        break;
                    }
            }
        }
    }
}
}
