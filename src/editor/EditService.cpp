#include "EditService.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <algorithm>
#include <QXmlStreamReader>

namespace hefw {
namespace {
QString tr(const char *s) { return QCoreApplication::translate("EditService", s); }
Change failure(const char *s) { return {{}, tr(s)}; }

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
    // 定义库中列出了子元素的，也可以作为调用表编辑。
    if (m_index.disk && document(ref.path)->kind != ResourceKind::HackScript && document(ref.path)->kind != ResourceKind::Theme) {
        QStringList names{e->tag};
        for (int i = e->parent; i >= 0; i = document(ref.path)->elements.at(i).parent)
            names.prepend(document(ref.path)->elements.at(i).tag);
        const auto scope = Definitions::scope(names);
        if (!m_index.disk->definitions.tables.value(scope).isEmpty()) return scope;
    }
    return {};
}

Change EditService::rewrite(ElementRef ref, const QMap<QString, QString> &attributes, const QString *body) const
{
    const auto *e = element(ref);
    if (!e || e->role == Role::Script)
        return failure("元素已失效，请等待重新解析。");
    static const QRegularExpression attr(R"rx(\s+([^\s=/>]+)\s*=\s*("[^"]*"|'[^']*'))rx");
    static const QRegularExpression name(R"(^[\p{L}_][\p{L}\p{N}_.-]*$)");
    auto text = document(ref.path)->source;
    if (body && e->text != *body) {
        const auto change = field(ref, {}, *body);
        if (!change.error.isEmpty()) return change;
        // 正文在开始标签之后，不影响下面使用的位置。空元素会改写结尾的 />。
        text = change.replacements.value(ref.path, text);
    }
    const int stop = e->openEnd - (document(ref.path)->source.mid(e->openEnd - 2, 2) == "/>" ? 2 : 1);
    auto opening = text.mid(e->begin, stop - e->begin);
    QStringList present;
    int shift = 0;
    const auto original = opening;
    for (auto it = attr.globalMatch(original); it.hasNext();) {
        const auto match = it.next();
        const auto key = match.captured(1);
        present << key;
        if (key == "xmlns" || key.startsWith("xmlns:")) continue;
        if (!attributes.contains(key)) {
            opening.remove(match.capturedStart() + shift, match.capturedLength());
            shift -= match.capturedLength();
        } else if (attributes.value(key) != e->attributes.value(key)) {
            const auto next = escaped(attributes.value(key), match.captured(2).front());
            opening.replace(match.capturedStart(2) + 1 + shift, match.capturedLength(2) - 2, next);
            shift += next.size() - (match.capturedLength(2) - 2);
        }
    }
    for (auto [key, value] : attributes.asKeyValueRange()) {
        if (present.contains(key)) continue;
        if (!name.match(key).hasMatch() || key == "xmlns")
            return failure("属性名无效或属于命名空间声明。");
        while (opening.endsWith(' ')) opening.chop(1);
        opening += " " + key + "=\"" + escaped(value, '"') + "\"";
    }
    text.replace(e->begin, stop - e->begin, opening);
    return {{{ref.path, text}}, {}};
}

QStringList EditService::delayHosts() const
{
    // 游戏按此顺序查找，任意一种即可。
    static const QSet<QString> daemons{"IRCDaemon", "DHSDaemon", "FastActionHost"};
    QStringList result;
    for (const auto &path : m_index.computers) {
        const auto doc = m_index.files.constFind(path);
        if (path.isEmpty() || doc == m_index.files.cend() || doc->elements.isEmpty()) continue;
        if (std::any_of(doc->elements.cbegin(), doc->elements.cend(), [](const GameElement &e) { return e.parent == 0 && daemons.contains(e.tag); }))
            result << doc->elements.first().attributes.value("id");
    }
    return result;
}

QString EditService::suggestHost(ElementRef container) const
{
    if (const auto *doc = document(container.path)) {
        QString elsewhere;
        for (const auto &e : doc->elements) {
            const auto host = e.attributes.value("DelayHost");
            if (host.isEmpty()) continue;
            if (e.parent == container.id) return host;
            if (elsewhere.isEmpty()) elsewhere = host;
        }
        if (!elsewhere.isEmpty()) return elsewhere;
    }
    // 其他文件里用得最多的宿主最可能是作者专门准备的。
    const auto hosts = delayHosts();
    QMap<QString, int> used;
    for (const auto &doc : m_index.files)
        for (const auto &e : doc.elements)
            if (const auto host = e.attributes.value("DelayHost"); !host.isEmpty()) ++used[host.toCaseFolded()];
    QString best;
    for (const auto &host : hosts)
        if (best.isEmpty() || used.value(host.toCaseFolded()) > used.value(best.toCaseFolded())) best = host;
    return best;
}

bool Draft::apply(const Change &change)
{
    if (!change.error.isEmpty()) {
        error = change.error;
        return false;
    }
    const auto parse = [this](const QString &path, const QString &text, ResourceKind kind) {
        auto doc = kind == ResourceKind::HackScript ? Content::script("HackScripts/" + path, text)
            : VanillaAdapter::parse(path, text, m_index.disk && m_index.disk->pathfinder ? &m_index.disk->mods : nullptr);
        return doc;
    };
    QMap<QString, GameResource> next;
    for (auto [path, text] : change.replacements.asKeyValueRange()) {
        const auto old = m_index.files.value(path);
        if (text == old.source) continue;
        auto doc = parse(path, text, old.kind);
        if (doc.malformed || !doc.editable) {
            error = tr("修改会造成 XML 语法错误。");
            return false;
        }
        next.insert(path, doc);
    }
    for (auto [path, doc] : next.asKeyValueRange()) {
        const auto old = m_index.files.value(path).source;
        const auto &now = doc.source;
        if (!m_total.bases.contains(path)) m_total.bases.insert(path, old);
        if (path == m_total.insertPath && change.insertPath != path) {
            // 之后的编辑若在插入范围内，范围随之伸缩，在前面则整体平移。
            int from = 0, end = old.size(), stop = now.size();
            while (from < end && from < stop && old[from] == now[from]) ++from;
            while (end > from && stop > from && old[end - 1] == now[stop - 1]) { --end; --stop; }
            if (end <= m_total.insertStart) { m_total.insertStart += stop - end; m_total.insertEnd += stop - end; }
            else if (from >= m_total.insertStart && end <= m_total.insertEnd) m_total.insertEnd += stop - end;
            else if (from < m_total.insertEnd) { m_total.insertPath.clear(); m_total.moving.clear(); }
        }
        m_total.replacements.insert(path, now);
        m_index.files.insert(path, doc);
    }
    if (!change.insertPath.isEmpty()) {
        const bool first = m_total.insertPath.isEmpty() && m_total.moving.isEmpty();
        m_total.insertPath = change.insertPath;
        m_total.insertStart = change.insertStart;
        m_total.insertEnd = change.insertEnd;
        // 序号只对最初的索引有效。
        m_total.moving = first ? change.moving : QList<ElementRef>();
    }
    m_total.created.insert(change.created);
    return true;
}

QList<ElementRef> Draft::inserted(ElementRef parent) const
{
    QList<ElementRef> result;
    const auto doc = m_index.files.constFind(m_total.insertPath);
    if (doc == m_index.files.cend() || parent.path != m_total.insertPath) return result;
    for (const auto &e : doc->elements)
        if (e.parent == parent.id && e.begin >= m_total.insertStart && e.begin < m_total.insertEnd)
            result.append({parent.path, e.ordinal});
    return result;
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

QStringList EditService::connectFields(ElementRef source, const QString &target) const
{
    static const QMap<ResourceKind, QStringList> accepted{
        {ResourceKind::Computer, {"computer"}}, {ResourceKind::Faction, {"faction", "factionFile"}},
        {ResourceKind::Mission, {"mission"}}, {ResourceKind::Actions, {"actions"}},
        {ResourceKind::HackScript, {"script"}}, {ResourceKind::Theme, {"theme"}}};
    const auto *e = element(source);
    const auto *doc = document(target);
    if (!e || !doc || !m_index.disk || e->parent < 0 || e->role == Role::Script)
        return {};
    const auto kinds = accepted.value(doc->kind);
    const auto definition = m_index.disk->definitions.get(Definitions::scope(*document(source.path), *e), e->tag,
                                                          e->attributes.value("type"));
    QStringList result;
    for (auto [key, kind] : definition.attributes.asKeyValueRange())
        if (kinds.contains(kind))
            result.append(key);
    if (result.removeOne("DelayHost"))
        result.append("DelayHost");
    return result;
}

Change EditService::connectTo(ElementRef source, QString target, const QString &key) const
{
    auto *e = element(source);
    auto *doc = document(target);
    if (!e || !doc)
        return failure("连接端点无效。");
    if (!key.isEmpty()) {
        if (!connectFields(source, target).contains(key))
            return failure("该属性不能指向此类目标。");
        const auto kind = m_index.disk->definitions.get(Definitions::scope(*document(source.path), *e), e->tag,
                                                        e->attributes.value("type")).attributes.value(key);
        if (kind != "computer" && kind != "faction")
            return field(source, key, target);
        const auto id = doc->elements.first().attributes.value("id");
        return id.isEmpty() ? failure("目标缺少 ID。") : field(source, key, id);
    }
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

Change EditService::comment(ElementRef ref, QString text) const
{
    const auto *e = element(ref);
    if (!e || e->role == Role::Script || document(ref.path)->kind == ResourceKind::HackScript)
        return failure("该条目不支持注释。");
    text = text.trimmed();
    if (text.contains("--") || text.endsWith('-'))
        return failure("XML 注释不能包含连续的两个短横线，也不能以短横线结尾。");
    auto source = document(ref.path)->source;
    const int start = commentStart(source, e->begin);
    const auto newline = source.contains("\r\n") ? QString("\r\n") : QString("\n");
    text.remove('\r').replace('\n', newline);
    QString block;
    if (!text.isEmpty()) {
        const int line = source.lastIndexOf('\n', qMax(0, start - 1)) + 1;
        const auto lead = start ? source.mid(line, start - line) : QString();
        block = "<!-- " + text + " -->" + (lead.trimmed().isEmpty() ? newline + lead : QString());
    }
    source.replace(start, e->begin - start, block);
    return {{{ref.path, source}}, {}};
}

QList<Mention> EditService::mentions(const QString &from, const QString &to) const
{
    static const QRegularExpression command(R"(^(\w+:)(.+)$)", QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression attr(R"rx(\s+([^\s=/>]+)\s*=\s*("[^"]*"|'[^']*'))rx");
    auto inside = [&](const QString &path) {
        return path.compare(from, Qt::CaseInsensitive) == 0 || path.startsWith(from + "/", Qt::CaseInsensitive);
    };
    auto clean = [](const QString &value) { return QDir::cleanPath(value.trimmed().replace('\\', '/')); };
    // 返回新值，与路径无关时为空。保留原来的斜杠写法和省略的 .ogg。
    auto moved = [&](const QString &value) {
        const auto path = clean(value);
        QString next;
        if (inside(path))
            next = to + path.mid(from.size());
        else if (inside(path + ".ogg") && to.endsWith(".ogg", Qt::CaseInsensitive))
            next = to.chopped(4);
        else
            return QString();
        const auto raw = value.trimmed();
        if ((raw.endsWith('/') || raw.endsWith('\\')) && !next.endsWith('/'))
            next += '/';
        return raw.contains('\\') && !raw.contains('/') ? next.replace('/', '\\') : next;
    };
    QList<Mention> result;
    for (auto [path, doc] : m_index.files.asKeyValueRange()) {
        if (!doc.editable || doc.kind == ResourceKind::HackScript)
            continue;
        for (const auto &e : doc.elements) {
            const auto start = result.size();
            bool certain = inside(e.target);
            for (const auto &link : e.links)
                certain |= inside(link);
            auto check = [&](const QString &field, int begin, const QString &raw, const QString &value, QChar quote, bool literal) {
                auto head = QString(), body = value;
                auto next = moved(value);
                if (next.isEmpty())
                    if (const auto match = command.match(value.trimmed()); match.hasMatch()) {
                        head = match.captured(1);
                        body = match.captured(2);
                        next = moved(body);
                    }
                if (next.isEmpty() || next == body.trimmed())
                    return;
                Mention item{{path, e.ordinal}, e.line, field, begin, begin + int(raw.size()), value.trimmed(), head + next, {}, certain};
                item.line += int(QStringView(doc.source).mid(e.begin, qMax(0, begin - e.begin)).count('\n'))
                    - int(QStringView(doc.source).mid(e.begin, e.openEnd - e.begin).count('\n'));
                // 只替换路径本身，保留两侧空白。含实体的值整体重写。
                if (const int at = raw.lastIndexOf(body.trimmed()); at >= 0) {
                    item.from = begin + at;
                    item.to = item.from + int(body.trimmed().size());
                    item.before = body.trimmed();
                    item.after = next;
                }
                if (!literal)
                    item.after = escaped(item.after, quote);
                result.append(item);
            };
            const auto opening = doc.source.mid(e.begin, e.openEnd - e.begin);
            for (auto it = attr.globalMatch(opening); it.hasNext();) {
                const auto match = it.next();
                const auto key = match.captured(1);
                check(key, e.begin + int(match.capturedStart(2)) + 1, match.captured(2).sliced(1).chopped(1),
                      e.attributes.value(key), match.captured(2).front(), false);
            }
            if (e.closeBegin > e.openEnd) {
                const auto raw = doc.source.mid(e.openEnd, e.closeBegin - e.openEnd);
                const auto text = raw.trimmed();
                if (!raw.contains('<')) {
                    check({}, e.openEnd, raw, e.text, {}, false);
                } else if (text.startsWith("<![CDATA[") && text.indexOf("]]>") == text.size() - 3) {
                    const auto inner = text.sliced(9).chopped(3);
                    check({}, e.openEnd + int(raw.indexOf(inner)), inner, inner, {}, true);
                }
            }
            if (result.size() > start || !certain)
                continue;
            if (inside(e.target) && inside(clean(e.reference)))
                result.append({{path, e.ordinal}, e.line, {}, -1, -1, e.reference, {}, tr("与注释或子元素混排，需要手动修改"), true});
            for (auto [key, link] : e.links.asKeyValueRange()) {
                // 按文件夹加载的资源没有写出文件名，换了文件夹就不再包含。
                if (key.contains(" · ") && link.compare(from, Qt::CaseInsensitive) == 0 &&
                    QFileInfo(from).path().compare(QFileInfo(to).path(), Qt::CaseInsensitive) != 0) {
                    result.append({{path, e.ordinal}, e.line, key.section(" · ", 0, 0), -1, -1, QFileInfo(from).path(), {},
                                   tr("按文件夹加载，移走后不再包含此文件"), true});
                }
            }
        }
    }
    return result;
}

// 移除条目时的范围，包括关联注释。独占整行时连同换行。
QPair<int, int> EditService::extent(const ElementRef &ref) const
{
    const auto *e = element(ref);
    if (e->role == Role::Script)
        return {e->begin, e->end};
    const auto &s = document(ref.path)->source;
    const int from = commentStart(s, e->begin), to = e->end;
    const int start = int(s.lastIndexOf('\n', from)) + 1, next = int(s.indexOf('\n', to));
    if (next >= 0 && s.mid(start, from - start).trimmed().isEmpty() && s.mid(to, next - to).trimmed().isEmpty())
        return {start, next + 1};
    return {from, to};
}

QList<Removal> EditService::removals(const QString &gone) const
{
    // 缺少这些属性时条目仍然有效。
    static const QSet<QString> optional{"CompleteAction", "ConditionalActionSetToRunOnButtonPressPath",
                                        "LogoImagePath", "logo", "title", "iconPath"};
    auto inside = [&](const QString &path) {
        return !path.isEmpty() && (path == gone || path.startsWith(gone + "/"));
    };
    QList<Removal> result;
    for (auto [path, doc] : m_index.files.asKeyValueRange()) {
        if (doc.malformed || inside(path))
            continue;
        QSet<int> parents;
        for (const auto &e : doc.elements) parents.insert(e.parent);
        for (const auto &e : doc.elements) {
            QStringList keys;
            bool folder = false;
            for (auto [key, link] : e.links.asKeyValueRange()) {
                if (!inside(link)) continue;
                // 按文件夹加载时没有写出文件名，只在整个文件夹被删除时断开。
                if (key.contains(" · ")) folder |= link != gone;
                else keys.append(key);
            }
            const bool main = inside(e.target);
            if (!main && keys.isEmpty() && !folder)
                continue;
            Removal item;
            item.ref = {path, e.ordinal};
            item.line = e.line;
            item.before = main && !e.reference.isEmpty() ? e.reference : e.text.trimmed().left(160);
            QStringList written;
            for (const auto &key : keys)
                if (e.attributes.contains(key)) written.append(key);
            if (!written.isEmpty()) {
                QStringList values;
                for (const auto &key : written) values.append(key + "=" + e.attributes.value(key));
                item.before = values.join("  ");
            }
            // 主引用写在可省略的属性中，也只移除属性。
            for (const auto &key : optional)
                if (main && !e.reference.isEmpty() && e.attributes.value(key) == e.reference && !written.contains(key))
                    written.append(key);
            const bool only = !written.isEmpty() && std::all_of(written.cbegin(), written.cend(),
                                                                [](const QString &key) { return optional.contains(key); });
            if (!doc.editable || doc.kind == ResourceKind::HackScript)
                item.note = tr("脚本中的指令需要手动修改");
            else if (written.contains("DelayHost"))
                item.note = tr("需要手动换成另一个延迟宿主");
            else if (folder)
                item.note = tr("按文件夹加载，需要手动改用其他文件夹");
            else if (only) {
                item.kind = Removal::Attribute;
                item.fields = written;
            } else if (e.role == Role::Next || e.tag == "StartingMission" || e.tag == "StartingActions")
                item.kind = Removal::Clear;
            else if (e.parent < 0 || parents.contains(e.ordinal) || e.tag == "StartingVisibleNodes")
                item.note = tr("条目中还有其他内容，需要手动处理");
            else {
                item.kind = Removal::Entry;
                item.careful = e.role == Role::Goal;
                if (item.careful) item.note = tr("移除目标会改变任务的完成条件");
            }
            result.append(item);
        }
    }
    return result;
}

Change EditService::detach(const QList<Removal> &items) const
{
    static const QRegularExpression attr(R"rx(\s+([^\s=/>]+)\s*=\s*("[^"]*"|'[^']*'))rx");
    struct Cut { int from, to; QString text; };
    QMap<QString, QList<Cut>> cuts;
    for (const auto &item : items) {
        const auto *e = element(item.ref);
        if (item.kind == Removal::Manual) continue;
        if (!e) return failure("元素已失效，请等待重新解析。");
        auto &list = cuts[item.ref.path];
        const auto &s = document(item.ref.path)->source;
        if (item.kind == Removal::Entry) {
            const auto [from, to] = extent(item.ref);
            list.append(Cut{from, to, {}});
        } else if (item.kind == Removal::Clear) {
            if (e->closeBegin <= e->openEnd || s.mid(e->openEnd, e->closeBegin - e->openEnd).contains('<'))
                return failure("包含子元素或注释，请在源码中编辑混合内容。");
            list.append(Cut{e->openEnd, e->closeBegin, "NONE"});
        } else {
            for (auto it = attr.globalMatch(s.mid(e->begin, e->openEnd - e->begin)); it.hasNext();)
                if (const auto match = it.next(); item.fields.contains(match.captured(1)))
                    list.append(Cut{e->begin + int(match.capturedStart()), e->begin + int(match.capturedEnd()), {}});
        }
    }
    Change change;
    for (auto [path, list] : cuts.asKeyValueRange()) {
        std::sort(list.begin(), list.end(), [](const Cut &a, const Cut &b) { return a.from > b.from; });
        auto source = document(path)->source;
        for (const auto &cut : std::as_const(list)) source.replace(cut.from, cut.to - cut.from, cut.text);
        change.replacements.insert(path, source);
    }
    return change;
}

QStringList EditService::moveWarnings(const QString &from, const QString &to) const
{
    QStringList result;
    auto under = [](const QString &path, const QString &folder) { return path.startsWith(folder + "/", Qt::CaseInsensitive); };
    static const QStringList fixed{"logo.png", "logo.jpg", "intro.txt", "nodes", "missions", "people", "themes", "plugins"};
    if (fixed.contains(from.toLower()) && from.compare(to, Qt::CaseInsensitive) != 0)
        result.append(tr("游戏按固定名称查找 %1，改名后可能无法识别。").arg(from));
    const auto kind = m_index.files.value(from).kind;
    if (kind == ResourceKind::Computer && under(from, "Nodes") && !under(to, "Nodes"))
        result.append(tr("游戏只自动加载 Nodes 文件夹中的计算机节点。"));
    if (kind == ResourceKind::Person && under(from, "People") && (!under(to, "People") || to.count('/') > 1))
        result.append(tr("游戏只自动加载 People 文件夹第一层的人物。"));
    if (from.endsWith(".dll", Qt::CaseInsensitive) && under(from, "Plugins") && !under(to, "Plugins"))
        result.append(tr("Pathfinder 只加载 Plugins 文件夹中的插件。"));
    if (kind == ResourceKind::Mission)
        result.append(tr("正在进行此任务的旧存档会按原路径查找，移动后可能无法读取。"));
    return result;
}

QString EditService::fragment(ElementRef ref) const
{
    const auto *e = element(ref);
    if (!e)
        return {};
    const auto &s = document(ref.path)->source;
    if (e->role == Role::Script)
        return s.mid(e->openEnd, e->closeBegin - e->openEnd);
    const int from = commentStart(s, e->begin);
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
        parts.append(fragment(ref));
        if (!copy) {
            removed.prepend(extent(ref));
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
        // 新建条目用控制字符标记换行，正文里的换行保持原样。
        if (!insertion.isEmpty() && type != "HackScript")
            parts.last().replace(QChar(2), newline + child);
        content = parts.join(newline + child);
        if (type == "HackScript") {
            pos = anchor ? anchor->begin : s.size();
            const auto sep = " $#%#$" + newline;
            if (!anchor && !s.trimmed().isEmpty() && !s.endsWith("$#%#$\n") && !s.endsWith("$#%#$\r\n"))
                content = sep;
            for (const auto &part : parts) content += part + sep;
        } else if (anchor) {
            pos = commentStart(s, anchor->begin);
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
