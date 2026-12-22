#include "GamePanel.h"
#include "FileTabs.h"
#include "Theme.h"

#include <QDir>
#include <QElapsedTimer>
#include <QHeaderView>
#include <QShortcut>
#include <QXmlStreamReader>
#include <QtConcurrent/QtConcurrentRun>

namespace hefw {

GamePanel::GamePanel(FileTabs *tabs) : m_tabs(tabs)
{
    setHeaderHidden(true);
    setIndentation(14);
    setUniformRowHeights(true);
    setExpandsOnDoubleClick(false);
    m_delay.setSingleShot(true);
    connect(&m_delay, &QTimer::timeout, this, &GamePanel::scan);
    connect(m_tabs, &FileTabs::rootChanged, this, [this](const QString &root) {
        m_root = root;
        ++m_revision;
        m_index = {};
        m_valid = {};
        m_cache = {};
        m_pause = 350;
        emit flowReady({});
        render();
        scan();
    });
    connect(m_tabs, &FileTabs::layoutChanged, this, [this] {
        auto flow = FlowLayout::build(m_valid, m_tabs->workspace(), &m_cache);
        flow.stale = m_job.isFinished() && m_job.future().resultCount() ? m_job.result().flow.stale : QSet<QString>{};
        emit flowReady(flow);
        if (m_busy)
            request();
    });
    connect(m_tabs, &FileTabs::sourcesChanged, this, &GamePanel::request);
    connect(m_tabs, &FileTabs::activeFileChanged, this, [this](const QString &path) {
        m_current = path;
        render();
    });
    connect(&m_job, &QFutureWatcher<Result>::finished, this, [this] {
        m_busy = false;
        if (m_started != m_revision) {
            if (!m_delay.isActive())
                scan();
            return;
        }
        QElapsedTimer apply;
        apply.start();
        const auto result = m_job.result();
        m_cache = result.cache;
        m_index = result.index;
        m_tabs->identities = result.identities;
        auto error = m_tabs->identities.publish(m_tabs->dirtyPaths());
        if (!error.isEmpty()) m_index.reports.append({{},1,"identity.invalid",error});
        m_valid = result.valid;
        emit flowReady(result.flow);
        m_tabs->setGameIndex(m_index);
        if (!result.identities.renamed.isEmpty()) m_tabs->remapWorkspace(result.identities.renamed);
        render();
        // 分析很快时缩短等待，大项目仍避免在连续输入中反复分析。
        m_pause = qBound(120, int(result.spent + apply.elapsed()) * 2, 350);
    });
    const auto reload = [this] {
        m_index.disk.reset();
        request();
    };
    new QShortcut(QKeySequence("F5"), this, reload);
    connect(m_tabs, &FileTabs::diskChanged, this, reload);
    connect(m_tabs, &FileTabs::refreshRequested, this, [this] {
        ++m_revision;
        if (!m_root.isEmpty()) m_delay.start(20);
    });
    connect(this, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *item) {
        const auto path = item->data(0, Qt::UserRole).toString();
        const int line = item->data(0, Qt::UserRole + 1).toInt();
        if (!path.isEmpty())
            m_tabs->navigate(QDir(m_root).filePath(path), line);
        else
            item->setExpanded(!item->isExpanded());
    });
    render();
}

void GamePanel::request()
{
    ++m_revision;
    if (!m_root.isEmpty())
        m_delay.start(m_pause);
}

void GamePanel::scan()
{
    if (m_root.isEmpty() || m_busy)
        return;
    m_busy = true;
    m_started = m_revision;
    m_job.setFuture(QtConcurrent::run([root = m_root, buffers = m_tabs->buffers(), layout = m_tabs->workspace(), pf = m_tabs->pathfinder(),
                                       refresh = !m_index.disk, previous = m_valid, last = m_index, cache = m_cache, identities = m_tabs->identities] {
        QElapsedTimer spent;
        spent.start();
        Result result;
        result.index = VanillaAdapter::scan(root, buffers, previous.disk, pf, refresh, {}, &last);
        result.identities = identities;
        result.identities.reconcile(result.index);
        result.valid = result.index;
        QSet<QString> stale;
        // 根标签尚未输完时，语义解析可能暂时无法判断原来的资源类型。
        for (auto [path, doc] : previous.files.asKeyValueRange()) {
            if (doc.kind == ResourceKind::HackScript || result.valid.files.contains(path) || !buffers.contains(path.toCaseFolded()))
                continue;
            QXmlStreamReader check(QString::fromUtf8(buffers.value(path.toCaseFolded())));
            while (!check.atEnd())
                check.readNext();
            if (check.hasError()) {
                result.valid.files.insert(path, doc);
                stale.insert(path);
            }
        }
        for (auto [path, doc] : result.valid.files.asKeyValueRange()) {
            if (!doc.malformed)
                continue;
            stale.insert(path);
            if (previous.files.contains(path))
                doc = previous.files.value(path);
        }
        result.cache = cache;
        result.flow = FlowLayout::build(result.valid, layout, &result.cache);
        result.flow.stale = stale;
        result.spent = spent.elapsed();
        return result;
    }));
}

