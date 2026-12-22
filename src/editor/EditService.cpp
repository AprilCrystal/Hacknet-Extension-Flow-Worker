#include "EditService.h"

#include <QCoreApplication>
#include <QRegularExpression>
#include <QXmlStreamReader>

namespace hefw {
namespace {
QString tr(const char *s) { return QCoreApplication::translate("EditService", s); }
Change failure(const char *s) { return {{}, tr(s)}; }

int withComment(const QString &s, int pos)
{
    int start = pos;
    while (pos > 0) {
        while (pos && s[pos - 1].isSpace())
            --pos;
        if (pos < 3 || s.mid(pos - 3, 3) != "-->")
            break;
        int open = s.lastIndexOf("<!--", pos - 3);
        if (open < 0)
            break;
        start = pos = open;
    }
    return start;
}

QString indent(const QString &s, int pos)
{
    int begin = s.lastIndexOf('\n', pos) + 1;
    auto prefix = s.mid(begin, pos - begin);
    return prefix.trimmed().isEmpty() ? prefix : QString();
}

QString escaped(QString text, QChar quote = {})
{
    text.replace('&', "&amp;").replace('<', "&lt;").replace('>', "&gt;").replace('\r', "&#13;");
    if (!quote.isNull()) {
        text.replace(quote, quote == '"' ? "&quot;" : "&apos;");
        text.replace('\n', "&#10;").replace('\t', "&#9;");
    }
    return text;
}
}

const GameResource *EditService::document(const QString &path) const
{
    auto it = m_index.files.constFind(path);
    return it == m_index.files.cend() || !it->editable ? nullptr : &it.value();
}

const GameElement *EditService::element(const ElementRef &ref) const
{
    auto *doc = document(ref.path);
    return doc && ref.id >= 0 && ref.id < doc->elements.size() ? &doc->elements.at(ref.id) : nullptr;
}

QString EditService::tableType(const ElementRef &ref) const
{
    const auto *e = element(ref);
    if (!e)
        return {};
    if (!e->customTable.isEmpty())
        return e->customTable;
    if (e->role == Role::Condition)
        return "actions";
    if (e->tag == "ConditionalActions" || e->tag == "goals" || e->tag == "branchMissions" ||
        e->tag == "attachments" || e->tag == "mission")
        return e->tag;
    if (!ref.id && document(ref.path)->kind == ResourceKind::Extension)
        return "extension";
    return {};
}

Change EditService::field(ElementRef ref, QString key, QString value, bool remove) const
{
    auto *e = element(ref);
    if (!e)
        return failure("元素已失效，请等待重新解析。");
    auto text = document(ref.path)->source;
    if (document(ref.path)->kind == ResourceKind::HackScript) {
        if (e->role != Role::Script || !key.isEmpty() || remove || value.trimmed().isEmpty() || value.contains("$#%#$"))
            return failure("请填写单条脚本指令，不包含分隔符。");
        text.replace(e->openEnd, e->closeBegin - e->openEnd, value.trimmed());
        return {{{ref.path, text}}, {}};
    }
    if (key.isEmpty()) {
        if (e->end == e->openEnd) {
            if (!value.isEmpty())
                text.replace(e->openEnd - 2, 2, ">" + escaped(value) + "</" + e->tag + ">");
        } else {
            QString old = text.mid(e->openEnd, e->closeBegin - e->openEnd);
            if (old.startsWith("<![CDATA[") && old.indexOf("]]>") == old.size() - 3) {
                if (value.contains("]]>"))
                    return failure("CDATA 不能包含结束标记。");
                text.replace(e->openEnd + 9, old.size() - 12, value);
            } else {
                if (old.contains('<'))
                    return failure("包含子元素或注释，请在源码中编辑混合内容。");
                text.replace(e->openEnd, old.size(), escaped(value));
            }
        }
    } else {
        static const QRegularExpression name(R"(^[a-zA-Z_][\w.-]*$)");
        if (!name.match(key).hasMatch() || key == "xmlns")
            return failure("属性名无效或属于命名空间声明。");
        static const QRegularExpression attr(R"rx(\s+([^\s=/>]+)\s*=\s*("[^"]*"|'[^']*'))rx");
        const QString opening = text.mid(e->begin, e->openEnd - e->begin);
        auto matches = attr.globalMatch(opening);
        bool found = false;
        while (matches.hasNext()) {
            auto match = matches.next();
            if (match.captured(1) != key)
                continue;
            found = true;
            if (remove)
                text.remove(e->begin + match.capturedStart(), match.capturedLength());
            else
                text.replace(e->begin + match.capturedStart(2) + 1, match.capturedLength(2) - 2,
                             escaped(value, match.captured(2).front()));
            break;
        }
        if (!found && !remove)
            text.insert(e->openEnd - (opening.endsWith("/>") ? 2 : 1), " " + key + "=\"" + escaped(value, '"') + "\"");
    }
    return {{{ref.path, text}}, {}};
}

Change EditService::connectTo(ElementRef source, QString target) const
{
    auto *e = element(source);
    auto *doc = document(target);
    if (!e || !doc)
        return failure("连接端点无效。");
    if (doc->kind == ResourceKind::HackScript && e->tag == "LaunchHackScript")
        return field(source, "Filepath", target);
    if (doc->kind == ResourceKind::Computer || doc->kind == ResourceKind::Faction) {
        if (doc->kind == ResourceKind::Faction && e->tag == "Faction")
            return field(source, {}, target);
        const auto id = doc->elements.first().attributes.value("id");
        if (id.isEmpty()) return failure("目标缺少 ID。");
        if (doc->kind == ResourceKind::Faction && (e->role == Role::Command || e->tag == "RunFunction")) {
            const auto name = e->role == Role::Command ? e->text : e->attributes.value("FunctionName");
            return field(source, e->role == Role::Command ? "" : "FunctionName",
                         (name.startsWith("addRankFaction:") ? "addRankFaction:" : "setFaction:") + id);
        }
        if (doc->kind == ResourceKind::Computer) {
            if (e->tag == "link" || e->tag == "dlink" || e->tag == "positionNear" || e->role == Role::Condition)
                return field(source, e->tag == "link" && document(source.path)->kind == ResourceKind::Mission ? "comp" : "target", id);
            if (e->role == Role::Action) {
                for (const auto &key : {"TargetComp", "Target", "DestComp", "SourceComp", "DelayHost"})
                    if (e->attributes.contains(key)) return field(source,key,id);
                if (e->tag == "ShowNode") return field(source,"Target",id);
                if (e->tag == "LaunchHackScript") return field(source,"TargetComp",id);
                return failure("请先在属性面板指定要连接的计算机字段。");
            }
        }
        return failure("无法将此条目连接到选中的对象。");
    }
    if (doc->kind == ResourceKind::Actions && (e->tag == "CreditsDaemon" || e->tag == "DLCCredits"))
        return field(source,"ConditionalActionSetToRunOnButtonPressPath",target);
    const bool mission = doc->kind == ResourceKind::Mission;
    if (!mission && doc->kind != ResourceKind::Actions)
        return failure("目标必须是任务或条件动作文件。");
    if (!source.id && (document(source.path)->kind == ResourceKind::Mission || document(source.path)->kind == ResourceKind::Extension)) {
        const QString tag = document(source.path)->kind == ResourceKind::Extension
            ? (mission ? "StartingMission" : "StartingActions") : (mission ? "nextMission" : "missionStart");
        for (const auto &child : document(source.path)->elements)
            if (child.parent == 0 && child.tag == tag)
                return connectTo({source.path, child.ordinal}, target);
        return failure("缺少对应的入口字段，请先在调用表中添加。");
    }
    if (mission) {
        if (e->tag == "StartingMission" || e->role == Role::Next || e->role == Role::Branch)
            return field(source, {}, target);
        if (e->tag == "LoadMission")
            return field(source, "MissionName", target);
        if (e->tag == "AddMissionToHubServer" || e->tag == "RemoveMissionFromHubServer")
            return field(source, "MissionFilepath", target);
    } else {
        if (e->tag == "StartingActions" || e->tag == "ActionsToRunOnSequencerStart")
            return field(source, {}, target);
        if (e->tag == "AddConditionalActions")
            return field(source, "Filepath", target);
        if (e->tag == "StartScreenBleedEffect")
            return field(source, "CompleteAction", target);
        if (e->tag == "RunFunction" || e->role == Role::Command)
            return field(source, e->tag == "RunFunction" ? "FunctionName" : "", "loadConditionalActions:" + target);
    }
    return failure("该条目不支持此目标类型。");
}

QString EditService::fragment(ElementRef ref) const
{
    const auto *e = element(ref);
    if (!e)
        return {};
    const auto &s = document(ref.path)->source;
    if (e->role == Role::Script)
        return s.mid(e->openEnd, e->closeBegin - e->openEnd);
    const int from = withComment(s, e->begin);
    return s.mid(from, e->end - from);
}

Change EditService::transfer(QList<ElementRef> items, ElementRef destination, int before,
                             bool copy, QString insertion) const
{
    const bool deleting = destination.id < 0;
    const auto *parent = element(destination);
    const auto type = tableType(destination);
    if (!deleting && (!parent || type.isEmpty()))
        return failure("请指定有效的目标调用表。");
    Change change;
    QStringList parts;
    QList<QPair<int, int>> removed;
    int previous = -1;
    for (auto ref : items) {
        auto *e = element(ref);
        if (!e || e->parent < 0 || ref.path != items.first().path || e->begin < previous ||
            e->parent != element(items.first())->parent)
            return failure("请选择同一调用表中按顺序排列的条目。");
        if (!deleting && tableType({ref.path, e->parent}) != type)
            return failure("调用表类型不兼容。");
        previous = e->end;
        if (ref.path == destination.path && parent && parent->begin >= e->begin && parent->begin < e->end)
            return failure("无法把元素移入自身。");
        const auto &s = document(ref.path)->source;
        parts.append(fragment(ref));
        if (!copy) {
            if (e->role == Role::Script) {
                removed.prepend({e->begin, e->end});
                continue;
            }
            int from = e->end - parts.last().size();
            int to = e->end;
            const auto start = s.lastIndexOf('\n', from) + 1;
            const auto next = s.indexOf('\n', to);
            if (next >= 0 && s.mid(start, from - start).trimmed().isEmpty() &&
                s.mid(to, next - to).trimmed().isEmpty()) {
                from = start;
                to = next + 1;
            }
            removed.prepend({from, to});
        }
    }
    if (!insertion.isEmpty()) {
        if (type == "HackScript")
            parts.append(insertion.split(" $#%#$\n"));
        else
            parts.append(insertion);
    }
    if (parts.isEmpty())
        return failure("没有可操作的条目。");
    int pos = 0, length = 0;
    QString content;
    if (!deleting) {
        const auto &doc = *document(destination.path);
        const auto &s = doc.source;
        const auto *anchor = element({destination.path, before});
        if (before >= 0 && (!anchor || anchor->parent != destination.id))
            return failure("插入位置无效。");
        QString newline = s.contains("\r\n") ? "\r\n" : "\n";
        QString base = indent(s, parent->begin);
        QString child = base + "    ";
        for (const auto &c : doc.elements)
            if (c.parent == destination.id) {
                child = indent(s, c.begin);
                break;
            }
        content = parts.join(newline + child);
        if (type == "HackScript") {
            pos = anchor ? anchor->begin : s.size();
            const auto sep = " $#%#$" + newline;
            if (!anchor && !s.trimmed().isEmpty() && !s.endsWith("$#%#$\n") && !s.endsWith("$#%#$\r\n"))
                content = sep;
            for (const auto &part : parts) content += part + sep;
        } else if (anchor) {
            pos = withComment(s, anchor->begin);
            content += newline + child;
        } else {
            const bool empty = parent->openEnd == parent->end;
            pos = empty ? parent->end - 2 : parent->closeBegin;
            const int line = s.lastIndexOf('\n', pos) + 1;
            if (!empty && s.mid(line, pos - line).trimmed().isEmpty()) {
                pos = line;
                content = child + content + newline;
            } else {
                content = newline + child + content + newline + base;
                if (empty) {
                    length = 2;
                    content = ">" + content + "</" + parent->tag + ">";
                }
            }
        }
        change.replacements.insert(destination.path, s);
    }
    if (!removed.isEmpty()) {
        const auto path = items.first().path;
        auto source = document(path)->source;
        for (auto [from, to] : removed) {
            if (path == destination.path) {
                if (pos >= from && pos < to)
                    return failure("目标位置在所选条目内。");
                if (pos >= to)
                    pos -= to - from;
            }
            source.remove(from, to - from);
        }
        change.replacements.insert(path, source);
    }
    if (!deleting) {
        change.replacements[destination.path].replace(pos, length, content);
        change.insertPath = destination.path;
        change.insertStart = pos;
        change.insertEnd = pos + content.size();
        if (!copy) change.moving = items;
    }
    return change;
}
}
