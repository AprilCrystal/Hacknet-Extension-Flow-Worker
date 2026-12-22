#include "canvas/MapView.h"
#include <QActionGroup>
#include "MainWindow.h"
#include "ScintillaEditor.h"
#include "SearchPanel.h"
#include "DeleteDialog.h"
#include "RenameDialog.h"
#include "TerminalPanel.h"
#include "Theme.h"
#include "preview/GamePage.h"
#include "preview/PreviewPanel.h"
#include "preview/SimulationHost.h"
#include <QSortFilterProxyModel>
#include <QLineEdit>
#include <QComboBox>
#include "FileTabs.h"
#include "XmlAssist.h"
#include "CallsPanel.h"
#include "FlowEditor.h"
#include "ManagerPage.h"
#include "ProjectDialog.h"
#include "GamePanel.h"
#include "GameTestDialog.h"
#include "GameTestPanel.h"
#include <QMimeData>
#include <QApplication>
#include <QPushButton>
#include "project/Project.h"
#include "publishing/Publisher.h"
#include <QPlainTextEdit>
#include <QProgressDialog>
#include <QtConcurrent/QtConcurrentRun>
#include <QFutureWatcher>

#include <QDialogButtonBox>
#include <QFileDialog>
#include <QInputDialog>
#include <QFileSystemModel>
#include <QMessageBox>
#include <QRadioButton>
#include <QCloseEvent>
#include <QDockWidget>
#include <QGraphicsView>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QSettings>
#include <QScrollBar>
#include <QStandardItemModel>
#include <QStatusBar>
#include <QTabBar>
#include <QTabWidget>
#include <QTableView>
#include <QTableWidget>
#include <QToolBar>
#include <QToolButton>
#include <QTreeView>
#include <QTreeWidget>
#include <QTimer>
#include <QResizeEvent>
#include <QShortcut>
#include <QStyle>
#include <QAbstractFileIconProvider>

