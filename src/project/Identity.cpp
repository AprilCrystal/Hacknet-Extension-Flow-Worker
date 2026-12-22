#include "Identity.h"
#include "game/Text.h"
#include "editor/EditService.h"
#include <QJsonDocument>
#include <QJsonArray>
#include <QDir>
#include <QSaveFile>
#include <QLockFile>
#include <QUuid>
#include <QSet>

namespace hefw {
namespace {
QString uuid() { return QUuid::createUuid().toString(QUuid::WithoutBraces); }
QJsonObject describe(const GameElement &e)
{
    QString content = e.tag + '\n' + e.text;
    QString key;
    for (auto [name,value] : e.attributes.asKeyValueRange()) {
        content += '\0' + name + '=' + value;
        if (name == "id" || name == "name" || name == "type" || name == "Filepath" ||
            name == "TargetComp" || name == "FunctionName" || name == "target")
            key += name + "=" + value + '\0';
    }
    return {{"tag",e.tag},{"hash",digest(content)},{"key",key.isEmpty() ? QString() : digest(key)},
            {"parent",e.parent},{"at",e.begin}};
}
}

void IdentityBook::open(const QString &root)
{
    *this = {};
    if (root.isEmpty()) return;
    fileName = QDir(root).filePath(".hefw/identities.json");
    QFile file(fileName);
    if (!file.exists()) return;
    writable = file.open(QIODevice::ReadOnly);
    if (!writable) return;
    raw = file.readAll();
    const auto data = QJsonDocument::fromJson(raw).object();
    writable = data["version"].toInt() == 1 && data["documents"].isObject();
    if (writable) heads = saved = data["documents"].toObject();
}

void IdentityBook::prepare(const Change &change, const GameIndex &before)
{
    pending.clear();
    if (change.insertPath.isEmpty()) return;
    auto &hint = pending[change.insertPath];
    hint.digest = digest(change.replacements.value(change.insertPath));
    hint.start = change.insertStart;
    hint.end = change.insertEnd;
    for (auto ref : change.moving) {
        auto doc = before.files.constFind(ref.path);
        if (doc == before.files.cend() || ref.id < 0 || ref.id >= doc->elements.size()) continue;
        const auto &root = doc->elements.at(ref.id);
        for (int i = ref.id; i < doc->elements.size() && doc->elements.at(i).begin < root.end; ++i)
            hint.moved << doc->elements.at(i).uuid;
    }
}

void IdentityBook::move(const QString &from, const QString &to)
{
    pending.clear();
    for (const auto &path : heads.keys())
        if (path == from || path.startsWith(from + "/"))
            heads.insert(to + path.mid(from.size()), heads.take(path));
}

void IdentityBook::reconcile(GameIndex &index)
{
    renamed.clear();
    QSet<QString> taken, documents;
    QMap<QString,QStringList> missing, added;
    QMap<QString,QString> hashes;
    for (auto [path,doc] : std::as_const(index.files).asKeyValueRange()) {
        if (doc.malformed || doc.elements.isEmpty()) continue;
        hashes[path] = doc.digest.isEmpty() ? digest(doc.source) : doc.digest;
        if (!heads.contains(path)) added[hashes[path]] << path;
    }
    for (auto it = heads.begin(); it != heads.end(); ++it)
        if (!index.disk->names.contains(it.key().toCaseFolded()) || index.disk->names.value(it.key().toCaseFolded()) != it.key())
            missing[it.value().toObject()["digest"].toString()] << it.key();
    for (auto [hash,paths] : added.asKeyValueRange()) {
        if (paths.size() != 1 || missing.value(hash).size() != 1) continue;
        const auto old = missing.value(hash).first();
        renamed[old] = paths.first();
        heads.insert(paths.first(),heads.take(old));
    }
    // Reserve transferred subtrees before matching duplicates left behind at the source.
    for (auto [path,hint] : pending.asKeyValueRange())
        if (hashes.value(path) == hint.digest)
            for (const auto &id : hint.moved) taken.insert(id);

    const auto paths = index.files.keys();
    for (const auto &path : paths) {
        if (!hashes.contains(path)) continue;
        const auto hash = hashes.value(path);
        auto record = heads.value(path).toObject();
        // 沿用的文件已带有标识，核对后不再逐条写入。
        const auto &seen = *index.files.constFind(path);
        const auto listed = record["objects"].toArray();
        if (!seen.uuid.isEmpty() && record["id"].toString() == seen.uuid && record["digest"].toString() == hash
            && !pending.contains(path) && !documents.contains(seen.uuid) && listed.size() == seen.elements.size()
            && listed.first().toObject()["id"].toString() == seen.elements.first().uuid
            && listed.last().toObject()["id"].toString() == seen.elements.last().uuid
            && std::none_of(seen.elements.cbegin(),seen.elements.cend(),[&](const auto &e) { return e.uuid.isEmpty() || taken.contains(e.uuid); })) {
            documents.insert(seen.uuid);
            for (const auto &e : seen.elements) taken.insert(e.uuid);
            continue;
        }
        auto &doc = index.files[path];
        QString document = record["id"].toString();
        if (QUuid(document).isNull() || documents.contains(document)) document = uuid();
        documents.insert(document);
        doc.uuid = document;
        const auto rev = document + "/" + hash;
        const auto hint = pending.value(path);
        const bool inserting = hint.digest == hash;
        if (record["digest"].toString() != hash && !record.isEmpty())
            revisions[document+"/"+record["digest"].toString()] = record;
        if (!inserting && revisions.contains(rev)) record = revisions.value(rev);
        auto old = record["objects"].toArray();
        if (!inserting && record["id"].toString() == document && record["digest"].toString() == hash && old.size() == doc.elements.size()) {
            bool valid = true;
            QSet<QString> ids;
            for (auto &e : doc.elements) {
                e.uuid = old.at(e.ordinal).toObject()["id"].toString();
                if (QUuid(e.uuid).isNull() || ids.contains(e.uuid) || taken.contains(e.uuid)) { valid = false; break; }
                ids.insert(e.uuid);
            }
            if (valid) {
                taken.unite(ids);
                heads[path] = record;
                continue;
            }
        }
        QMultiMap<QString,int> tags, exact, keys;
        for (int i = 0; i < old.size(); ++i) {
            auto row = old[i].toObject();
            tags.insert(row["tag"].toString(),i);
            exact.insert(row["hash"].toString(),i);
            if (!row["key"].toString().isEmpty()) keys.insert(row["tag"].toString()+row["key"].toString(),i);
        }
        QList<QJsonObject> rows;
        int moved = 0;
        for (auto &e : doc.elements) {
            rows << describe(e);
            e.uuid.clear();
            if (inserting && e.begin >= hint.start && e.begin < hint.end) {
                e.uuid = hint.moved.value(moved++);
                if (e.uuid.isEmpty()) e.uuid = uuid();
                taken.insert(e.uuid);
            }
        }
        // Match exact content before edited objects can claim an unchanged sibling.
        for (int pass = 0; pass < 3; ++pass) {
            for (auto &e : doc.elements) {
                if (!e.uuid.isEmpty()) continue;
                auto &row = rows[e.ordinal];
                const auto key = row["key"].toString();
                if (pass == 1 && key.isEmpty()) continue;
                const auto &pool = pass == 0 ? exact : pass == 1 ? keys : tags;
                const QString lookup = pass == 0 ? row["hash"].toString() : pass == 1 ? e.tag + key : e.tag;
                int best = -1, score = -1;
                bool tie = false;
                for (auto it = pool.lowerBound(lookup); it != pool.end() && it.key() == lookup; ++it) {
                    const int i = it.value();
                    const auto candidate = old[i].toObject();
                    const auto id = candidate["id"].toString();
                    if (taken.contains(id) || QUuid(id).isNull()) continue;
                    const int p = candidate["parent"].toInt(-1);
                    const bool parent = e.parent < 0 ? p < 0 : p >= 0 && p < old.size()
                        && old[p].toObject()["id"].toString() == doc.elements.at(e.parent).uuid;
                    const bool neighbor = i && e.ordinal && old[i-1].toObject()["id"].toString() == doc.elements.at(e.ordinal-1).uuid;
                    if (pass == 2 && (!parent || (!neighbor && e.ordinal != i && tags.count(e.tag) > 1))) continue;
                    const int weight = 16*parent + 8*neighbor + 4*(i == e.ordinal) + 2*(candidate["at"].toInt() == e.begin);
                    if (weight > score) { score = weight; best = i; tie = false; }
                    else if (score == weight) tie = true;
                    if (weight == 30) break;
                }
                if (best >= 0 && !tie) {
                    e.uuid = old[best].toObject()["id"].toString();
                    taken.insert(e.uuid);
                }
            }
        }
        QJsonArray objects;
        for (auto &e : doc.elements) {
            if (e.uuid.isEmpty()) e.uuid = uuid();
            rows[e.ordinal]["id"] = e.uuid;
            objects.append(rows[e.ordinal]);
        }
        QJsonObject next{{"digest",hash},{"id",document},{"objects",objects}};
        heads[path] = next;
        if (revisions.contains(rev)) revisions[rev] = next;
    }
    pending.clear();
}

QString IdentityBook::publish(const QSet<QString> &dirty)
{
    if (fileName.isEmpty()) return {};
    if (!writable) return tr("身份文件不可读或版本不兼容，未覆盖");
    // Publish one consistent snapshot. Never persist half of a cross-file move.
    if (!dirty.isEmpty() || heads == saved) return {};
    if (!QDir().mkpath(QFileInfo(fileName).absolutePath())) return tr("无法创建 .hefw 目录");
    QLockFile lock(fileName + ".lock");
    if (!lock.tryLock()) return tr("身份文件正被其他进程使用");
    QFile current(fileName);
    if ((current.exists() && (!current.open(QIODevice::ReadOnly) || current.readAll() != raw))
        || (!current.exists() && !raw.isEmpty()))
        return tr("身份文件已在外部修改，请重新打开项目。未覆盖外部版本");
    current.close();
    const auto data = QJsonDocument(QJsonObject{{"version",1},{"documents",heads}}).toJson(QJsonDocument::Compact);
    QSaveFile out(fileName);
    if (!out.open(QIODevice::WriteOnly) || out.write(data) != data.size() || !out.commit())
        return tr("身份文件保存失败 · ") + out.errorString();
    saved = heads;
    raw = data;
    return {};
}
}
