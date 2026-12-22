#include "VanillaAdapter.h"
#include "preview/Simulation.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDirIterator>
#include <QFile>
#include <QRegularExpression>
#include <QSet>
#include <QStringConverter>
#include <QXmlStreamReader>
#include <tree_sitter/api.h>
#include <cmath>

namespace hefw {
extern "C" const TSLanguage *tree_sitter_xml();

QString digest(const QString &source)
{
    return QString::fromLatin1(QCryptographicHash::hash(source.toUtf8(), QCryptographicHash::Sha256).toHex());
}

// 紧贴条目的注释归该条目。隔了空行，或跟在上一条目同行末尾的注释留在原处。
int commentStart(const QString &s, int pos)
{
    int start = pos;
    while (true) {
        int gap = pos;
        while (gap && s[gap - 1].isSpace())
            --gap;
        const auto between = QStringView(s).mid(gap, pos - gap);
        if (between.count('\n') > 1 || gap < 3 || QStringView(s).mid(gap - 3, 3) != u"-->")
            break;
        const int open = s.lastIndexOf("<!--", gap - 3);
        if (open < 0)
            break;
        static const QRegularExpression comments("<!--.*?-->");
        const int line = s.lastIndexOf('\n', open) + 1;
        if (between.contains('\n') && !s.mid(line, open - line).remove(comments).trimmed().isEmpty())
            break;
        start = pos = open;
    }
    return start;
}

namespace {
struct Comment { int begin, end, parent; };

// 去掉分隔用的装饰符号。
QString plain(const QString &source, const Comment &c)
{
    static const QRegularExpression edge(R"(^[\s\-=*#~_]+|[\s\-=*#~_]+$)");
    return source.mid(c.begin + 4, c.end - c.begin - 7).remove(edge);
}

void attachComments(GameResource &doc, const QList<Comment> &comments)
{
    if (comments.isEmpty() || doc.elements.isEmpty())
        return;
    auto append = [](QString &to, const QString &text) {
        if (!text.isEmpty())
            to += (to.isEmpty() ? QString() : QString("\n")) + text;
    };
    QList<bool> owned(comments.size(), false);
    for (auto &e : doc.elements) {
        const int start = commentStart(doc.source, e.begin);
        if (start == e.begin)
            continue;
        auto it = std::lower_bound(comments.cbegin(), comments.cend(), start, [](const Comment &c, int at) { return c.begin < at; });
        for (; it != comments.cend() && it->begin < e.begin; ++it) {
            owned[it - comments.cbegin()] = true;
            append(e.note, plain(doc.source, *it));
        }
    }
    for (int i = 0; i < comments.size(); ++i)
        if (!owned.at(i))
            append(doc.elements[qMax(0, comments.at(i).parent)].groupNote, plain(doc.source, comments.at(i)));
}

// 用语法树的原始范围对齐语义元素，范围以 QString 的 UTF-16 单元表示。
bool attachRanges(GameResource &doc)
{
    const auto bytes = doc.source.toUtf8();
    std::unique_ptr<TSParser, decltype(&ts_parser_delete)> parser(ts_parser_new(), ts_parser_delete);
    if (!ts_parser_set_language(parser.get(), tree_sitter_xml()))
        return false;
    std::unique_ptr<TSTree, decltype(&ts_tree_delete)> tree(
        ts_parser_parse_string(parser.get(), nullptr, bytes.constData(), bytes.size()), ts_tree_delete);
    if (!tree || ts_node_has_error(ts_tree_root_node(tree.get())))
        return false;
    auto cursor = ts_tree_cursor_new(ts_tree_root_node(tree.get()));
    int next = 0, offset = 0, position = 0;
    QList<int> stack;
    QList<Comment> comments;
    auto advance = [&](int target) {
        while (offset < target) {
            auto c = static_cast<unsigned char>(bytes[offset++]);
            if ((c & 0xc0) != 0x80)
                position += c >= 0xf0 ? 2 : 1;
        }
        return position;
    };
    bool ok = true;
    for (;;) {
        auto node = ts_tree_cursor_current_node(&cursor);
        const QByteArrayView kind(ts_node_type(node));
        if (kind == "Comment") {
            const int from = advance(ts_node_start_byte(node));
            comments.append({from, advance(ts_node_end_byte(node)), stack.isEmpty() ? -1 : stack.last()});
        } else if (kind == "STag" || kind == "EmptyElemTag") {
            if (next >= doc.elements.size()) { ok = false; break; }
            auto &e = doc.elements[next];
            e.begin = advance(ts_node_start_byte(node));
            e.openEnd = advance(ts_node_end_byte(node));
            if (doc.source.mid(e.begin + 1, e.tag.size()) != e.tag) { ok = false; break; }
            if (kind == "STag")
                stack.append(next);
            else
                e.closeBegin = e.end = e.openEnd;
            ++next;
        } else if (kind == "ETag") {
            if (stack.isEmpty()) { ok = false; break; }
            auto &e = doc.elements[stack.takeLast()];
            e.closeBegin = advance(ts_node_start_byte(node));
            e.end = advance(ts_node_end_byte(node));
        }
        if (ts_tree_cursor_goto_first_child(&cursor))
            continue;
        while (!ts_tree_cursor_goto_next_sibling(&cursor)) {
            if (!ts_tree_cursor_goto_parent(&cursor)) {
                ts_tree_cursor_delete(&cursor);
                ok = ok && next == doc.elements.size() && stack.isEmpty();
                if (ok)
                    attachComments(doc, comments);
                return ok;
            }
        }
    }
    ts_tree_cursor_delete(&cursor);
    return false;
}
QString tr(const char *text)
{
    return QCoreApplication::translate("VanillaAdapter", text);
}

const QSet<QString> kConditions{"OnAdminGained", "OnConnect", "HasFlags", "Instantly", "OnDisconnect"};
const QSet<QString> kActions{
    "LoadMission", "RunFunction", "AddAsset", "AddMissionToHubServer", "RemoveMissionFromHubServer",
    "AddThreadToMissionBoard", "AddIRCMessage", "AddConditionalActions", "CopyAsset", "CrashComputer",
    "DeleteFile", "LaunchHackScript", "SwitchToTheme", "StartScreenBleedEffect", "CancelScreenBleedEffect",
    "AppendToFile", "KillExe", "ChangeAlertIcon", "HideNode", "GivePlayerUserAccount", "ChangeIP",
    "ChangeNetmapSortMethod", "SaveGame", "HideAllNodes", "ShowNode", "SetLock"
};

void command(GameElement &element, const QString &name)
{
    if (name.startsWith("loadConditionalActions:")) {
        element.reference = name.mid(name.indexOf(':') + 1);
        element.expected = ResourceKind::Actions;
    }
}

void action(GameResource &doc, GameElement &e, bool pf)
{
    e.role = Role::Action;
    if (!kActions.contains(e.tag) && e.plugin.isEmpty())
        doc.issues.append({e.line, "action.unknown", (pf ? tr("PF 未静态识别动作 %1") : tr("原版未注册动作 %1")).arg(e.tag)});
    if (e.attributes.contains("Delay")) {
        bool ok;
        e.delay = e.attributes.value("Delay").toDouble(&ok);
        if (!ok || !std::isfinite(e.delay))
            doc.issues.append({e.line, "delay.invalid", tr("Delay 不是有效数字")});
    }
    static const QSet<QString> decorated{"LoadMission","AddAsset","AddMissionToHubServer",
        "RemoveMissionFromHubServer","AddThreadToMissionBoard","CopyAsset"};
    const bool needsHost = e.plugin.isEmpty() ? decorated.contains(e.tag) : e.delayableMod;
    if (pf && needsHost && e.delay != 0 && !e.attributes.contains("DelayHost")) {
        doc.issues.append({e.line, "delay.host-missing", tr("PF · %1 缺少 DelayHost，游戏将忽略 Delay").arg(e.tag)});
        e.delay = 0;
    }
    if (!e.plugin.isEmpty()) return;
    if (e.tag == "RunFunction")
        command(e, e.attributes.value("FunctionName"));
    else if (e.tag == "LoadMission" || e.tag == "AddMissionToHubServer" || e.tag == "RemoveMissionFromHubServer") {
        e.reference = e.attributes.value(e.tag == "LoadMission" ? "MissionName" : "MissionFilepath");
        e.expected = ResourceKind::Mission;
    } else if (e.tag == "LaunchHackScript") {
        e.reference = e.attributes.value("Filepath");
        e.expected = ResourceKind::HackScript;
    } else if (e.tag == "AddConditionalActions") {
        e.reference = e.attributes.value("Filepath");
        e.expected = ResourceKind::Actions;
    } else if (e.tag == "StartScreenBleedEffect" && !e.attributes.value("CompleteAction").isEmpty()) {
        e.reference = e.attributes.value("CompleteAction");
        e.expected = ResourceKind::Actions;
    }
}

void interpret(GameResource &doc, const PfCatalog *mods)
{
    QSet<QString> fields;
    QStringList scopes;
    for (auto &e : doc.elements) {
        if (mods) {
            QString scope;
            if (e.parent < 0) {
                scope = doc.kind == ResourceKind::Extension ? QString("extension") : e.tag;
            } else {
                const auto &parent = doc.elements.at(e.parent);
                auto table = scopes.at(e.parent);
                if (parent.role == Role::Condition || parent.role == Role::Trigger)
                    table = "actions";
                if (table == "mission.goals" || table == "mission.email.attachments" || table == "mission.branchMissions")
                    table = table.section('.',-1);
                auto name = (table == "goals" && e.tag == "goal") || (table == "Computer" && e.tag == "admin")
                    ? e.attributes.value("type") : e.tag;
                if (table == "Computer" && e.tag == "file" && !e.text.isEmpty()) {
                    table = "executable";
                    name = e.text;
                }
                if (const auto *def = mods->find(table, name)) {
                    e.plugin = def->dll + " · " + def->type;
                    e.customFields = def->fields;
                    e.contentField = def->content;
                    e.delayableMod = def->delayable;
                }
                scope = scopes.at(e.parent) + "." + e.tag;
            }
            scopes.append(scope);
            if (scope == "Computer" || scope == "Computer.PFPorts" ||
                (e.parent >= 0 && mods->lookup.lowerBound(scope + "|") != mods->lookup.end() &&
                 mods->lookup.lowerBound(scope + "|").key().startsWith(scope + "|")))
                e.customTable = scope;
        }
        if (e.parent < 0)
            continue;
        const auto &parent = doc.elements.at(e.parent);
        if (e.parent == 0)
            fields.insert(e.tag);
        if (doc.kind == ResourceKind::Computer) {
            if (e.parent == 0) {
                static const QSet<QString> hosts{"IRCDaemon","DHSDaemon","messageBoard","eosDevice","Memory","memoryDumpFile","mailServer"};
                if (hosts.contains(e.tag))
                    e.customTable = "Computer." + e.tag;
                if ((mods && (e.tag == "FastActionHost" || e.tag == "PorthackHeart")) || e.tag.endsWith("Daemon") || e.tag.endsWith("Server") || e.tag == "messageBoard" || !e.plugin.isEmpty())
                    e.role = Role::Daemon;
                if (e.tag == "CreditsDaemon" || e.tag == "DLCCredits") {
                    e.reference = e.attributes.value("ConditionalActionSetToRunOnButtonPressPath");
                    if (!e.reference.isEmpty()) e.expected = ResourceKind::Actions;
                }
            }
        } else if (doc.kind == ResourceKind::Faction && doc.elements.first().tag == "CustomFaction") {
            if (e.parent == 0) {
                e.role = Role::Trigger;
                e.customTable = "actions";
                bool ok;
                e.attributes.value("ValueRequired").toInt(&ok);
                if (!ok) doc.issues.append({e.line, "trigger.value-invalid", tr("阵营触发器缺少有效的 ValueRequired")});
            } else if (parent.role == Role::Trigger) {
                action(doc, e, mods != nullptr);
            }
        } else if (doc.kind == ResourceKind::Extension && e.parent == 0) {
            if (e.tag == "Name" && e.text.trimmed().isEmpty())
                doc.issues.append({e.line, "extension.name-missing", tr("扩展名称为空")});
            if (e.tag == "StartingMission" || e.tag == "StartingActions" || e.tag == "ActionsToRunOnSequencerStart") {
                e.role = Role::Entry;
                if (e.text != "NONE" || e.tag == "ActionsToRunOnSequencerStart") {
                    e.reference = e.text;
                    e.expected = e.tag == "StartingMission" ? ResourceKind::Mission : ResourceKind::Actions;
                }
            } else if (e.tag == "Faction") {
                e.expected = ResourceKind::Faction;
                e.reference = e.text;
            }
        } else if (doc.kind == ResourceKind::Mission) {
            if (e.parent == 0 && e.tag == "nextMission") {
                e.role = Role::Next;
                if (mods && e.text.isEmpty()) e.text = "NONE";
                if (e.text != "NONE") {
                    e.expected = ResourceKind::Mission;
                    e.reference = e.text;
                }
            } else if (parent.tag == "branchMissions" && e.tag == "branch") {
                e.role = Role::Branch;
                e.reference = e.text;
                e.expected = ResourceKind::Mission;
            } else if (e.parent == 0 && (e.tag == "missionStart" || e.tag == "missionEnd")) {
                e.role = Role::Command;
                if (mods && e.text.isEmpty())
                    doc.issues.append({e.line, "mission.function-missing", tr("PF · %1 缺少任务函数").arg(e.tag)});
                command(e, e.text);
            } else if (parent.tag == "goals" && e.tag == "goal") {
                e.role = Role::Goal;
                if (e.attributes.value("type").isEmpty())
                    doc.issues.append({e.line, "goal.type-missing", tr("任务目标缺少 type")});
            } else if (parent.tag == "email") {
                e.role = Role::Mail;
                fields.insert("email/" + e.tag);
            }
        } else if (doc.kind == ResourceKind::Actions) {
            if (e.parent == 0) {
                e.role = Role::Condition;
                if (!kConditions.contains(e.tag) && e.plugin.isEmpty() && !(mods && e.tag == "DoesNotHaveFlags"))
                    doc.issues.append({e.line, "condition.unknown", (mods ? tr("PF 未静态识别条件 %1") : tr("原版未注册条件 %1")).arg(e.tag)});
            } else if (parent.role == Role::Condition) {
                action(doc, e, mods != nullptr);
            }
        }
        if (e.expected != ResourceKind::Other && e.reference.trimmed().isEmpty())
            doc.issues.append({e.line, "reference.empty", tr("%1 缺少引用路径").arg(e.tag)});
    }
    QStringList required;
    if (doc.kind == ResourceKind::Extension)
        required = {"Name"};
    if (!mods && doc.kind == ResourceKind::Mission)
        required = {"goals", "nextMission", "email/sender", "email/subject", "email/body", "email/attachments"};
    for (const auto &field : required)
        if (!fields.contains(field))
            doc.issues.append({1, doc.kind == ResourceKind::Extension ? "extension.name-missing" : "field.missing",
                               tr("缺少 %1").arg(field)});
}
}

GameResource VanillaAdapter::parse(const QString &path, const QString &source, const PfCatalog *mods)
{
    GameResource result;
    QXmlStreamReader xml(source);
    QList<int> stack;
    const bool entry = path.compare("ExtensionInfo.xml", Qt::CaseInsensitive) == 0;
    if (entry)
        result.kind = ResourceKind::Extension;
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement()) {
            GameElement element;
            element.tag = xml.qualifiedName().toString();
            if (stack.isEmpty() && !entry) {
                if (element.tag == "mission")
                    result.kind = ResourceKind::Mission;
                else if (element.tag == "ConditionalActions")
                    result.kind = ResourceKind::Actions;
                else if (element.tag == "Computer") {
                    result.kind = ResourceKind::Computer;
                    element.customTable = "Computer";
                } else if (element.tag == "Faction" || element.tag == "CustomFaction" ||
                           element.tag == "HubFaction" || element.tag == "EntropyFaction") {
                    result.kind = ResourceKind::Faction;
                    if (element.tag == "CustomFaction") element.customTable = "CustomFaction";
                } else if (element.tag == "CustomTheme")
                    result.kind = ResourceKind::Theme;
                else if (element.tag == "Person" || element.tag == "person")
                    result.kind = ResourceKind::Person;
                else
                    return {};
            }
            element.line = xml.lineNumber();
            element.ordinal = result.elements.size();
            element.parent = stack.isEmpty() ? -1 : stack.last();
            for (const auto &attr : xml.attributes())
                element.attributes.insert(attr.qualifiedName().toString(), attr.value().toString());
            stack.append(result.elements.size());
            result.elements.append(std::move(element));
        } else if (xml.isCharacters() && !stack.isEmpty() && !xml.isWhitespace()) {
            result.elements[stack.last()].text += xml.text();
        } else if (xml.isEndElement() && !stack.isEmpty()) {
            stack.removeLast();
        }
    }
    if (xml.hasError()) {
        result.malformed = true;
        result.elements.clear();
        result.issues.append({int(xml.lineNumber()), "xml.syntax", tr("XML 语法错误，暂停语义解析")});
    } else {
        interpret(result, mods);
        result.source = source;
        result.digest = digest(source);
        result.editable = attachRanges(result);
    }
    return result;
}