namespace hefw {
namespace {
constexpr int kLayoutVersion = 1;

using theme::Icon;
using theme::icon;

// 文件树图标。QFileSystemModel 在后台线程取图标，故全部预先构造。
class FileIcons final : public QAbstractFileIconProvider
{
public:
    QIcon icon(const QFileInfo &info) const override
    {
        if (info.isDir()) return m_folder;
        const auto it = m_files.constFind(info.suffix().toLower());
        return it == m_files.cend() ? m_other : *it;
    }
    QIcon icon(IconType type) const override { return type == Folder ? m_folder : m_other; }
private:
    static QHash<QString, QIcon> build()
    {
        QHash<QString, QIcon> icons;
        for (const QString s : {"xml", "hefw", "dll", "exe", "png", "jpg", "jpeg", "gif", "webp", "bmp", "svg", "ico",
                                "ogg", "mp3", "wav", "flac", "mp4", "webm", "mkv", "avi", "xnb", "zip", "bin", "dat", "pdf"})
            icons.insert(s, theme::fileIcon("a." + s));
        return icons;
    }
    const QIcon m_folder = theme::icon(Icon::Folder, theme::kAccent), m_other = theme::icon(Icon::Text);
    const QHash<QString, QIcon> m_files = build();
};

}

MainWindow::MainWindow(QSettings &workspace, QWidget *parent)
    : QMainWindow(parent), m_workspace(workspace)
{
    theme::install();
    theme::Colors saved;
    for (auto [key, value] : m_workspace.value("appearance/colors").toMap().asKeyValueRange())
        saved.insert(key, QColor(value.toString()));
    theme::apply(saved);
    setWindowTitle(tr("Hacknet Extension Flow Worker · M10"));
    setWindowIcon(icon(Icon::Flow, theme::kAccent));
    resize(1280, 800);
    setMinimumSize(640,440);
    setDockNestingEnabled(true);
    setCorner(Qt::BottomLeftCorner, Qt::LeftDockWidgetArea);
    setCorner(Qt::BottomRightCorner, Qt::RightDockWidgetArea);
    setStyleSheet(theme::styleSheet());
    connect(theme::notifier(), &theme::Notifier::changed, this, [this] { setStyleSheet(theme::styleSheet()); });

    auto *bar = addToolBar(tr("主工具栏"));
    bar->setIconSize(QSize(16, 16));
    bar->setObjectName("mainToolbar");
    bar->setMovable(false);
    bar->toggleViewAction()->setEnabled(false);
    auto *mark = new QLabel;
    mark->setPixmap(windowIcon().pixmap(QSize(20,20), devicePixelRatioF()));
    connect(theme::notifier(), &theme::Notifier::changed, mark, [this, mark] {
        setWindowIcon(icon(Icon::Flow, theme::kAccent));
        mark->setPixmap(windowIcon().pixmap(QSize(20,20), devicePixelRatioF()));
    });
    bar->addWidget(mark);
    auto *brand = new QLabel("HEFW");
    brand->setObjectName("brand");
    bar->addWidget(brand);
    auto *files = new QToolButton;
    files->setText(tr("文件"));
    files->setIcon(icon(Icon::Folder));
    files->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    files->setPopupMode(QToolButton::InstantPopup);
    auto *fileMenu = new QMenu(files);
    files->setMenu(fileMenu);
    bar->addWidget(files);
    auto *create = fileMenu->addAction(tr("新建项目…"), QKeySequence::New, this, [this] { initializeProject(true); });
    addAction(create);
    auto *open = fileMenu->addAction(tr("打开项目…"), QKeySequence("Ctrl+Shift+O"), this, [this] {
        const auto path = QFileDialog::getOpenFileName(this, tr("打开项目"),
            m_workspace.value("lastDirectory").toString(), tr("HEFW 项目 (*.hefw)"));
        if (!path.isEmpty())
            openProject(path);
    });
    addAction(open);
    auto *importProject = fileMenu->addAction(tr("导入扩展…"), QKeySequence("Ctrl+I"), this, [this] { initializeProject(false); });
    addAction(importProject);
    fileMenu->addSeparator();
    auto *createResource = fileMenu->addAction(tr("新建资源文件…"), this, [this] {
        if (m_projectFile.isEmpty()) return;
        const auto type = QInputDialog::getItem(this,tr("新建资源"),tr("文件类型"),Content::templates(),0,false);
        if (type.isEmpty()) return;
        const QDir root(QFileInfo(m_projectFile).absolutePath());
        const QMap<QString,QString> folders{{"Computer","Nodes"},{"Mission","Missions"},{"ConditionalActions","Actions"},
            {"Faction","Factions"},{"HackScript","HackScripts"},{"Theme","Themes"},{"Person","People"}};
        const auto dir = folders.value(type);
        const auto suffix = type == "HackScript" ? ".txt" : ".xml";
        auto proposed = root.filePath((root.exists(dir) && !dir.isEmpty() ? dir + "/" : "") + type + suffix);
        auto path = QFileDialog::getSaveFileName(this,tr("新建资源（仅新文件）"),proposed,tr("所有文件 (*)"));
        if (path.isEmpty()) return;
        if (QFileInfo(path).suffix().isEmpty() && !dir.isEmpty()) path += suffix;
        auto rel = root.relativeFilePath(QFileInfo(path).dir().canonicalPath());
        auto data = Content::templateText(type,QFileInfo(path).completeBaseName()).toUtf8();
        QFile file(path);
        if (rel == ".." || rel.startsWith("../") || QDir::isAbsolutePath(rel) ||
            (!dir.isEmpty() && !path.endsWith(suffix, Qt::CaseInsensitive)) ||
            !file.open(QIODevice::WriteOnly | QIODevice::NewOnly) || file.write(data) != data.size() || !file.flush()) {
            QMessageBox::warning(this,tr("创建失败"),tr("请在项目内选择新的文件名，并保留模板扩展名。"));
            return;
        }
        file.close();
        emit m_tabs->diskChanged();
        openFile(path);
    });
    createResource->setEnabled(false);
    createResource->setObjectName("createResource");
    m_switchTarget = fileMenu->addAction(tr("切换目标环境"), this, [this] {
        const bool pf = !m_tabs->pathfinder();
        auto error = Project::changeTarget(m_projectFile, pf);
        if (!error.isEmpty()) {
            QMessageBox::warning(this, tr("无法切换目标环境"), error);
            return;
        }
        m_tabs->setPathfinder(pf);
        m_target->setText(pf ? "Pathfinder" : tr("Hacknet 原版"));
        m_switchTarget->setText(pf ? tr("切换到 Hacknet 原版") : tr("切换到 Pathfinder"));
        statusBar()->showMessage(pf ? tr("正在索引 Plugins 目录…") : tr("正在重建原版索引…"), 3000);
    });
    m_switchTarget->setEnabled(false);
    m_switchTarget->setObjectName("switchTarget");
    m_publish = fileMenu->addAction(tr("发布扩展…"),this,&MainWindow::publishExtension);
    m_publish->setObjectName("publishExtension");
    m_publish->setEnabled(false);
    m_closeProject = fileMenu->addAction(tr("关闭项目"), this, [this] { setProject({}); });
    m_closeProject->setObjectName("closeProject");
    m_closeProject->setEnabled(false);

    auto *map = new MapView;
    m_tabs = new FileTabs(map, icon(Icon::Flow));
    setCentralWidget(m_tabs);
    // Keep the start actions in the map viewport so file tabs and docks stay usable.
    map->setProperty("startPage",true);
    auto *viewport = new QVBoxLayout(map->viewport());
    viewport->setContentsMargins(0,0,0,0);
    m_start = new QWidget;
    m_start->setObjectName("startPage");
    viewport->addWidget(m_start);
    auto *center = new QHBoxLayout(m_start);
    center->setContentsMargins(16,8,16,8);
    auto *body = new QWidget;
    body->setMaximumWidth(460);
    body->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Preferred);
    center->addWidget(body);
    auto *start = new QVBoxLayout(body);
    start->setContentsMargins(8,0,8,0);
    start->setSpacing(2);
    start->addStretch(4);
    auto *name = new QLabel("Hacknet Extension Flow Worker");
    name->setObjectName("startTitle");
    name->setContentsMargins(12,0,0,0);
    name->setWordWrap(true);
    name->setAlignment(Qt::AlignLeft);
    start->addWidget(name);
    auto *sub = new QLabel(tr("用流程图、调用表和源码编辑 Hacknet 扩展"));
    sub->setObjectName("startSub");
    sub->setContentsMargins(12,2,0,0);
    sub->setWordWrap(true);
    start->addWidget(sub);
    auto section = [start](const QString &text) {
        auto *label = new QLabel(text);
        label->setObjectName("startSection");
        label->setContentsMargins(12,0,0,4);
        start->addWidget(label);
        return label;
    };
    start->addSpacing(28);
    section(tr("开始"));
    auto launch = [start](QAction *command, Icon glyph, QString id) {
        auto *button = new QPushButton(icon(glyph, id == "startOpen" ? theme::kAccent : theme::kMuted), "  " + QString(command->text()).remove("…"));
        button->setObjectName(id);
        button->setAccessibleName(command->text());
        button->setCursor(Qt::PointingHandCursor);
        button->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Preferred);
        auto *row = new QHBoxLayout(button);
        row->setContentsMargins(0,0,14,0);
        auto *key = new QLabel(command->shortcut().toString(QKeySequence::NativeText));
        key->setObjectName("keyHint");
        key->setAttribute(Qt::WA_TransparentForMouseEvents);
        row->addStretch();
        row->addWidget(key);
        QObject::connect(button,&QPushButton::clicked,command,&QAction::trigger);
        start->addWidget(button);
    };
    launch(open,Icon::Folder,"startOpen");
    launch(create,Icon::New,"startCreate");
    launch(importProject,Icon::Import,"startImport");
    fileMenu->addAction(tr("外部更改与恢复…"), m_tabs, &FileTabs::reviewChanges);
    addAction(fileMenu->addAction(tr("XML 定义库…"), QKeySequence("Ctrl+Shift+D"), this, [this] { XmlAssist::library(m_tabs); }));
    fileMenu->addSeparator();
    auto *openDocument = fileMenu->addAction(tr("打开文件…"), QKeySequence::Open, this, [this] {
        auto paths = QFileDialog::getOpenFileNames(this, tr("打开文件"),
            m_workspace.value("lastDirectory").toString(), tr("所有文件 (*)"));
        for (const auto &path : paths)
            openFile(path);
    });
    addAction(openDocument);
    launch(openDocument,Icon::Folder,"startDocument");
    start->addSpacing(20);
    auto *recentTitle = section(tr("最近的项目"));
    auto *recent = new QPushButton(icon(Icon::Project), {});
    recent->setObjectName("recentProject");
    recent->setCursor(Qt::PointingHandCursor);
    recent->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    auto *recentRow = new QHBoxLayout(recent);
    recentRow->setContentsMargins(0,0,14,0);
    auto *recentPath = new QLabel;
    recentPath->setObjectName("recentPath");
    recentPath->setTextFormat(Qt::PlainText);
    recentPath->setAttribute(Qt::WA_TransparentForMouseEvents);
    recentRow->addStretch();
    recentRow->addWidget(recentPath);
    auto updateRecent = [this,recent,recentTitle,recentPath] {
        const auto path = m_workspace.value("lastProject").toString();
        const bool known = QFileInfo(path).isFile();
        recent->setVisible(known);
        recentTitle->setVisible(known);
        recent->setToolTip(QDir::toNativeSeparators(path));
        recent->setAccessibleName(tr("最近的项目 %1").arg(QFileInfo(path).completeBaseName()));
        recent->setText("  " + recent->fontMetrics().elidedText(QFileInfo(path).completeBaseName(),Qt::ElideMiddle,170).replace("&","&&"));
        recentPath->setText(recentPath->fontMetrics().elidedText(QDir::toNativeSeparators(QFileInfo(path).absolutePath()),Qt::ElideMiddle,190));
    };
    connect(recent,&QPushButton::clicked,this,[this] { openProject(m_workspace.value("lastProject").toString()); });
    connect(m_tabs,&FileTabs::rootChanged,this,updateRecent);
    updateRecent();
    start->addWidget(recent);
    start->addStretch(5);
    auto *save = fileMenu->addAction(icon(Icon::Save),tr("保存文件"), QKeySequence::Save, m_tabs, &FileTabs::saveCurrent);
    addAction(save);
    bar->addAction(save);
    bar->addSeparator();
    addAction(fileMenu->addAction(tr("全部保存"), QKeySequence("Ctrl+Shift+S"), m_tabs, &FileTabs::saveAll));
    auto *manage = new QToolButton;
    manage->setObjectName("manageButton");
    manage->setText(tr("管理"));
    manage->setIcon(icon(Icon::Layout));
    manage->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    manage->setPopupMode(QToolButton::InstantPopup);
    manage->setToolTip(tr("用表单管理节点、任务、阵营、人物和扩展信息"));
    manage->setEnabled(false);
    connect(m_tabs, &FileTabs::rootChanged, manage, [manage](const QString &root) { manage->setEnabled(!root.isEmpty()); });
    bar->addWidget(manage);
    auto *play = new QToolButton;
    play->setObjectName("playButton");
    play->setText(tr("游戏预览"));
    play->setIcon(icon(Icon::Eye));
    play->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    play->setToolTip(tr("节点地图、IRC、DHS、邮件和任务的实时预览（Ctrl+F5）"));
    play->setShortcut(QKeySequence("Ctrl+F5"));
    play->setEnabled(false);
    connect(m_tabs, &FileTabs::rootChanged, play, [play](const QString &root) { play->setEnabled(!root.isEmpty()); });
    bar->addWidget(play);
    auto *split = new QToolButton;
    split->setText(tr("分屏"));
    split->setIcon(icon(Icon::Split));
    split->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    split->setCheckable(true);
    split->setToolTip(tr("在 XML 左侧显示流程图"));
    connect(split, &QToolButton::toggled, m_tabs, &FileTabs::setSplit);
    bar->addWidget(split);
    addAction(fileMenu->addAction(tr("撤销"), QKeySequence::Undo, m_tabs, &FileTabs::undo));
    auto *redo = fileMenu->addAction(tr("重做"), m_tabs, &FileTabs::redo);
    redo->setShortcuts({QKeySequence("Ctrl+Y"), QKeySequence("Ctrl+Shift+Z")});
    addAction(redo);
    auto *locateFlow = new QAction(tr("在流程图中定位"), this);
    locateFlow->setObjectName("locateInFlow");
    locateFlow->setShortcut(QKeySequence("Ctrl+L"));
    connect(locateFlow, &QAction::triggered, this, [this] {
        if (auto *text = m_tabs->currentEditor())
            m_tabs->revealInFlow(m_tabs->elementAt(text), text->mapToGlobal(QPoint(text->width() / 4, 48)));
    });
    addAction(locateFlow);
    addAction(fileMenu->addAction(tr("关闭文件"), QKeySequence("Ctrl+W"), m_tabs, &FileTabs::closeCurrent));
    addAction(fileMenu->addAction(tr("下一个标签"), QKeySequence("Ctrl+Tab"), this, [this] { m_tabs->cycle(1); }));
    addAction(fileMenu->addAction(tr("上一个标签"), QKeySequence("Ctrl+Shift+Tab"), this, [this] { m_tabs->cycle(-1); }));
    setAcceptDrops(true);
    qApp->installEventFilter(this);

    m_tree = new QTreeView;
    m_tree->setObjectName("projectTree");
    auto *quickOpen = new QAction(m_tree);
    quickOpen->setShortcut(Qt::Key_Space);
    quickOpen->setShortcutContext(Qt::WidgetShortcut);
    m_tree->addAction(quickOpen);
    connect(quickOpen, &QAction::triggered, this, [this] {
        auto *model = qobject_cast<QFileSystemModel *>(m_tree->model());
        const auto index = m_tree->currentIndex();
        if (model && index.isValid() && !model->isDir(index)) {
            const auto path = model->filePath(index);
            if (path.endsWith(".hefw", Qt::CaseInsensitive))
                openProject(path);
            else
                m_tabs->openFile(path, true);
        }
    });
    connect(m_tree, &QTreeView::activated, this, [this](const QModelIndex &index) {
        auto *model = qobject_cast<QFileSystemModel *>(m_tree->model());
        if (model && !model->isDir(index))
            openFile(model->filePath(index));
    });
    auto *rename = new QAction(tr("重命名或移动…"), m_tree);
    rename->setObjectName("renameResource");
    rename->setShortcut(Qt::Key_F2);
    rename->setShortcutContext(Qt::WidgetShortcut);
    m_tree->addAction(rename);
    connect(rename, &QAction::triggered, this, [this] {
        auto *model = qobject_cast<QFileSystemModel *>(m_tree->model());
        if (model && m_tree->currentIndex().isValid())
            renameResource(model->filePath(m_tree->currentIndex()));
    });
    auto *erase = new QAction(tr("删除…"), m_tree);
    erase->setObjectName("deleteResource");
    erase->setShortcut(Qt::Key_Delete);
    erase->setShortcutContext(Qt::WidgetShortcut);
    m_tree->addAction(erase);
    connect(erase, &QAction::triggered, this, [this] {
        auto *model = qobject_cast<QFileSystemModel *>(m_tree->model());
        if (model && m_tree->currentIndex().isValid())
            deleteResource(model->filePath(m_tree->currentIndex()));
    });
    m_tree->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_tree, &QTreeView::customContextMenuRequested, this, [this, createResource, rename, erase](QPoint pos) {
        auto *model = qobject_cast<QFileSystemModel *>(m_tree->model());
        if (!model) return;
        QMenu menu(this);
        const auto idx = m_tree->indexAt(pos);
        if (idx.isValid() && !model->isDir(idx)) {
            const auto path = model->filePath(idx);
            const auto rel = QDir(QFileInfo(m_projectFile).absolutePath()).relativeFilePath(path);
            const auto kind = m_tabs->index().files.value(rel).kind;
            if (kind == ResourceKind::Computer || kind == ResourceKind::Faction ||
                kind == ResourceKind::HackScript || kind == ResourceKind::Actions) {
                menu.addAction(tr("打开资源视图"),this,[this,rel]{ m_tabs->openTimeline(rel); });
            }
            if (kind == ResourceKind::Computer || kind == ResourceKind::Faction || kind == ResourceKind::Mission ||
                kind == ResourceKind::Person || kind == ResourceKind::Extension)
                menu.addAction(tr("在管理器中打开"),this,[this,rel]{ m_tabs->manage(rel); });
            menu.addAction(tr("打开文件"),this,[this,path]{ openFile(path); });
            if (kind == ResourceKind::Theme)
                menu.addAction(tr("用作编辑器外观"),this,[this,path,rel]{ applyGameTheme(path,rel); });
        }
        if (idx.isValid()) {
            m_tree->setCurrentIndex(idx);
            menu.addAction(rename);
            menu.addAction(erase);
        }
        menu.addAction(createResource);
        menu.exec(m_tree->viewport()->mapToGlobal(pos));
    });
    m_tree->setHeaderHidden(true);
    m_tree->setUniformRowHeights(true);
    m_tree->setIndentation(16);
    m_tree->setTextElideMode(Qt::ElideMiddle);
    m_tree->setIconSize(QSize(16,16));
    auto *project = addPanel("project", tr("项目"), m_tree, Qt::LeftDockWidgetArea);
    connect(m_tabs, &FileTabs::revealRequested, this, [this, project](const QString &path) {
        auto *model = qobject_cast<QFileSystemModel *>(m_tree->model());
        if (!model)
            return;
        const auto index = model->index(path);
        if (!index.isValid())
            return;
        project->show();
        project->raise();
        m_tree->setCurrentIndex(index);
        m_tree->scrollTo(index);
        m_tree->setFocus();
    });
    auto *inspector = new QTabWidget;
    auto *output = new QTabWidget;
    auto *editor = new FlowEditor(m_tabs);
    // 管理器只有一页，按需创建。
    auto manager = [this, editor] {
        const auto key = tr("管理器");
        auto *page = qobject_cast<ManagerPage *>(m_tabs->toolPage(key));
        if (!page) page = new ManagerPage(m_tabs, editor);
        m_tabs->openTool(page, key, icon(Icon::Layout, theme::kGreen));
        return page;
    };
    m_tabs->manage = [this, manager](const QString &path) {
        static const QSet<ResourceKind> kinds{ResourceKind::Computer, ResourceKind::Mission, ResourceKind::Faction, ResourceKind::Person, ResourceKind::Extension};
        return kinds.contains(m_tabs->index().files.value(path).kind) && manager()->open(path);
    };
    auto *manageMenu = new QMenu(manage);
    manage->setMenu(manageMenu);
    for (const auto &[kind, name, keys] : {std::tuple{ResourceKind::Computer, tr("节点"), "Ctrl+Alt+1"}, {ResourceKind::Mission, tr("任务"), "Ctrl+Alt+2"},
            {ResourceKind::Faction, tr("阵营"), "Ctrl+Alt+3"}, {ResourceKind::Person, tr("人物"), "Ctrl+Alt+4"}, {ResourceKind::Extension, tr("扩展信息"), "Ctrl+Alt+5"}})
        addAction(manageMenu->addAction(name, QKeySequence(keys), this, [this, manager, kind = kind] { if (!m_projectFile.isEmpty()) manager()->setKind(kind); }));
    auto *calls = new CallsPanel(m_tabs, inspector, output);
    auto *structure = new GamePanel(m_tabs);
    inspector->addTab(structure, tr("结构"));
    inspector->addTab(calls->properties(), tr("属性"));

    auto *delays = new QTreeWidget;
    delays->setObjectName("delayedActions");
    delays->setHeaderLabel(tr("延迟动作"));
    delays->setRootIsDecorated(false);
    auto *host = new SimulationHost(m_tabs);
    auto game = [this, host] {
        const auto key = tr("游戏预览");
        auto *page = qobject_cast<GamePage *>(m_tabs->toolPage(key));
        if (!page) page = new GamePage(m_tabs, host);
        m_tabs->openTool(page, key, icon(Icon::Eye, theme::kBlue));
        return page;
    };
    m_tabs->preview = [game](const QString &path) { game()->visit(path); };
    connect(play, &QToolButton::clicked, this, [this, game] { if (!m_projectFile.isEmpty()) game(); });
    auto *preview = new PreviewPanel(m_tabs,host,inspector,delays);
    inspector->addTab(preview,tr("预览"));
    auto *details = addPanel("inspector", tr("检查器"), inspector, Qt::RightDockWidgetArea);
    auto *state = addPanel("state", tr("全局状态"), preview->statePanel(), Qt::RightDockWidgetArea);
    connect(structure, &GamePanel::flowReady, this, [this, delays](const FlowLayout &flow) {
        m_tabs->updateFlow(flow);
        delays->clear();
        QSet<QString> listed;
        for (const auto &section : flow.sections) {
            for (int i = 0; i < section.nodes.size(); ++i) {
                const auto &node = section.nodes.at(i);
                if (node.kind != FlowKind::Mounted)
                    continue;
                auto identity = node.path + "|" + QString::number(node.ordinal) + "|" + section.nodes.at(i+1).detail;
                if (listed.contains(identity)) continue;
                listed.insert(identity);
                auto *item = new QTreeWidgetItem(delays, {node.title + "   " + section.nodes.at(i+1).detail});
                item->setData(0, Qt::UserRole, section.path);
                item->setData(0, Qt::UserRole + 1, i);
                item->setToolTip(0, node.tooltip);
            }
        }
        delays->setHeaderLabel(tr("延迟动作  ·  %1").arg(delays->topLevelItemCount()));
    });
    connect(delays, &QTreeWidget::itemActivated, this, [this, map](QTreeWidgetItem *item) {
        m_tabs->showMap();
        map->focusNode(item->data(0, Qt::UserRole).toString(), item->data(0, Qt::UserRole + 1).toInt());
    });
    splitDockWidget(details, state, Qt::Vertical);

    auto *errors = new QTableView;
    auto *model = m_tabs->errors();
    errors->setEditTriggers(QAbstractItemView::NoEditTriggers);
    errors->setSelectionBehavior(QAbstractItemView::SelectRows);
    errors->verticalHeader()->hide();
    errors->setShowGrid(false);
    errors->setObjectName("diagnosticTable");
    errors->verticalHeader()->setDefaultSectionSize(28);
    errors->setWordWrap(false);
    errors->setTextElideMode(Qt::ElideMiddle);
    errors->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    auto *levels = new QSortFilterProxyModel(errors);
    levels->setSourceModel(model);
    levels->setFilterKeyColumn(0);
    auto *filter = new QSortFilterProxyModel(errors);
    filter->setSourceModel(levels);
    filter->setFilterKeyColumn(-1);
    filter->setFilterCaseSensitivity(Qt::CaseInsensitive);
    connect(errors, &QTableView::activated, m_tabs, [this,filter,levels](const QModelIndex &index) {
        m_tabs->showError(levels->mapToSource(filter->mapToSource(index)).row());
    });
    errors->setModel(filter);
    errors->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    errors->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    errors->horizontalHeader()->setMinimumSectionSize(42);
    errors->setColumnWidth(0, 62);
    errors->setColumnWidth(2, 160);
    errors->setColumnWidth(3, 48);
    errors->setColumnWidth(4, 64);
    auto *reports = new QWidget;
    auto *diagnostics = new QVBoxLayout(reports);
    diagnostics->setContentsMargins(0,0,0,0);
    diagnostics->setSpacing(0);
    auto *tools = new QHBoxLayout;
    tools->setContentsMargins(8,8,8,8);
    tools->setSpacing(8);
    auto *severity = new QComboBox;
    severity->setAccessibleName(tr("诊断级别"));
    severity->addItems({tr("全部级别"),tr("错误"),tr("警告")});
    auto *query = new QLineEdit;
    query->setObjectName("diagnosticSearch");
    query->setClearButtonEnabled(true);
    query->setAccessibleName(tr("筛选诊断"));
    query->setMinimumWidth(64);
    query->setPlaceholderText(tr("筛选说明、文件名或行号"));
    auto *summary = new QLabel;
    summary->setObjectName("diagnosticSummary");
    summary->setProperty("role", "muted");
    auto updateCount = [model,summary] {
        int count=0;
        for (int i=0; i<model->rowCount(); ++i) count += model->item(i,0)->text()==tr("错误");
        summary->setText(tr("错误 %1   警告 %2  ").arg(count).arg(model->rowCount()-count));
    };
    connect(m_tabs,&FileTabs::indexChanged,reports,updateCount);
    auto *delayCount = new QTimer(reports);
    delayCount->setSingleShot(true);
    connect(delayCount,&QTimer::timeout,reports,updateCount);
    connect(model,&QStandardItemModel::rowsInserted,reports,[delayCount]{ delayCount->start(30); });
    connect(model,&QStandardItemModel::rowsRemoved,reports,[delayCount]{ delayCount->start(30); });
    updateCount();
    connect(query,&QLineEdit::textChanged,filter,&QSortFilterProxyModel::setFilterFixedString);
    connect(severity,&QComboBox::currentIndexChanged,levels,[levels,severity](int i){
        levels->setFilterFixedString(i ? severity->currentText() : QString());
    });
    tools->addWidget(severity);
    tools->addWidget(query,1);
    tools->addWidget(summary);
    diagnostics->addLayout(tools);
    diagnostics->addWidget(errors);
    output->addTab(reports, tr("诊断"));
    output->addTab(calls, tr("调用表"));
    m_terminal = new TerminalPanel(m_workspace);
    output->addTab(m_terminal, tr("终端"));
    connect(m_tabs, &FileTabs::rootChanged, m_terminal, &TerminalPanel::setFolder);
    auto *search = new SearchPanel(m_tabs);
    output->addTab(search, tr("搜索"));
    m_test = new GameTest(m_workspace,this);
    auto *test = new GameTestPanel(m_tabs,m_test);
    output->addTab(test, tr("游戏测试"));
    auto *bottom = addPanel("output", tr("输出"), output, Qt::BottomDockWidgetArea);
    m_showTest = [this, output, test, bottom] {
        m_collapsed.remove(bottom);
        bottom->show();
        bottom->raise();
        output->setCurrentWidget(test);
    };
    const auto live = [this, test] { m_tabs->setLive(test->mission()); };
    connect(m_test, &GameTest::changed, this, live);
    connect(m_tabs, &FileTabs::indexChanged, this, live);
    connect(m_tabs, &FileTabs::nodeMenu, this, [this](QMenu *menu, ElementRef ref) {
        const auto kind = m_tabs->index().files.value(ref.path).kind;
        if (kind != ResourceKind::Mission && kind != ResourceKind::Extension) return;
        menu->addAction(kind == ResourceKind::Mission ? tr("从这里开始测试…") : tr("从头测试…"), this,
                        [this, path = kind == ResourceKind::Mission ? ref.path : QString()] { testInGame(path); })->setObjectName("testInGame");
    });

    auto find = [this, output, search, bottom](bool current) {
        m_collapsed.remove(bottom);
        bottom->show();
        bottom->raise();
        output->setCurrentWidget(search);
        search->begin(current);
    };
    auto command = [this, files](const QString &text, const char *name, const char *keys, auto call) {
        auto *action = files->menu()->addAction(text, QKeySequence(QLatin1String(keys)), this, call);
        action->setObjectName(name);
        addAction(action);
    };
    files->menu()->addSeparator();
    command(tr("在当前文件中查找"), "findInFile", "Ctrl+F", [find] { find(true); });
    command(tr("在项目中查找"), "findInProject", "Ctrl+Shift+F", [find] { find(false); });
    command(tr("格式化 XML"), "formatXml", "Shift+Alt+F", [this] {
        if (const auto error = m_tabs->formatCurrent(); !error.isEmpty()) statusBar()->showMessage(error, 6000);
    });
    command(tr("在游戏中从头测试…"), "testFromStart", "Ctrl+Shift+F5", [this] { testInGame({}); });
    command(tr("下一处"), "findNext", "F3", [search] { search->step(1); });
    command(tr("上一处"), "findPrevious", "Shift+F3", [search] { search->step(-1); });

    auto *panels = new QToolButton;
    panels->setIcon(icon(Icon::Layout));
    panels->setText(tr("面板"));
    panels->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    panels->setPopupMode(QToolButton::InstantPopup);
    auto *menu = new QMenu(panels);
    int index = 1;
    for (auto *dock : {project, details, state, bottom}) {
        auto *action = dock->toggleViewAction();
        action->setShortcut(QKeySequence(QString("Ctrl+%1").arg(index++)));
        addAction(action);
        menu->addAction(action);
    }
    auto *terminal = menu->addAction(tr("终端"), QKeySequence("Ctrl+`"), this, [this, output, bottom] {
        // 已在终端中时收起面板，否则打开并取得焦点。
        if (m_terminal->isAncestorOf(QApplication::focusWidget())) {
            bottom->hide();
            return;
        }
        m_collapsed.remove(bottom);
        bottom->show();
        bottom->raise();
        output->setCurrentWidget(m_terminal);
        m_terminal->begin();
    });
    terminal->setObjectName("showTerminal");
    addAction(terminal);
    menu->addSeparator();
    auto *notes = menu->addAction(tr("在画布上显示注释"));
    notes->setObjectName("showNotes");
    notes->setCheckable(true);
    notes->setChecked(m_workspace.value("showNotes",true).toBool());
    m_tabs->showNotes(notes->isChecked());
    connect(notes, &QAction::toggled, this, [this](bool on) {
        m_tabs->showNotes(on);
        m_workspace.setValue("showNotes",on);
    });
    // 两种语言的名称各用本身的写法，误切换后仍能找回。
    auto *language = menu->addMenu("语言 / Language");
    language->setObjectName("languageMenu");
    auto *languages = new QActionGroup(language);
    for (const auto &[code, name] : {std::pair{"zh", "中文"}, {"en", "English"}}) {
        auto *action = language->addAction(QString(name), this, [this, code = QString(code)] {
            if (m_workspace.value("language", "zh").toString() == code) return;
            m_workspace.setValue("language", code);
            statusBar()->showMessage(tr("语言将在重新启动后更换"), 8000);
        });
        action->setCheckable(true);
        action->setChecked(m_workspace.value("language", "zh").toString() == code);
        languages->addAction(action);
    }
    auto *look = menu->addMenu(tr("外观"));
    look->setObjectName("appearanceMenu");
    connect(look, &QMenu::aboutToShow, this, [this, look] {
        look->clear();
        const auto name = m_workspace.value("appearance/name").toString();
        auto entry = [&](const QString &text, bool on, auto call) {
            auto *action = look->addAction(text, this, call);
            action->setCheckable(true);
            action->setChecked(on);
        };
        entry(tr("默认暗色"), name.isEmpty(), [this] { setAppearance({}, {}); });
        if (!name.isEmpty()) entry(name, true, [] {});
        look->addSeparator();
        for (const auto &[path, doc] : m_tabs->index().files.asKeyValueRange())
            if (doc.kind == ResourceKind::Theme && path != name)
                look->addAction(QString(path).replace("&", "&&"), this, [this, path] {
                    applyGameTheme(QDir(QFileInfo(m_projectFile).absolutePath()).filePath(path), path);
                });
        look->addAction(tr("从主题文件选择…"), this, [this] {
            const auto path = QFileDialog::getOpenFileName(this, tr("选择 Hacknet 主题"), m_workspace.value("lastDirectory").toString(), tr("主题 (*.xml)"));
            if (!path.isEmpty()) applyGameTheme(path, QFileInfo(path).fileName());
        });
    });
    panels->setMenu(menu);
    bar->addWidget(panels);
    auto *reset = bar->addAction(icon(Icon::Reset), tr("恢复默认布局"), this, [this] {
        m_collapsed.clear();
        for (auto *d : findChildren<QDockWidget *>()) d->setProperty("autoCompact",false);
        restoreState(m_defaultLayout, kLayoutVersion);
        adaptPanels();
    });
    reset->setObjectName("resetLayout");
    menu->addSeparator();
    menu->addAction(reset);
    auto *space = new QWidget;
    space->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    bar->addWidget(space);
    auto *fit = bar->addAction(icon(Icon::Fit), tr("适应画布"), this, [this] {
        if (auto *view = m_tabs->visibleMap())
            view->fit();
    });
    auto *out = bar->addAction(icon(Icon::ZoomOut), tr("缩小"), this, [this] {
        if (auto *view = m_tabs->visibleMap())
            view->zoom(view->level() - 10);
    });
    auto *scale = new QLabel("100%");
    scale->setObjectName("zoomLevel");
    scale->setAlignment(Qt::AlignCenter);
    scale->setFixedWidth(46);
    auto *scaleItem = bar->addWidget(scale);
    auto *in = bar->addAction(icon(Icon::ZoomIn), tr("放大"), this, [this] {
        if (auto *view = m_tabs->visibleMap())
            view->zoom(view->level() + 10);
    });
    in->setObjectName("zoomIn");
    connect(m_tabs, &FileTabs::mapZoomChanged, scale, [scale](int level) {
        scale->setText(QString::number(level) + "%");
    });
    auto syncZoom = [this,fit,out,in,scaleItem] {
        bool visible = m_tabs->visibleMap() && (!m_projectFile.isEmpty() || !m_tabs->visibleMap()->model().sections.isEmpty());
        for (auto *action : {fit,out,in,scaleItem}) action->setVisible(visible);
    };
    syncZoom();
    connect(m_tabs,&FileTabs::rootChanged,this,syncZoom);
    connect(m_tabs, &FileTabs::activeFileChanged, this, syncZoom);
    connect(split, &QToolButton::toggled, this, syncZoom);
    m_location = new QLabel;
    m_location->setTextFormat(Qt::PlainText);
    m_location->setObjectName("location");
    m_location->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    statusBar()->setSizeGripEnabled(false);
    statusBar()->addWidget(m_location,1);
    updateLocation({});
    m_target = new QLabel;
    m_target->setObjectName("environment");
    statusBar()->addPermanentWidget(m_target);
    auto *mode = new QLabel;
    statusBar()->addPermanentWidget(mode);
    connect(m_tabs, &FileTabs::activeFileChanged, this, [this, mode](const QString &path) {
        mode->setText(path.isEmpty() ? (m_projectFile.isEmpty() ? QString() : tr("流程图")) :
                      QFileInfo(path).suffix().toUpper().left(12));
        if (m_ready) adaptPanels();
        updateLocation(path);
    });

    resizeDocks({project, details}, {220, 300}, Qt::Horizontal);
    resizeDocks({details, state}, {420, 240}, Qt::Vertical);
    resizeDocks({bottom}, {184}, Qt::Vertical);
    m_defaultLayout = saveState(kLayoutVersion);
    restoreGeometry(m_workspace.value("geometry").toByteArray());
    if (!restoreState(m_workspace.value("layout").toByteArray(), kLayoutVersion))
        restoreState(m_defaultLayout, kLayoutVersion);
    m_ready = true;
    QTimer::singleShot(0,this,[this,initial=findChild<QPushButton *>("startOpen")]{
        adaptPanels();
        if (initial->isVisible()) initial->setFocus(Qt::OtherFocusReason);
    });
}

