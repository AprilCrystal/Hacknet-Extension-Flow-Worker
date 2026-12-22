#include "VanillaAdapter.h"
#include "game/Text.h"
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <cmath>

namespace hefw::Content {
QStringList templates()
{
    return {"Computer", "Mission", "ConditionalActions", "Faction", "HackScript", "Theme", "Person", tr("空白文件")};
}

QString templateText(const QString &type, const QString &id)
{
    static const QMap<QString,QString> data{
        {"Computer", "<Computer id=\"%1\" name=\"%1\" security=\"2\" allowsDefaultBootModule=\"true\">\n    <ports>22</ports>\n    <portsForCrack val=\"1\" />\n</Computer>\n"},
        {"Mission", "<mission activeCheck=\"false\">\n    <goals></goals>\n    <nextMission>NONE</nextMission>\n    <email><sender>Operator</sender><subject>%1</subject><body></body><attachments/></email>\n</mission>\n"},
        {"ConditionalActions", "<ConditionalActions>\n    <Instantly></Instantly>\n</ConditionalActions>\n"},
        {"Faction", "<CustomFaction id=\"%1\" name=\"%1\" playerVal=\"0\">\n    <Action ValueRequired=\"1\"></Action>\n</CustomFaction>\n"},
        {"HackScript", "config [TARGET_COMP] [SOURCE_COMP] 0.2 $#%#$\n"},
        {"Theme", "<CustomTheme>\n    <themeLayout>blue</themeLayout>\n</CustomTheme>\n"},
        {"Person", "<Person id=\"%1\" handle=\"%1\" firstName=\"%1\" lastName=\"\" isMale=\"true\" />\n"}
    };
    return data.value(type).replace("%1",id.toHtmlEscaped());
}

QStringList entries(const QString &table, bool pf)
{
    static const QMap<QString,QStringList> options{
        {"HackScript", {"config [TARGET_COMP] [SOURCE_COMP] 0.2", "delay 1", "writel", "write", "write_silent",
            "writel_silent", "connect", "disconnect", "openPort", "delete", "reboot", "forkbomb", "systakeover",
            "clearTerminal","hideNetMap","hideRam","hideDisplay","hideTerminal","showNetMap","showRam","showTerminal",
            "showDisplay","stopMusic","startMusic","trackseq","instanttrace","flash","openCDTray","closeCDTray",
            "setAdminPass","makeFile"}}
    };
    return options.value(table);
}

GameResource script(const QString &path, const QString &source)
{
    static const QRegularExpression delimiter(R"( ?\$#%#\$\r?\n)");
    static const QRegularExpression spaces("\\s+");
    if (!source.contains("$#%#$") && !path.startsWith("HackScripts/",Qt::CaseInsensitive)
        && !path.startsWith("HackerScripts/",Qt::CaseInsensitive))
        return {};
    GameResource doc;
    doc.kind = ResourceKind::HackScript;
    doc.source = source;
    doc.digest = digest(source);
    doc.editable = true;
    GameElement root;
    root.customTable = root.tag = "HackScript";
    root.openEnd = root.begin = 0;
    root.end = root.closeBegin = source.size();
    doc.elements.append(root);
    int offset = 0, line = 1;
    double interval = 0.5;
    auto parts = delimiter.globalMatch(source);
    while (offset < source.size()) {
        const auto sep = parts.hasNext() ? parts.next() : QRegularExpressionMatch();
        const int end = sep.hasMatch() ? sep.capturedEnd() : source.size();
        const auto raw = source.mid(offset, (sep.hasMatch() ? sep.capturedStart() : end) - offset);
        const auto text = raw.trimmed();
        if (!text.isEmpty()) {
            const auto words = text.split(spaces, Qt::SkipEmptyParts);
            GameElement e;
            e.role = Role::Script;
            e.parent = 0;
            e.ordinal = doc.elements.size();
            e.begin = offset;
            e.openEnd = offset + raw.indexOf(text);
            e.closeBegin = e.openEnd + text.size();
            e.end = end;
            e.line = line + raw.first(e.openEnd-offset).count('\n');
            e.tag = words.first();
            e.text = text.mid(e.tag.size()).trimmed();
            double extra = 0;
            if (e.tag == "config" || e.tag == "delay") {
                bool ok;
                const double seconds = words.value(e.tag == "config" ? 3 : 1).toDouble(&ok);
                if (!ok || !std::isfinite(seconds) || seconds < 0)
                    doc.issues.append({e.line, "script.seconds-invalid", e.tag + tr(" 缺少有效的秒数")});
                else if (e.tag == "config") interval = seconds;
                else extra = seconds;
            }
            e.delay = interval + extra;
            doc.elements.append(e);
        }
        line += source.mid(offset, end-offset).count('\n');
        offset = end;
    }
    return doc;
}

void catalog(GameIndex &index)
{
    for (auto [path, doc] : index.files.asKeyValueRange()) {
        if (doc.elements.isEmpty()) continue;
        bool computer = doc.kind == ResourceKind::Computer;
        if (!computer && doc.kind != ResourceKind::Faction) continue;
        auto &objects = computer ? index.computers : index.factions;
        const auto &root = doc.elements.first();
        auto id = root.attributes.value("id").trimmed().toCaseFolded();
        if (id.isEmpty()) {
            doc.issues.append({root.line, "id.missing", tr("缺少 id，无法按 ID 定位")});
        } else if (objects.contains(id)) {
            doc.issues.append({root.line, "id.duplicate", tr("重复的 ID ") + id + " · " + objects.value(id)});
            objects[id].clear();
        } else objects.insert(id,path);
    }
}

void resolve(const GameIndex &index, GameResource &doc)
{
    const auto &names = index.disk->names;
    {
        for (auto &e : doc.elements) {
            auto link = [&](QString key, QString target) {
                if (target.isEmpty()) return;
                e.links[key] = target;
                doc.edges.append(target);
            };
            auto resource = [&](QString key, QString raw, bool directory = false) {
                if (raw.isEmpty()) return;
                auto clean = QDir::cleanPath(QDir::fromNativeSeparators(raw)).toCaseFolded();
                if (directory) {
                    int count = 0;
                    for (auto it = names.lowerBound(clean + "/"); it != names.end() && it.key().startsWith(clean + "/"); ++it)
                        if (QFileInfo(it.key()).path() == clean &&
                            (e.tag == "MarkovTextDaemon" ? (it.key().endsWith(".txt") || it.key().endsWith(".cs")) : it.key().endsWith(".xml"))) {
                            link(key + " · " + QFileInfo(it.value()).fileName(), it.value());
                            ++count;
                        }
                    if (!count) doc.issues.append({e.line, "resource.directory-empty", tr("目录中未找到匹配的资源 ") + raw});
                } else {
                    if (!names.contains(clean))
                        doc.issues.append({e.line, "resource.missing", tr("未找到资源 ") + raw});
                    link(key,names.value(clean));
                }
            };
            if (doc.kind == ResourceKind::Extension && e.parent == 0 && e.tag == "StartingVisibleNodes")
                for (const auto &id : PathfinderAdapter::visibleNodes(e.text)) {
                    const auto key = id.toCaseFolded();
                    // 玩家自己的计算机和邮件服务器由游戏创建。
                    if (index.computers.value(key).isEmpty() && key != "playercomp" && key != "jmail")
                        doc.issues.append({e.line,"node.initial-unresolved",tr("无法定位初始节点 ") + id});
                    link(id,index.computers.value(key));
                }
            if (e.role == Role::Script && e.tag == "config") {
                auto args = e.text.simplified().split(' ');
                for (int n : {0,1})
                    link(n ? "SourceComp" : "TargetComp", index.computers.value(args.value(n).toCaseFolded()));
            }
            for (auto [key,value] : e.attributes.asKeyValueRange()) {
                if (key == "DelayHost" || key == "SourceComp" || key == "TargetComp" || key == "DestComp" ||
                    key == "comp" || key == "target" || key == "Target") {
                    if (key == "target" && e.role == Role::Goal &&
                        index.disk->definitions.get("goals","goal",e.attributes.value("type")).attributes.value(key) == "text")
                        continue;
                    auto id = value.toCaseFolded();
                    link(key, index.computers.value(id));
                    if ((e.tag == "link" || e.tag == "dlink") && key == "target" && !e.links.contains(key))
                        doc.issues.append({e.line, "computer.unresolved", tr("未解析计算机引用 ") + value});
                }
            }
            if (doc.kind == ResourceKind::Computer) {
                auto attr = [&](QString key) { return e.attributes.value(key); };
                if (e.tag == "missionHubServer") resource("missionFolderPath",attr("missionFolderPath"),true);
                if (e.tag == "variableMissionListingServer") {
                    resource("articleFolderPath",attr("articleFolderPath"),true);
                    resource("iconPath",attr("iconPath"));
                }
                if (e.tag == "MarkovTextDaemon") resource("SourceFilesContentFolder",attr("SourceFilesContentFolder"),true);
                if (e.tag == "thread") resource("thread", e.text);
                if (e.tag == "addWebServer") resource("url",attr("url"));
                if (e.tag == "customthemefile") resource("themePath",attr("themePath"));
                for (const auto &key : {"logo","title","LogoImagePath"})
                    if (attr(key).endsWith(".png") || attr(key).endsWith(".jpg")) resource(key,attr(key));
            }
            if (e.tag == "AddThreadToMissionBoard")
                resource("ThreadFilepath",e.attributes.value("ThreadFilepath"));
            if (e.tag == "SwitchToTheme" && e.attributes.value("ThemePathOrName").endsWith(".xml"))
                resource("ThemePathOrName",e.attributes.value("ThemePathOrName"));
            if (e.role == Role::Command || e.tag == "RunFunction") {
                const auto cmd = e.role == Role::Command ? e.text : e.attributes.value("FunctionName");
                auto param = cmd.section(':',1);
                auto function = cmd.section(':',0,0);
                if (function == "setFaction" || function == "addRankFaction") {
                    e.expected = ResourceKind::Faction;
                    e.reference = param;
                    e.target = index.factions.value(param.toCaseFolded());
                    if (!e.target.isEmpty()) doc.edges.append(e.target);
                    else doc.issues.append({e.line, "faction.unresolved", tr("未解析阵营 ID ") + param});
                } else if (function == "playCustomSong" || function == "playCustomSongImmediatley")
                    resource("BGM", param.endsWith(".ogg") ? param : param + ".ogg");
                else if (function == "setHubServer" || function == "setAssetServer")
                    link(function,index.computers.value(param.toCaseFolded()));
            }
        }
    }
}
}