static std::shared_ptr<const ProjectSnapshot> readProject(const QString &root, bool pf, const ProjectSnapshot *previous,
                                                          const QString &definitionRoot)
{
    auto disk = std::make_shared<ProjectSnapshot>();
    disk->pathfinder = pf;
    if (pf)
        disk->mods = PfCatalog::scan(root,previous ? &previous->mods : nullptr);
    const bool reuse = previous && previous->mods.entries == disk->mods.entries;
    disk->definitions.load(definitionRoot, *disk);
    const QDir base(root);
    QDirIterator it(root, QDir::Files | QDir::NoSymLinks, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const auto absolute = it.next();
        const auto path = base.relativeFilePath(absolute);
        if (path.startsWith(".hefw/",Qt::CaseInsensitive)) continue;
        disk->names.insert(path.toCaseFolded(), path);
        const bool xml = path.endsWith(".xml", Qt::CaseInsensitive);
        if (!xml && !path.endsWith(".txt", Qt::CaseInsensitive))
            continue;
        QFile file(absolute);
        if (it.fileInfo().size() > 16 * 1024 * 1024) {
            disk->unread.insert(path, tr("超过 16 MiB"));
            continue;
        }
        if (!file.open(QIODevice::ReadOnly)) {
            disk->unread.insert(path, tr("无法读取：%1").arg(file.errorString()));
            continue;
        }
        const auto bytes = file.readAll();
        QStringDecoder decoder(QStringConverter::encodingForData(bytes).value_or(QStringConverter::Utf8),
                               QStringConverter::Flag::Stateless);
        QString source = decoder.decode(bytes);
        if (decoder.hasError()) {
            disk->unread.insert(path, tr("不是有效的 UTF-8 或带 BOM 的 Unicode 文本"));
            continue;
        }
        if (reuse) {
            const auto old = previous->parsed.constFind(path);
            if (old != previous->parsed.cend() && !old->malformed && old->source == source) {
                disk->parsed.insert(path,*old);
                ++disk->reused;
                continue;
            }
        }
        auto doc = xml ? VanillaAdapter::parse(path, source, pf ? &disk->mods : nullptr) : Content::script(path, source);
        if (doc.kind != ResourceKind::Other)
            disk->parsed.insert(path, std::move(doc));
    }
    return disk;
}