void MainWindow::updateLocation(const QString &path)
{
    const auto file = path.isEmpty() ? m_projectFile : path;
    const auto full = QDir::toNativeSeparators(file);
    auto label = full;
    if (path.isEmpty() && !file.isEmpty()) label = QFileInfo(file).fileName();
    else if (!m_projectFile.isEmpty()) {
        auto dir = QFileInfo(m_projectFile).absoluteDir();
        const auto rel = dir.relativeFilePath(file);
        if (!rel.startsWith("../") && !QDir::isAbsolutePath(rel))
            label = dir.dirName() + "   /   " + rel;
    }
    if (file.isEmpty()) label = tr("就绪");
    m_location->setToolTip(full);
    m_location->setAccessibleName(label);
    m_location->setText(m_location->fontMetrics().elidedText(label,Qt::ElideMiddle,qMax(80,m_location->width()-16)));
}

void MainWindow::resizeEvent(QResizeEvent *event)
{
    QMainWindow::resizeEvent(event);
    if (m_ready) QTimer::singleShot(0,this,&MainWindow::adaptPanels);
}

void MainWindow::adaptPanels()
{
    if (!isVisible() || isMinimized()) return;
    auto collapse = [this](const char *id,bool compact) {
        auto *dock = findChild<QDockWidget *>(id);
        if (!dock || dock->isFloating()) return;
        if (!compact) {
            dock->setProperty("autoCompact",false);
            if (m_collapsed.remove(dock)) dock->show();
        } else if (!dock->property("autoCompact").toBool()) {
            dock->setProperty("autoCompact",true);
            if (dock->isVisible()) { m_collapsed.insert(dock); dock->hide(); }
        }
    };
    const bool welcome = m_projectFile.isEmpty() && m_tabs->activeMap() && m_start->isVisible();
    collapse("project",welcome || width() < 980);
    collapse("state",welcome || width() < 780);
    collapse("inspector",welcome || width() < 780);
    collapse("output",welcome || height() < 580);
}

