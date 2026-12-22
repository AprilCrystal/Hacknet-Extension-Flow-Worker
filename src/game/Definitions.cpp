#include "VanillaAdapter.h"
#include "game/Text.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QXmlStreamReader>

namespace hefw {
QString Definition::help() const
{
    QStringList lines{tag + "   ·   " + source};
    if (!description.isEmpty()) lines << description;
    if (!initial.isEmpty() && initial != tag) lines << initial;
    if (!value.isEmpty()) lines << tr("内容  ") + value;
    for (auto [name,kind] : attributes.asKeyValueRange())
        lines << name + (required.contains(name) ? " *" : "") + "   " + kind;
    return lines.join('\n');
}

static QJsonObject xmlDefinitions(const QByteArray &bytes, QString &error)
{
    QXmlStreamReader xml(bytes);
    QJsonObject data;
    QJsonArray items;
    if (xml.readNextStartElement() && xml.name() == u"definitions") {
        data["table"] = xml.attributes().value("table").toString();
        data["version"] = xml.attributes().value("version").toString();
        while (xml.readNextStartElement()) {
            if (xml.name() != u"entry") { xml.raiseError(tr("需要 entry")); break; }
            QJsonObject entry, attrs;
            QJsonArray required;
            for (const auto &a : xml.attributes()) entry[a.name().toString()] = a.value().toString();
            while (xml.readNextStartElement()) {
                if (xml.name() != u"attribute") { xml.raiseError(tr("需要 attribute")); break; }
                const auto name = xml.attributes().value("name").toString();
                attrs[name] = xml.attributes().value("type").toString();
                if (xml.attributes().value("required") == u"true") required.append(name);
                xml.skipCurrentElement();
            }
            entry["attributes"] = attrs;
            if (!required.isEmpty()) entry["required"] = required;
            items.append(entry);
        }
        data["entries"] = items;
    }
    while (!xml.atEnd()) xml.readNext();
    if (xml.hasError()) error = QString::number(xml.lineNumber()) + " · " + xml.errorString();
    return data;
}

void Definitions::load(const QString &root, const ProjectSnapshot &disk)
{
    auto read = [&](QDir dir, QString label) {
        for (const auto &file : dir.entryList({"*.json","*.xml"}, QDir::Files | QDir::NoSymLinks, QDir::Name)) {
            QFile input(dir.filePath(file));
            const auto source = label + "/" + file;
            QJsonParseError error;
            if (!input.open(QIODevice::ReadOnly) || input.size() > 1024*1024) {
                warnings << source + tr(" 无法读取或超过 1 MiB");
                continue;
            }
            QString xmlError;
            const auto data = file.endsWith(".xml",Qt::CaseInsensitive)
                ? xmlDefinitions(input.readAll(), xmlError) : QJsonDocument::fromJson(input.readAll(), &error).object();
            if (!xmlError.isEmpty()) {
                warnings << source + " · " + xmlError;
                continue;
            }
            const auto table = data["table"].toString();
            if (table.isEmpty() || !data["entries"].isArray()) {
                warnings << source + (error.error ? " · " + error.errorString() : tr(" 缺少 table 或 entries"));
                continue;
            }
            static const QRegularExpression name(R"(^[\p{L}_][\p{L}\p{N}_.-]*\z)");
            for (const auto &item : data["entries"].toArray()) {
                const auto obj = item.toObject();
                const auto tag = obj["tag"].toString();
                auto d = tables.value(table).value(tag);
                d.tag = tag;
                d.source = (d.source.isEmpty() ? "" : d.source + " + ") + source + "  " + data["version"].toString();
                if (obj.contains("description")) d.description = tr(obj["description"].toString().toUtf8());
                d.value = obj["value"].toString(d.value);
                d.initial = obj["template"].toString(d.initial.isEmpty() ? tag : d.initial);
                d.content = obj["content"].toString(d.content);
                d.order = obj.contains("order") ? obj["order"].toVariant().toInt() : d.order;
                d.unique = obj.contains("unique") ? obj["unique"].toVariant().toBool() : d.unique;
                if (obj.contains("required")) d.required = obj["required"].toVariant().toStringList();
                const auto attrs = obj["attributes"].toObject();
                bool valid = name.match(tag).hasMatch() && d.initial.section(' ',0,0) == tag
                    && !d.initial.contains('<') && !d.initial.contains('>');
                QXmlStreamReader xml("<" + d.initial + ">" + d.content + "</" + tag + ">");
                while (!xml.atEnd()) xml.readNext();
                for (auto it = attrs.begin(); it != attrs.end(); ++it) {
                    valid &= name.match(it.key()).hasMatch() && it.value().isString();
                    d.attributes[it.key()] = it.value().toString();
                }
                if (!valid || xml.hasError()) {
                    warnings << source + tr(" 无效定义 ") + tag;
                    continue;
                }
                tables[table][tag] = d;
            }
        }
    };
    const auto base = QCoreApplication::applicationDirPath() + "/definitions/";
    read(QDir(base+"vanilla"), tr("原版"));
    if (tables.value("root").isEmpty()) warnings << tr("未找到原版定义库 definitions/vanilla");
    if (disk.pathfinder) read(QDir(base+"pathfinder"), "PF");
    for (const auto &e : disk.mods.entries) {
        if (e.kind == "Language" && !e.name.contains('|')) {
            auto &languages = tables["extension"]["Language"].value;
            if (!languages.mid(5).split('|').contains(e.name)) languages += "|" + e.name;
        }
        if (!e.table.isEmpty() && disk.mods.find(e.table,e.name) != &e) continue;
        auto table = e.table;
        if (e.kind == "Goal") table = "goalTypes";
        if (e.kind == "Administrator") table = "admins";
        if (table.isEmpty()) table = "Mod · " + e.kind;
        Definition d{e.name,e.initial(),{},e.kind + " · " + e.type,e.dll};
        if (!e.table.isEmpty() && table != "executable" && table != "goalTypes" && table != "admins") d.tag = e.tag;
        for (const auto &field : e.fields)
            d.attributes[field] = QStringList{"TargetComp","SourceComp","DestComp"}.contains(field) ? "computer" : e.fieldKinds.value(field,"text");
        if (!e.content.isEmpty()) {
            d.value = e.contentKind;
            d.description += tr(" · 正文 ") + e.content;
        }
        if (table == "actions") {
            if (e.delayable) d.description += tr(" · 延迟生效需要 DelayHost");
            d.attributes["Delay"] = "number";
            d.attributes["DelayHost"] = "computer";
        }
        tables[table][d.tag] = d;
    }
    if (disk.pathfinder) {
        for (auto &port : tables["Computer.PFPorts"]) {
            port.attributes.insert({{"Number","number"},{"Display","text"},{"Remove","bool"}});
        }
    }
    if (!root.isEmpty()) read(QDir(root + "/.hefw/definitions"), tr("项目"));
}

Definition Definitions::get(const QString &table, const QString &tag, const QString &type) const
{
    auto d = tables.value(table).value(tag);
    const auto kind = d.attributes.value("type");
    if (!type.isEmpty() && (kind == "goalTypes" || kind == "admins")) {
        const auto variants = tables.value(kind);
        for (const auto &v : variants) {
            if (v.tag.compare(type,kind == "goalTypes" ? Qt::CaseInsensitive : Qt::CaseSensitive)) continue;
            d.attributes.insert(v.attributes);
            d.source = v.source;
            if (!v.value.isEmpty()) d.value = v.value;
            d.description = v.tag + " · " + v.description;
            break;
        }
    }
    return d;
}

QString Definitions::scope(QStringList parents)
{
    if (parents.isEmpty()) return "root";
    if (parents.first() == "ExtensionInfo" || parents.first() == "HacknetExtension") parents[0] = "extension";
    // 两种写法共用一份定义。
    if (parents.first() == "person") parents[0] = "Person";
    if (parents.size() == 2 && (parents.first() == "ConditionalActions" ||
        (parents.first() == "CustomFaction" && parents.last() == "Action"))) return "actions";
    if (parents.first() == "mission" && QStringList{"goals","attachments","branchMissions"}.contains(parents.last()))
        return parents.last();
    return parents.join('.');
}

QString Definitions::scope(const GameResource &doc, const GameElement &e)
{
    QStringList parents;
    for (int i = e.parent; i >= 0; i = doc.elements.at(i).parent)
        parents.prepend(doc.elements.at(i).tag);
    return scope(parents);
}

static bool nameChar(QChar c)
{
    return c.isLetterOrNumber() || c == '_' || c == '-' || c == '.' || c == ':';
}

// Read incomplete start tags without requiring a successful full-document parse.
// Offsets here are UTF-16. Convert at the Scintilla boundary only.
XmlCursor XmlCursor::read(const QString &s, int pos)
{
    if (pos < 0 || pos > s.size()) return {};
    QStringList stack;
    QList<int> offsets;
    int i = 0;
    const int n = s.size();
    auto spaces = [&] { while (i < n && s[i].isSpace()) ++i; };
    auto name = [&] { int a = i; while (i < n && nameChar(s[i])) ++i; return s.mid(a,i-a); };
    XmlCursor c;
    auto finish = [&](Part part, int a, int b) {
        c.part = part;
        c.start = a;
        c.end = b;
        c.token = s.mid(a,b-a);
        c.prefix = s.mid(a,qMax(0,pos-a));
        return c;
    };
    while (i <= pos) {
        int next = s.indexOf('<',i);
        if (next < 0 || next >= pos) {
            if (stack.isEmpty()) return {};
            c = {};
            c.opening = offsets.last();
            c.tag = stack.takeLast();
            c.table = Definitions::scope(stack);
            spaces();
            int end = next < 0 ? n : next;
            while (end > i && s[end-1].isSpace()) --end;
            if (pos < i || pos > end) return {};
            // Completion and navigation must not replace other IDs in the list.
            if ((c.table == "extension" && c.tag == "StartingVisibleNodes") ||
                (c.table == "Computer" && c.tag == "PFPorts")) {
                const bool ports = c.tag == "PFPorts";
                auto delimiter = [ports](QChar ch) {
                    return ch.isSpace() || ch == ',' || (!ports && ch == '/');
                };
                int left = pos, right = pos;
                while (left > i && !delimiter(s.at(left-1))) --left;
                while (right < end && !delimiter(s.at(right))) ++right;
                if (ports) {
                    int colon = s.indexOf(':',left);
                    if (colon >= left && colon < right) {
                        if (pos > colon) return {};
                        right = colon;
                    }
                }
                return finish(Body,left,right);
            }
            return finish(Body,i,end);
        }
        i = next + 1;
        if (s[i] == '!' || s[i] == '?') {
            auto head = QStringView(s).mid(next);
            QString stop = head.startsWith(u"<!--") ? "-->" : head.startsWith(u"<![CDATA[") ? "]]>" : s[i]=='?' ? "?>" : ">";
            int end = s.indexOf(stop,i);
            if (end < 0 || end + stop.size() > pos) return {};
            i = end + stop.size();
            continue;
        }
        bool closing = s[i] == '/';
        if (closing) ++i;
        int a = i;
        QString tag = name();
        if (closing) {
            if (stack.isEmpty()) return {};
            c = {};
            c.tag = stack.takeLast();
            c.opening = offsets.takeLast();
            c.table = Definitions::scope(stack);
            if (pos <= i) return finish(Closing,a,i);
            spaces();
            if (i < n && s[i] == '>') ++i;
            continue;
        }
        // Skip completed tags while respecting quoted '>' in attribute values.
        int end = i;
        QChar quote;
        while (end < n) {
            QChar ch = s[end];
            if (ch == '<') break;
            if (!quote.isNull()) { if (ch == quote) quote = {}; }
            else if (ch == '>') break;
            else if (ch == '"' || ch == '\'') quote = ch;
            ++end;
        }
        if (end < pos) {
            if (!tag.isEmpty() && s[end] == '>' && s[end-1] != '/') {
                stack << tag;
                offsets << next;
            }
            i = end + (s[end] == '>');
            continue;
        }
        c = {};
        c.opening = next;
        c.tag = tag;
        c.table = Definitions::scope(stack);
        int left = a, right = i;
        Part part = Tag;
        if (pos > i) { part = Attribute; left = right = pos; }
        while (i < end) {
            spaces();
            int k = i;
            auto key = name();
            if (key.isEmpty()) { ++i; continue; }
            if (pos >= k && pos <= i) { left = k; right = i; c.key = key; }
            spaces();
            if (i >= end || s[i] != '=') continue;
            ++i;
            spaces();
            if (i >= end || (s[i] != '"' && s[i] != '\'')) continue;
            c.used << key;
            const auto q = s[i++];
            int v = i;
            while (i < end && s[i] != q) ++i;
            if (key == "type") c.type = s.mid(v,i-v);
            if (pos >= v && pos <= i) { part = Value; left = v; right = i; c.key = key; }
            ++i;
        }
        return finish(part,left,right);
    }
    return {};
}

QString XmlCursor::kind(const Definitions &defs) const
{
    auto d = defs.get(table,tag,type);
    return part == Body ? d.value : d.attributes.value(key);
}

static QString argument(const Definitions &defs, QString &kind, QString &value)
{
    if (kind != "function" || !value.contains(':')) return {};
    const auto cmd = value.section(':',0,0);
    kind = defs.get("functions",cmd).value;
    value = value.section(':',1);
    return cmd + ":";
}

QStringList valueChoices(const GameIndex &index, QString k, QString value, const QString &tag)
{
    if (!index.disk) return {};
    const auto &defs = index.disk->definitions;
    QStringList out;
    auto cmd = argument(defs,k,value);
    if (k == "protocol" || k == "computers") {
        if (k == "protocol") out = defs.tables.value("Computer.PFPorts").keys();
        else for (const auto &path : index.computers)
            if (!path.isEmpty()) out << index.files.value(path).elements.first().attributes.value("id");
    } else if (k == "bool") out = {"false","true"};
    else if (k == "function") {
        for (const auto &d : defs.tables.value("functions"))
            out << d.tag + (d.value.isEmpty() ? "" : ":");
    } else if (k == "computer" || k == "faction") {
        const auto &ids = k == "computer" ? index.computers : index.factions;
        for (const auto &path : ids)
            if (!path.isEmpty()) out << index.files.value(path).elements.first().attributes.value("id");
    } else if (k.startsWith("enum:")) out = k.mid(5).split('|', Qt::SkipEmptyParts);
    else if (k == "goalTypes" || k == "admins" || k == "executable") out = defs.tables.value(k).keys();
    else {
        static const QMap<QString,ResourceKind> types{{"mission",ResourceKind::Mission},{"actions",ResourceKind::Actions},
            {"script",ResourceKind::HackScript},{"theme",ResourceKind::Theme},{"factionFile",ResourceKind::Faction}};
        if (types.contains(k)) {
            for (auto [path,doc] : index.files.asKeyValueRange()) if (doc.kind == types.value(k)) out << path;
            if (tag == "StartingMission" || tag == "StartingActions" || tag == "nextMission") out << "NONE";
        } else if (k == "folder") {
            QSet<QString> seen;
            for (const auto &path : index.disk->names)
                for (int cut = path.indexOf('/'); cut > 0; cut = path.indexOf('/', cut + 1))
                    if (!path.startsWith('.')) seen.insert(path.left(cut));
            out = QStringList(seen.cbegin(), seen.cend());
            out.sort(Qt::CaseInsensitive);
        } else if (k == "flags") {
            // 项目中设置或检查过的标记。
            QSet<QString> seen;
            auto take = [&](const QString &list) {
                for (const auto &part : list.split(',', Qt::SkipEmptyParts)) if (!part.trimmed().isEmpty()) seen.insert(part.trimmed());
            };
            for (const auto &doc : index.files)
                for (const auto &e : doc.elements) {
                    for (const auto *key : {"requiredFlags", "Flags", "reqs"}) take(e.attributes.value(key));
                    for (const auto &call : {e.text.trimmed(), e.attributes.value("FunctionName")})
                        if (call.startsWith("addFlags:")) take(call.mid(9));
                }
            out = QStringList(seen.cbegin(), seen.cend());
            out.sort(Qt::CaseInsensitive);
        } else if (k == "file" || k == "music" || k == "image") {
            for (auto [lower,path] : index.disk->names.asKeyValueRange())
                if (!lower.startsWith(".hefw/") && !lower.endsWith(".hefw") &&
                    (k == "file" || (k == "music" ? lower.endsWith(".ogg") :
                     lower.endsWith(".jpg") || lower.endsWith(".png")))) out << path;
        }
    }
    for (auto &s : out) s.prepend(cmd);
    return out;
}

QStringList XmlCursor::candidates(const GameIndex &index) const
{
    if (!index.disk || part == None) return {};
    const auto &defs = index.disk->definitions;
    QStringList out;
    auto k = kind(defs);
    if (part == Tag) out = defs.tables.value(table).keys();
    else if (part == Closing) out << tag;
    else if (part == Attribute) {
        out = defs.get(table,tag,type).attributes.keys();
        for (const auto &field : used) if (field != key) out.removeAll(field);
    } else {
        out = valueChoices(index,k,prefix,tag);
        for (auto &s : out) s = s.toHtmlEscaped().replace("'","&apos;");
    }
    out.removeIf([&](const QString &s){ return s.isEmpty() || s.contains('\n') || s.contains('\r')
        || !s.startsWith(prefix,Qt::CaseInsensitive); });
    out.sort(Qt::CaseInsensitive);
    return out;
}

QString resolveValue(const GameIndex &index, QString kind, QString value)
{
    if (!index.disk || value.isEmpty()) return {};
    argument(index.disk->definitions,kind,value);
    const auto id = value.trimmed().toCaseFolded();
    if (kind == "computer" || kind == "computers") return index.computers.value(id);
    if (kind == "faction") return index.factions.value(id);
    if (kind == "music" && !value.endsWith(".ogg",Qt::CaseInsensitive)) value += ".ogg";
    if (QStringList{"mission","actions","script","theme","factionFile","file","music","image"}.contains(kind))
        return index.disk->names.value(QDir::cleanPath(QDir::fromNativeSeparators(value)).toCaseFolded());
    return {};
}

void indexDefinitions(const GameIndex &index, const QString &path, GameResource &doc)
{
    const auto &defs = index.disk->definitions;
    {
        if (doc.kind == ResourceKind::HackScript || doc.malformed) return;
        for (auto &e : doc.elements) {
            const auto table = Definitions::scope(doc,e);
            const auto d = defs.get(table,e.tag,e.attributes.value("type"));
            if (d.tag.isEmpty()) continue;
            for (const auto &field : d.required)
                if (e.attributes.value(field).trimmed().isEmpty() && !(field == "id" && (doc.kind == ResourceKind::Computer || doc.kind == ResourceKind::Faction)) && !(field == "type" && e.role == Role::Goal))
                    doc.gaps.append({path,e.line,"attribute.missing",e.tag + tr(" 缺少属性 ") + field});
            auto add = [&](QString key, QString kind, QString value) {
                const auto target = resolveValue(index,kind,value);
                if (target.isEmpty() || target == e.target || e.links.values().contains(target)) return;
                e.links[key] = target;
                doc.edges.append(target);
            };
            if (!d.value.isEmpty()) add(e.tag,d.value,e.text);
            for (auto [field,value] : std::as_const(e.attributes).asKeyValueRange())
                add(field,d.attributes.value(field),value);
        }
    }
}
}