namespace {
// 只登记边，不递归展开。共享引用和循环调用均保留。
void connectReferences(const GameIndex &index, GameResource &doc)
{
    const auto &names = index.disk->names;
    for (auto &e : doc.elements) {
        if (!e.target.isEmpty() || e.reference.isEmpty() || (e.expected == ResourceKind::Faction && e.tag != "Faction"))
            continue;
        const auto target = QDir::cleanPath(QDir::fromNativeSeparators(e.reference));
        if (target == ".." || target.startsWith("../") || QDir::isAbsolutePath(target)) {
            doc.issues.append({e.line, "reference.outside", tr("引用超出扩展目录：%1").arg(e.reference)});
            continue;
        }
        const auto actual = names.value(target.toCaseFolded());
        if (actual.isEmpty()) {
            doc.issues.append({e.line, "reference.missing", tr("未找到引用：%1").arg(e.reference)});
            continue;
        }
        e.target = actual;
        doc.edges.append(actual);
        const auto found = index.files.constFind(actual);
        if (e.expected == ResourceKind::Other || (found != index.files.cend() && found->kind == e.expected))
            continue;
        const auto reason = found == index.files.cend() ? index.disk->unread.value(actual) : QString();
        if (!reason.isEmpty())
            doc.issues.append({e.line, "reference.unchecked", tr("无法检查引用：%1，%2").arg(actual, reason)});
        else if (found == index.files.cend() || !found->malformed)
            doc.issues.append({e.line, "reference.type", tr("引用类型不符：%1").arg(actual)});
        else
            doc.issues.append({e.line, "reference.malformed", tr("引用的文件有语法错误：%1").arg(actual)});
    }
}

// 分析单个文件。只读取其他文件的类型、是否有语法错误和 ID，不依赖它们的分析结果。
void analyse(const GameIndex &index, const QString &path, GameResource &doc)
{
    Content::resolve(index, doc);
    if (index.disk->pathfinder) PathfinderAdapter::resolve(index, doc);
    connectReferences(index, doc);
    indexDefinitions(index, path, doc);
    diagnose(index, path, doc);
}

// 其他文件会用到的部分。这些内容不变时，修改一个文件不影响其他文件的分析结果。
bool alike(const GameResource &a, const GameResource &b)
{
    if (a.kind != b.kind || a.malformed != b.malformed || a.elements.isEmpty() != b.elements.isEmpty()) return false;
    if (a.elements.isEmpty() || (a.kind != ResourceKind::Computer && a.kind != ResourceKind::Faction)) return true;
    return a.elements.first().attributes.value("id") == b.elements.first().attributes.value("id");
}

// 沿用上次的分析结果，只处理内容变化的文件。index.files 传入时为未分析的内容，不满足条件时保持原样。
bool reuse(GameIndex &index, const GameIndex &previous)
{
    if (previous.disk != index.disk || previous.files.size() != index.files.size()) return false;
    QStringList changed;
    auto old = previous.files.cbegin();
    for (auto it = index.files.cbegin(); it != index.files.cend(); ++it, ++old) {
        if (it.key() != old.key()) return false;
        if (!it->malformed && !old->malformed && it->kind == old->kind && it->digest == old->digest) continue;
        if (!alike(it.value(), old.value())) return false;
        changed.append(it.key());
    }
    auto fresh = std::exchange(index.files, previous.files);
    index.computers = previous.computers;
    index.factions = previous.factions;
    index.callers = previous.callers;
    for (const auto &path : std::as_const(changed)) {
        auto &doc = index.files[path];
        // 计算机和阵营的 ID 检查结果取决于载入顺序，内容未变，直接带入。
        QList<GameIssue> ids;
        for (const auto &issue : std::as_const(doc.issues))
            if (issue.code == "id.missing" || issue.code == "id.duplicate") ids.append(issue);
        for (const auto &target : std::as_const(doc.edges)) {
            auto [at, end] = index.callers.equal_range(target);
            while (at != end && at.value() != path) ++at;
            if (at != end) index.callers.erase(at);
        }
        doc = fresh.take(path);
        for (auto &issue : ids) {
            issue.line = doc.elements.isEmpty() ? 1 : doc.elements.first().line;
            doc.issues.append(issue);
        }
    }
    for (const auto &path : std::as_const(changed)) {
        auto doc = index.files.value(path);
        analyse(index, path, doc);
        for (const auto &target : std::as_const(doc.edges)) {
            auto [at, end] = index.callers.equal_range(target);
            while (at != end && at.value() < path) ++at;
            index.callers.insert(at, target, path);
        }
        index.files.insert(path, std::move(doc));
    }
    return true;
}
}