void MainWindow::setAppearance(const QString &name, const theme::Colors &colors)
{
    QVariantMap stored;
    for (auto [key, color] : colors.asKeyValueRange()) stored.insert(key, color.name());
    m_workspace.setValue("appearance/name", name);
    m_workspace.setValue("appearance/colors", stored);
    theme::apply(colors);
}

// 保存推导后的颜色，源文件移动或删除后外观仍可恢复。
bool MainWindow::applyGameTheme(const QString &path, const QString &name)
{
    QFile file(path);
    QString error;
    int adjusted = 0;
    theme::Colors colors;
    // 主题正在编辑时使用当前内容。
    const auto open = m_tabs->texts().value(QFileInfo(path).canonicalFilePath());
    if (!open.isEmpty()) colors = theme::fromGame(open, &error, &adjusted);
    else if (!file.open(QIODevice::ReadOnly)) error = file.errorString();
    else colors = theme::fromGame(file.read(1024 * 1024), &error, &adjusted);
    if (!error.isEmpty()) {
        QMessageBox::warning(this, tr("无法使用此主题"), error);
        return false;
    }
    setAppearance(name, colors);
    statusBar()->showMessage(adjusted ? tr("已应用 %1，调亮了 %2 种颜色以保证可读").arg(name).arg(adjusted) : tr("已应用 %1").arg(name), 6000);
    return true;
}