void GamePanel::render()
{
    clear();
    auto add = [](QTreeWidgetItem *parent, QString title, QString path = {}, int line = 1) {
        auto *item = new QTreeWidgetItem(parent, {title.simplified().left(160)});
        item->setToolTip(0, title.left(2048).toHtmlEscaped());
        item->setData(0, Qt::UserRole, path);
        item->setData(0, Qt::UserRole + 1, line);
        return item;
    };
    auto *root = invisibleRootItem();
    if (m_root.isEmpty() || m_index.files.isEmpty()) {
        add(root, m_root.isEmpty() ? tr("未打开项目") : tr("暂无可用结构"));
        return;
    }
    const auto active = m_current.isEmpty() ? QString() : QDir(m_root).relativeFilePath(m_current);
    auto it = m_index.files.constFind(active);
    if (it == m_index.files.cend()) {
        const bool pf = m_index.disk && m_index.disk->pathfinder;
        if (pf) {
            const auto &mods = m_index.disk->mods;
            auto *group = add(root, tr("PF 插件 · %1 个 DLL / %2 个条目").arg(mods.plugins.size()).arg(mods.entries.size()));
            for (auto [path, info] : mods.plugins.asKeyValueRange()) {
                auto *plugin = add(group, QFileInfo(path).fileName() + "   " + info);
                plugin->setToolTip(0, (path + "\n" + info).toHtmlEscaped());
                for (const auto &e : mods.entries)
                    if (e.dll == path) {
                        auto *row = add(plugin, e.kind + "  ·  " + e.name);
                        row->setToolTip(0, (e.type + "\n" + e.fields.join(", ")).toHtmlEscaped());
                    }
            }
            for (const auto &warning : mods.warnings)
                add(group, warning)->setForeground(0, theme::kAccent);
            group->setExpanded(true);
        }
        for (auto kind : {ResourceKind::Extension, ResourceKind::Mission, ResourceKind::Actions, ResourceKind::Computer, ResourceKind::Faction, ResourceKind::HackScript, ResourceKind::Theme, ResourceKind::Person}) {

            QString title = kind == ResourceKind::Extension ? tr("扩展入口") :
                            kind == ResourceKind::Mission ? tr("任务") : kind == ResourceKind::Computer ? tr("计算机节点") :
                            kind == ResourceKind::Faction ? tr("阵营") : kind == ResourceKind::HackScript ? "HackScript" :
                            kind == ResourceKind::Theme ? tr("主题") : kind == ResourceKind::Person ? tr("人物") : tr("条件动作");
            auto *group = add(root, title);
            for (const auto &[path, doc] : std::as_const(m_index.files).asKeyValueRange())
                if (doc.kind == kind)
                    add(group, path, path);
            if (!group->childCount() && kind != ResourceKind::Mission && kind != ResourceKind::Actions && kind != ResourceKind::Extension) {
                delete group;
                continue;
            }
            group->setText(0, title + QString("  ·  %1").arg(group->childCount()));
            group->setExpanded(true);
        }
        return;
    }
    const auto &doc = it.value();
    if (doc.malformed) {
        add(root, tr("XML 语法错误，修复后更新结构"));
        return;
    }
    QList<QTreeWidgetItem *> nodes;
    for (const auto &e : doc.elements) {
        auto *parent = e.parent < 0 ? root : nodes.at(e.parent);
        QString title = e.tag;
        if (!e.plugin.isEmpty()) title += "  ·  PF";
        if (e.role == Role::Goal)
            title += "  ·  " + e.attributes.value("type");
        if (!e.text.isEmpty())
            title += "    " + e.text.left(160);
        if (e.role == Role::Script)
            title += tr("    步长 %1 秒").arg(e.delay);
        else if (e.delay > 0)
            title += tr("    延迟 %1 秒").arg(e.delay);
        auto *item = add(parent, title, active, e.line);
        item->setExpanded(e.parent < 1 || e.role == Role::Condition);
        if (e.role == Role::Condition || e.role == Role::Entry || e.role == Role::Next)
            item->setForeground(0, theme::kAccent);
        for (const auto &[key, value] : e.attributes.asKeyValueRange())
            add(item, "@" + key + "    " + value, active, e.line);
        for (auto [field,target] : e.links.asKeyValueRange())
            add(item, field + " → " + target, target)->setForeground(0, theme::kBlue);
        if (!e.target.isEmpty()) {
            auto *link = add(item, "→  " + e.target, e.target);
            link->setForeground(0, theme::kBlue);
            item->setExpanded(true);
        }
        nodes.append(item);
    }
    auto sources = m_index.callers.values(active);
    sources.removeDuplicates();
    if (!sources.isEmpty()) {
        auto *group = add(root, tr("引用此文件"));
        for (const auto &source : sources)
            add(group, source, source);
        group->setExpanded(true);
    }
}
}
