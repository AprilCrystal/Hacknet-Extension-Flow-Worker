#include "NetLayout.h"
#include <QFileInfo>
#include <QRandomGenerator>
#include <algorithm>
#include <cmath>
#include <numbers>

namespace hefw {
namespace {
// 两个节点的最小间距。
constexpr double kGap = 0.075;

// 结果只取决于文本，不同机器上一致。
quint32 seed(const QString &text)
{
    quint32 hash = 2166136261u;
    for (const auto byte : text.toUtf8()) hash = (hash ^ quint8(byte)) * 16777619u;
    return hash;
}
double distance(QPointF a, QPointF b) { return std::hypot(a.x() - b.x(), a.y() - b.y()); }
}

NetLayout NetLayout::build(const GameIndex &index)
{
    NetLayout out;
    auto add = [&](const NetNode &node) {
        if (out.nodes.contains(node.id)) return;
        out.nodes.insert(node.id, node);
        out.order.append(node.id);
    };
    auto taken = [&](QPointF at, const QString &self) {
        return std::any_of(out.nodes.cbegin(), out.nodes.cend(), [&](const NetNode &n) { return n.id != self && distance(n.location, at) <= kGap; });
    };
    auto scatter = [&](const QString &id) {
        QRandomGenerator random(seed(id));
        QPointF at;
        for (int i = 0; i < 50; ++i) {
            at = {random.generateDouble(), random.generateDouble()};
            if (!taken(at, id)) break;
        }
        return at;
    };
    add({"playercomp", index.computers.value("playercomp"), {}, "127.0.0.1", {}, {0.5, 0.5}, {}});

    // 先载入文件夹中的文件，再进入子文件夹，与游戏一致。
    QStringList paths;
    for (const auto &[path, doc] : index.files.asKeyValueRange())
        if (doc.kind == ResourceKind::Computer && !doc.malformed && !doc.elements.isEmpty()) paths.append(path);
    std::sort(paths.begin(), paths.end(), [](const QString &a, const QString &b) {
        const auto x = a.toCaseFolded().split('/'), y = b.toCaseFolded().split('/');
        for (int i = 0; i < qMin(x.size(), y.size()); ++i) {
            const bool deepA = i + 1 < x.size(), deepB = i + 1 < y.size();
            if (deepA != deepB) return deepB;
            if (x.at(i) != y.at(i)) return x.at(i) < y.at(i);
        }
        return x.size() < y.size();
    });
    QHash<QString, QString> alias;
    struct Late { QString id; const GameElement *element; };
    QList<Late> late;
    auto find = [&](const QString &text) {
        const auto key = text.trimmed().toCaseFolded();
        return out.nodes.contains(key) ? key : alias.value(key);
    };
    for (const auto &path : std::as_const(paths)) {
        const auto &doc = index.files.constFind(path).value();
        const auto &a = doc.elements.first().attributes;
        const auto id = a.value("id").trimmed().toCaseFolded();
        if (id.isEmpty()) continue;
        if (id == "playercomp") {
            out.nodes[id].name = a.value("name");
            for (const auto &e : doc.elements)
                if (!e.parent && (e.tag == "link" || e.tag == "dlink")) late.append({id,&e});
            continue;
        }
        NetNode node{id, path, a.value("name"), a.value("ip"), a.value("icon"), scatter(id), {}};
        for (const auto &e : doc.elements) {
            if (e.parent) continue;
            // link 只认已经载入的节点，dlink 和 positionNear 等全部载入后处理。
            if (e.tag == "link") {
                if (const auto to = find(e.attributes.value("target")); !to.isEmpty()) node.links.append(to);
            } else if (e.tag == "dlink" || e.tag == "positionNear") late.append({id, &e});
        }
        add(node);
        for (const auto &key : {node.ip, node.name})
            if (const auto k = key.trimmed().toCaseFolded(); !k.isEmpty() && !alias.contains(k)) alias.insert(k, id);
    }
    for (const auto &[id, e] : std::as_const(late)) {
        const auto &a = e->attributes;
        const auto to = find(a.value("target"));
        if (to.isEmpty()) continue;
        if (e->tag == "dlink" || e->tag == "link") {
            out.nodes[id].links.append(to);
            continue;
        }
        const auto center = out.nodes.value(to).location;
        const int position = a.value("position").toInt() + 1;
        int total = a.contains("total") ? a.value("total").toInt() : 3;
        const double extra = std::clamp(a.value("extraDistance").toDouble(), -1., 1.);
        const bool force = a.value("force").compare("true", Qt::CaseInsensitive) == 0;
        // 圈上位置较少时换算为三十等分，便于避让。
        int start = position;
        if (total < 20) {
            start = int(double(position) / qMax(1, total) * 30);
            total = 30;
        }
        QPointF at = scatter(id);
        for (int i = 0; i < 300; ++i) {
            const int p = start + i;
            const int cycle = qMax(0, p / total - 1);
            const double angle = double(p % total) / total * 2 * std::numbers::pi;
            const double radius = extra + 0.066 + cycle * 0.04;
            const QPointF spot(center.x() + std::cos(angle) * radius, center.y() + std::sin(angle) * radius * 1.9);
            if (spot.x() < 0 || spot.x() > 1 || spot.y() < 0 || spot.y() > 1) continue;
            if (!force && taken(spot, id)) continue;
            at = spot;
            break;
        }
        out.nodes[id].location = at;
    }
    if (!out.nodes.contains("jmail")) add({"jmail", {}, "JMail Email Server", {}, {}, {0.8, 0.2}, {}});
    return out;
}

QPointF NetLayout::position(const QString &id, const QString &sorting, const QStringList &visible, int frame) const
{
    const auto found = nodes.constFind(id);
    if (found == nodes.cend()) return {0.5, 0.5};
    const int shown = visible.size() + 1, total = order.size();
    auto place = [&](double x, double y) {
        const bool dense = shown > 60;
        return QPointF(std::clamp(x, dense ? 0.001 : 0.02, dense ? 0.999 : 0.98), std::clamp(y, dense ? 0.002 : 0.02, dense ? 0.98 : 0.93));
    };
    if (sorting == "scatter") return {std::clamp(found->location.x(), 0., 1.), std::clamp(found->location.y(), 0., 1.)};
    if (sorting == "chaos") {
        // 游戏中每一帧都会换位置。
        QRandomGenerator random(seed(id + QString::number(frame)));
        const double x = random.generateDouble();
        return {x, random.generateDouble()};
    }
    if (sorting == "scangrid" || sorting == "seqgrid" || sorting == "sequencegrid" || sorting == "sequence grid") {
        const int rows = shown > 150 ? 9 : shown > 110 ? 8 : shown > 80 ? 7 : shown > 50 ? 6 : 5;
        const int amount = shown > 50 ? shown : shown + (total - shown) / 8;
        int columns = qMax(3, amount / rows + 2);
        const int at = id == "playercomp" ? 0 : qMax(0, int(visible.indexOf(id)) + 1);
        int column = at / rows;
        if (shown > 150) {
            column = int(double(at) / rows + 0.5);
            ++columns;
        }
        return place(column / (columns - 2.), at % rows / (rows - 1.));
    }
    const int rows = shown > 150 ? 9 : shown > 60 ? 7 : 5;
    int columns = total / rows + 1;
    const int at = order.indexOf(id);
    int column = at / rows;
    if (total > rows * columns - 10) {
        column = int(double(at) / rows + 0.5);
        ++columns;
    }
    return place(columns > 2 ? column / (columns - 2.) : 0, at % rows / (rows - 1.));
}
}