void MainWindow::renameResource(const QString &path)
{
    if (m_projectFile.isEmpty()) return;
    const auto rel = QDir(m_tabs->projectRoot()).relativeFilePath(path);
    if (FileTabs::isFixed(rel)) {
        QMessageBox::information(this,tr("重命名或移动"),tr("ExtensionInfo.xml 和 HEFW 项目数据的位置是固定的，不能移动。"));
        return;
    }
    if (!m_tabs->dirtyPaths().isEmpty()) {
        if (QMessageBox::question(this,tr("重命名或移动"),tr("需要先保存全部修改。现在保存？"),
                QMessageBox::Save | QMessageBox::Cancel,QMessageBox::Save) != QMessageBox::Save || !m_tabs->saveAll())
            return;
    }
    if (!m_tabs->index().disk) {
        statusBar()->showMessage(tr("项目仍在索引，请稍后再试"),3000);
        return;
    }
    RenameDialog(m_tabs,rel,this).exec();
}

void MainWindow::deleteResource(const QString &path)
{
    if (m_projectFile.isEmpty()) return;
    const auto rel = QDir(m_tabs->projectRoot()).relativeFilePath(path);
    if (FileTabs::isFixed(rel)) {
        QMessageBox::information(this,tr("删除资源"),tr("ExtensionInfo.xml 和 HEFW 项目数据不能删除。"));
        return;
    }
    if (!m_tabs->index().disk) {
        statusBar()->showMessage(tr("项目仍在索引，请稍后再试"),3000);
        return;
    }
    DeleteDialog(m_tabs,rel,{},this).choose();
}