GameIndex VanillaAdapter::scan(const QString &root, const QMap<QString, QByteArray> &buffers,
                               std::shared_ptr<const ProjectSnapshot> disk, bool pf, bool refresh,
                               const QString &definitionRoot, const GameIndex *previous)
{
    GameIndex index;
    if (root.isEmpty())
        return index;
    if (disk && disk->pathfinder != pf) disk.reset();
    index.disk = disk && !refresh ? disk : readProject(root, pf, disk.get(), definitionRoot.isEmpty() ? root : definitionRoot);
    index.files = index.disk->parsed;
    const auto &names = index.disk->names;
    for (const auto &[key, bytes] : buffers.asKeyValueRange()) {
        const auto path = names.value(key);
        if (path.isEmpty())
            continue;
        const auto original = index.disk->parsed.constFind(path);
        if (original != index.disk->parsed.cend() && !original->malformed && original->source.toUtf8() == bytes)
            continue;
        auto doc = path.endsWith(".txt", Qt::CaseInsensitive)
            ? Content::script(path, QString::fromUtf8(bytes))
            : parse(path, QString::fromUtf8(bytes), pf ? &index.disk->mods : nullptr);
        if (doc.kind != ResourceKind::Other)
            index.files.insert(path, std::move(doc));
        else
            index.files.remove(path);
    }
    // A one-command file can have no delimiter and may live outside HackScripts/.
    QSet<QString> scripts;
    for (const auto &doc : std::as_const(index.files))
        for (const auto &e : doc.elements)
            if (e.expected == ResourceKind::HackScript) {
                auto path = names.value(QDir::cleanPath(QDir::fromNativeSeparators(e.reference)).toCaseFolded());
                if (!path.isEmpty() && !index.files.contains(path) && path.endsWith(".txt",Qt::CaseInsensitive))
                    scripts.insert(path);
            }
    for (const auto &path : scripts) {
        const auto key = path.toCaseFolded();
        QFile file(QDir(root).filePath(path));
        if (!buffers.contains(key) && (file.size() > 16*1024*1024 || !file.open(QIODevice::ReadOnly))) continue;
        auto bytes = buffers.contains(key) ? buffers.value(key) : file.readAll();
        QStringDecoder decoder(QStringConverter::encodingForData(bytes).value_or(QStringConverter::Utf8),
                               QStringConverter::Flag::Stateless);
        QString text = decoder.decode(bytes);
        if (!decoder.hasError())
            index.files.insert(path,Content::script("HackScripts/" + path,text));
    }
    if (!previous || refresh || !reuse(index, *previous)) {
        Content::catalog(index);
        for (auto [path, doc] : index.files.asKeyValueRange())
            analyse(index, path, doc);
        // 倒序插入，同一目标的引用按路径升序排列。
        for (auto it = index.files.cend(); it != index.files.cbegin();) {
            --it;
            for (const auto &target : it->edges) index.callers.insert(target, it.key());
        }
    }
    for (auto [path, reason] : index.disk->unread.asKeyValueRange())
        if (path.endsWith(".xml", Qt::CaseInsensitive) && !buffers.contains(path.toCaseFolded()))
            index.reports.append({path, 1, "file.unchecked", tr("未检查此文件：%1").arg(reason)});
    for (const auto &message : index.disk->definitions.warnings)
        index.reports.append({{}, 1, "definitions.invalid", tr("定义库 · ") + message});
    for (const auto &doc : std::as_const(index.files)) index.reports += doc.gaps;
    diagnose(index);
    return index;
}

bool isError(const QString &code)
{
    static const QSet<QString> errors{
        "xml.syntax", "delay.invalid", "delay.negative", "extension.name-missing", "extension.faction-missing",
        "reference.outside", "reference.type", "reference.malformed", "theme.missing", "id.ambiguous",
        "nodes.no-computer", "message.empty", "function.missing", "condition.target-missing"
    };
    return errors.contains(code);
}

QList<GameIndex::Report> GameIndex::findings() const
{
    QList<Report> result;
    for (auto [path, doc] : files.asKeyValueRange())
        for (const auto &issue : doc.issues)
            result.append({path, issue.line, issue.code, issue.message});
    return result + reports;
}
}