void MainWindow::publishExtension()
{
    if (m_projectFile.isEmpty()) return;
    if (!m_tabs->dirtyPaths().isEmpty()) {
        QMessageBox::information(this,tr("发布扩展"),tr("请先保存项目内的修改并处理文件冲突，然后再发布。"));
        return;
    }
    const auto root = m_tabs->projectRoot();
    const bool pf = m_tabs->pathfinder();
    auto parent = QFileDialog::getExistingDirectory(this,tr("选择输出父目录，将创建 %1 子目录").arg(QDir(root).dirName()),
                                                    m_workspace.value("publishParent",QFileInfo(root).absolutePath()).toString());
    if (parent.isEmpty()) return;
    QProgressDialog progress(tr("正在复制已保存的文件并检查发布副本…"),tr("取消"),0,0,this);
    progress.setWindowTitle(tr("发布扩展"));
    progress.setMinimumDuration(0);
    progress.setAutoClose(false);
    auto stop = std::make_shared<std::atomic_bool>(false);
    QFutureWatcher<Publication> task;
    connect(&task,&QFutureWatcher<Publication>::finished,&progress,&QDialog::accept);
    task.setFuture(QtConcurrent::run([root,parent,pf,stop] { return Publication::prepare(root,parent,pf,stop.get()); }));
    if (progress.exec() != QDialog::Accepted || progress.wasCanceled()) {
        stop->store(true);
        return;
    }
    auto result = task.result();
    if (!result.error.isEmpty()) {
        QMessageBox::warning(this,tr("未发布"),result.error);
        return;
    }
    QDialog review(this);
    review.setWindowTitle(tr("发布检查"));
    review.resize(740,510);
    auto *layout = new QVBoxLayout(&review);
    layout->setContentsMargins(16,16,16,16);
    layout->setSpacing(12);
    auto *summary = new QLabel(tr("%1   ·   %2 个文件   ·   %3   ·   %4 个错误   ·   %5 个警告\n%6")
        .arg(pf ? tr("PF  /  %1 个插件文件，%2 个注册项").arg(result.plugins).arg(result.registrations) : tr("原版"))
        .arg(result.files.size()).arg(QLocale().formattedDataSize(result.bytes))
        .arg(result.errors.size()).arg(result.warnings.size()).arg(QDir::toNativeSeparators(result.destination)));
    summary->setTextFormat(Qt::PlainText);
    summary->setWordWrap(true);
    layout->addWidget(summary);
    auto *tabs = new QTabWidget;
    layout->addWidget(tabs);
    auto page = [&](QString title, const QStringList &lines) {
        auto *text = new QPlainTextEdit;
        text->setReadOnly(true);
        text->setPlainText(lines.join('\n'));
        tabs->addTab(text,title);
    };
    QStringList report;
    for (const auto &s : std::as_const(result.errors)) report << tr("错误  ") + s;
    for (const auto &s : std::as_const(result.warnings)) report << tr("警告  ") + s;
    if (report.isEmpty()) report << tr("静态检查未发现问题。请在游戏中验证任务和插件行为。");
    page(tr("检查结果"),report);
    auto *manifest = new QTreeWidget;
    manifest->setObjectName("publishManifest");
    manifest->setHeaderLabels({tr("文件"),tr("说明")});
    manifest->setUniformRowHeights(true);
    const std::pair<Publication::Entry::State,QString> states[] = {
        {Publication::Entry::Generated,tr("运行时生成，勾选后才发布")},
        {Publication::Entry::Unread,tr("未能检查，按原样复制")},
        {Publication::Entry::Checked,tr("已检查")},
        {Publication::Entry::Copied,tr("仅复制")}};
    for (const auto &[state,title] : states) {
        auto *group = new QTreeWidgetItem;
        for (const auto &entry : std::as_const(result.manifest))
            if (entry.state == state) {
                auto *item = new QTreeWidgetItem(group,{entry.path,entry.note});
                if (state == Publication::Entry::Generated) item->setCheckState(0,Qt::Unchecked);
            }
        if (!group->childCount()) { delete group; continue; }
        group->setText(0,tr("%1 (%2)").arg(title).arg(group->childCount()));
        manifest->addTopLevelItem(group);
        group->setExpanded(true);
    }
    manifest->header()->setStretchLastSection(true);
    manifest->setColumnWidth(0,420);
    tabs->addTab(manifest,tr("发布清单 (%1)").arg(result.files.size()));
    page(tr("排除项 (%1)").arg(result.excluded.size()),result.excluded);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    auto *publish = buttons->addButton(result.errors.isEmpty() ? tr("发布副本") : tr("忽略错误并发布副本"),
                                       QDialogButtonBox::AcceptRole);
    publish->setObjectName("confirmPublish");
    publish->setProperty("primary", result.errors.isEmpty());
    publish->setAutoDefault(false);
    buttons->button(QDialogButtonBox::Cancel)->setText(tr("取消"));
    buttons->button(QDialogButtonBox::Cancel)->setDefault(true);
    layout->addWidget(buttons);
    connect(buttons,&QDialogButtonBox::accepted,&review,&QDialog::accept);
    connect(buttons,&QDialogButtonBox::rejected,&review,&QDialog::reject);
    if (review.exec() != QDialog::Accepted) return;
    if (root != m_tabs->projectRoot() || pf != m_tabs->pathfinder() || !m_tabs->dirtyPaths().isEmpty()) {
        QMessageBox::warning(this,tr("未发布"),tr("项目状态已改变，请重新检查。"));
        return;
    }
    QStringList omit;
    for (QTreeWidgetItemIterator it(manifest); *it; ++it)
        if ((*it)->parent() && (*it)->data(0,Qt::CheckStateRole).isValid() && (*it)->checkState(0) == Qt::Unchecked)
            omit << (*it)->text(0);
    auto error = result.commit(true,omit);
    if (!error.isEmpty()) QMessageBox::warning(this,tr("未发布"),error);
    else {
        m_workspace.setValue("publishParent",parent);
        QMessageBox::information(this,tr("已发布扩展"),QDir::toNativeSeparators(result.destination));
    }
}

void MainWindow::initializeProject(bool create)
{
    const auto dir = QFileDialog::getExistingDirectory(this,
        create ? tr("选择或新建空文件夹") : tr("选择包含 ExtensionInfo.xml 的扩展目录"),
        m_workspace.value("lastDirectory").toString());
    if (dir.isEmpty())
        return;

    if (create) {
        if (!QDir(dir).isEmpty(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot)) {
            QMessageBox::warning(this, tr("新建项目"), Project::create(dir).error);
            return;
        }
        ProjectDialog dialog(dir, this);
        while (dialog.exec() == QDialog::Accepted) {
            const auto result = Project::create(dir, dialog.setup());
            if (result.error.isEmpty()) {
                setProject(result.file, result.pathfinder);
                return;
            }
            QMessageBox::warning(this, dialog.windowTitle(), result.error);
        }
        return;
    }

    QDialog dialog(this);
    dialog.setWindowTitle(tr("导入扩展"));
    dialog.setMinimumWidth(460);
    auto *layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(20,18,20,16);
    layout->setSpacing(8);
    auto label = [layout](const QString &text, const char *role) {
        auto *item = new QLabel(text);
        item->setTextFormat(Qt::PlainText);
        item->setWordWrap(true);
        item->setProperty("role", role);
        layout->addWidget(item);
    };
    label(QDir(dir).dirName(), "heading");
    label(QDir::toNativeSeparators(dir), "muted");
    layout->addSpacing(12);
    label(tr("目标环境"), "body");
    auto *vanilla = new QRadioButton(tr("Hacknet 原版"));
    vanilla->setChecked(true);
    layout->addWidget(vanilla);
    auto *pf = new QRadioButton(tr("Pathfinder（扫描 Plugins 下的 DLL）"));
    // 先加入布局再勾选。没有共同父控件时，单选互斥不会生效。
    layout->addWidget(pf);
    if (QDir(dir).exists("Plugins"))
        pf->setChecked(true);
    layout->addSpacing(8);
    label(tr("仅新增 .hefw 项目配置，保留所有原始文件。"), "muted");
    layout->addSpacing(12);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setText(tr("导入"));
    buttons->button(QDialogButtonBox::Ok)->setProperty("primary", true);
    buttons->button(QDialogButtonBox::Cancel)->setText(tr("取消"));
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    if (dialog.exec() != QDialog::Accepted)
        return;
    const auto result = Project::importExtension(dir, pf->isChecked());
    if (!result.error.isEmpty())
        QMessageBox::warning(this, dialog.windowTitle(), result.error);
    else
        setProject(result.file, result.pathfinder);
}

void MainWindow::openProject(const QString &file)
{
    auto result = Project::open(file);
    if (result.targetMissing) {
        QMessageBox box(QMessageBox::Question,tr("选择目标环境"),tr("%1 没有写明目标环境。请选择此项目面向的环境，选择会写入项目配置。").arg(QFileInfo(file).fileName()),
                        QMessageBox::Cancel,this);
        box.setObjectName("chooseTarget");
        auto *vanilla = box.addButton(tr("Hacknet 原版"),QMessageBox::AcceptRole);
        auto *pf = box.addButton("Pathfinder",QMessageBox::AcceptRole);
        box.button(QMessageBox::Cancel)->setText(tr("取消"));
        box.exec();
        if (box.clickedButton() != vanilla && box.clickedButton() != pf) return;
        const auto error = Project::changeTarget(file,box.clickedButton() == pf);
        result = Project::open(file);
        if (!error.isEmpty()) result.error = error;
    }
    if (!result.error.isEmpty())
        QMessageBox::warning(this, tr("无法打开项目"), result.error);
    else
        setProject(result.file, result.pathfinder);
}

void MainWindow::setProject(const QString &file, bool pf)
{
    m_projectFile = file;
    if (!file.isEmpty()) m_workspace.setValue("lastProject",file);
    m_start->setVisible(file.isEmpty());
    m_switchTarget->setEnabled(!file.isEmpty());
    findChild<QAction *>("createResource")->setEnabled(!file.isEmpty());
    m_switchTarget->setText(pf ? tr("切换到 Hacknet 原版") : tr("切换到 Pathfinder"));
    auto *old = m_tree->model();
    auto *selection = m_tree->selectionModel();
    m_tree->setModel(nullptr);
    if (selection)
        selection->deleteLater();
    if (old)
        old->deleteLater();
    const bool loaded = !file.isEmpty();
    m_tabs->setProjectRoot(loaded ? QFileInfo(file).absolutePath() : QString(), pf);
    auto *map = m_tabs->activeMap();
    map->setProperty("hasProject", loaded);
    map->viewport()->update();
    m_publish->setEnabled(loaded);
    m_closeProject->setEnabled(loaded);
    m_target->setText(loaded ? (pf ? tr("Pathfinder") : tr("Hacknet 原版")) : QString());
    m_target->setToolTip(loaded ? QDir::toNativeSeparators(file) : tr("就绪"));
    updateLocation({});
    const auto title = tr("Hacknet Extension Flow Worker · M10");
    if (!loaded) {
        setWindowTitle(title);
        return;
    }
    const QFileInfo info(file);
    setWindowTitle(info.completeBaseName() + " — " + title);
    m_workspace.setValue("lastDirectory", info.absolutePath());
    auto *model = new QFileSystemModel(m_tree);
    static FileIcons icons;
    model->setIconProvider(&icons);
    model->setReadOnly(true);
    model->setFilter(QDir::AllDirs | QDir::Files | QDir::NoDotAndDotDot);
    const auto root = model->setRootPath(info.absolutePath());
    m_tree->setModel(model);
    m_tree->setRootIndex(root);
    for (int i = 1; i < model->columnCount(); ++i)
        m_tree->hideColumn(i);
    m_tree->sortByColumn(0, Qt::AscendingOrder);
    auto *dock = findChild<QDockWidget *>("project");
    if (!m_collapsed.contains(dock)) {
        dock->show();
        dock->raise();
    }
}

QDockWidget *MainWindow::addPanel(const QString &id, const QString &title,
                                  QWidget *content, Qt::DockWidgetArea area)
{
    auto *dock = new QDockWidget(title, this);
    dock->setObjectName(id);
    connect(dock,&QDockWidget::visibilityChanged,this,[this,dock](bool visible){
        if (visible) m_collapsed.remove(dock);
    });
    dock->setWidget(content);
    auto *caption = new QWidget;
    caption->setObjectName("caption");
    auto *row = new QHBoxLayout(caption);
    row->setContentsMargins(0, 0, 6, 0);
    row->setSpacing(0);
    if (auto *tabs = qobject_cast<QTabWidget *>(content)) {
        tabs->tabBar()->hide();
        auto *strip = new QTabBar;
        strip->setDrawBase(false);
        strip->setUsesScrollButtons(true);
        strip->setExpanding(false);
        for (int i = 0; i < tabs->count(); ++i) {
            if (!tabs->isTabEnabled(i)) continue;
            // 停用的页不显示，两侧序号可能不同。
            strip->setTabData(strip->addTab(tabs->tabText(i)), i);
        }
        connect(strip, &QTabBar::currentChanged, tabs, [strip, tabs](int i) { tabs->setCurrentIndex(strip->tabData(i).toInt()); });
        connect(tabs, &QTabWidget::currentChanged, strip, [strip](int page) {
            for (int i = 0; i < strip->count(); ++i)
                if (strip->tabData(i).toInt() == page) strip->setCurrentIndex(i);
        });
        row->addWidget(strip);
    } else {
        row->addSpacing(12);
        auto *heading = new QLabel(title);
        heading->setObjectName("captionTitle");
        row->addWidget(heading);
    }
    row->addStretch();
    row->addSpacing(8);
    auto *detach = new QToolButton;
    detach->setIcon(icon(Icon::Float));
    detach->setAccessibleName(title + tr(" 浮动或停靠"));
    detach->setToolTip(tr("浮动或停靠"));
    connect(detach, &QToolButton::clicked, dock, [dock] { dock->setFloating(!dock->isFloating()); });
    row->addWidget(detach);
    auto *close = new QToolButton;
    close->setIcon(icon(Icon::Close));
    close->setAccessibleName(tr("隐藏") + title);
    close->setToolTip(tr("隐藏面板"));
    connect(close, &QToolButton::clicked, dock, &QDockWidget::hide);
    row->addWidget(close);
    caption->setAttribute(Qt::WA_StyledBackground);
    // 停靠布局按 sizeHint 预留标题高度，仅设固定高度会盖住内容首行。
    constexpr int kCaptionHeight = 36;
    row->addStrut(kCaptionHeight);
    caption->setFixedHeight(kCaptionHeight);
    dock->setTitleBarWidget(caption);
    addDockWidget(area, dock);
    return dock;
}

void MainWindow::openFile(const QString &path)
{
    if (path.endsWith(".hefw", Qt::CaseInsensitive))
        openProject(path);
    else
        m_tabs->openFile(path);
}

bool MainWindow::eventFilter(QObject *object, QEvent *event)
{
    if (event->type() == QEvent::Resize && m_location && object == m_location)
        m_location->setText(m_location->fontMetrics().elidedText(m_location->accessibleName(),Qt::ElideMiddle,qMax(80,m_location->width()-16)));
    if (event->type() == QEvent::Resize && object->objectName() == "diagnosticTable") {
        auto *table = qobject_cast<QTableView *>(object);
        if (table && isAncestorOf(table)) {
            const int w = table->width();
            table->setColumnHidden(4,w < 510);
            table->setColumnWidth(2,qBound(84,w/4,160));
            if (auto *count = findChild<QLabel *>("diagnosticSummary")) count->setVisible(w >= 425);
        }
    }
    // 文本控件也会接受 URL，优先处理本地文件，避免把路径插进正文。
    if (event->type() == QEvent::DragEnter || event->type() == QEvent::DragMove ||
        event->type() == QEvent::Drop) {
        auto *widget = qobject_cast<QWidget *>(object);
        if (widget && widget != this && isAncestorOf(widget)) {
            auto *drop = static_cast<QDropEvent *>(event);
            if (drop->mimeData()->urls().value(0).isLocalFile()) {
                if (event->type() == QEvent::Drop)
                    dropEvent(drop);
                else {
                    drop->setDropAction(Qt::CopyAction);
                    drop->accept();
                }
                return true;
            }
        }
    }
    return QMainWindow::eventFilter(object, event);
}

void MainWindow::dragEnterEvent(QDragEnterEvent *event)
{
    for (const auto &url : event->mimeData()->urls())
        if (url.isLocalFile()) {
            event->acceptProposedAction();
            return;
        }
}

void MainWindow::dropEvent(QDropEvent *event)
{
    for (const auto &url : event->mimeData()->urls()) {
        if (url.isLocalFile() && QFileInfo(url.toLocalFile()).isFile()) {
            event->setDropAction(Qt::CopyAction);
            event->accept();
            openFile(url.toLocalFile());
        }
    }
}

void MainWindow::testInGame(const QString &target)
{
    if (m_projectFile.isEmpty()) return;
    GameTestDialog dialog(m_tabs,m_test,target,this);
    if (dialog.exec() != QDialog::Accepted) return;
    // 游戏读取磁盘上的文件，先保存全部改动。
    emit m_tabs->flushRequested();
    if (!m_tabs->dirtyPaths().isEmpty() && !m_tabs->saveAll()) {
        statusBar()->showMessage(tr("有文件没有保存，已取消启动游戏。"),6000);
        return;
    }
    m_showTest();
    m_test->start(dialog.route(),m_tabs->projectRoot());
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    if (!m_tabs->confirmExit() || (m_terminal->busy() &&
            QMessageBox::question(this, tr("结束终端"), tr("终端中还有程序在运行，会一并结束。继续？")) != QMessageBox::Yes) ||
        (m_test->running() &&
            QMessageBox::question(this, tr("结束测试"), tr("从 HEFW 启动的游戏还在运行，会一并关闭。继续？")) != QMessageBox::Yes)) {
        event->ignore();
        return;
    }
    QMainWindow::closeEvent(event);
    if (event->isAccepted()) {
        m_tabs->clearDrafts();
        // Responsive hiding is temporary. Restore the user's dock visibility in the saved layout.
        const auto folded = m_collapsed;
        for (auto *dock : folded) dock->show();
        m_workspace.setValue("geometry", saveGeometry());
        m_workspace.setValue("layout", saveState(kLayoutVersion));
        m_workspace.sync();
    }
}

}
