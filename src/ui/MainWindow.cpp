#include "canvas/MapView.h"
#include "MainWindow.h"
#include "preview/PreviewPanel.h"
#include <QSortFilterProxyModel>
#include <QLineEdit>
#include <QComboBox>
#include "FileTabs.h"
#include "XmlAssist.h"
#include "CallsPanel.h"
#include "GamePanel.h"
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
#include <QTimer>
#include <QResizeEvent>
#include <QShortcut>
#include <QStyle>

namespace hefw {
namespace {
constexpr int kLayoutVersion = 1;

enum class Glyph { Flow, Folder, Float, Close, Layout, Reset, ZoomIn, ZoomOut, Split, Import, New, Save };

QIcon icon(Glyph type)
{
    QPixmap pixmap(32, 32);
    pixmap.fill(Qt::transparent);
    QPainter p(&pixmap);
    p.scale(2, 2);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(QColor("#c2c3c6"), 1.25));
    switch (type) {
    case Glyph::Split:
        p.drawRoundedRect(QRectF(1,2,14,12),1,1);
        p.drawLine(8,2,8,14);
        break;
    case Glyph::Import:
        p.drawPolyline(QPolygon{{2,10},{2,14},{14,14},{14,10}});
        p.drawLine(8,1,8,10);
        p.drawPolyline(QPolygon{{4,6},{8,10},{12,6}});
        break;
    case Glyph::New:
        p.drawPolyline(QPolygon{{9,14},{2,14},{2,1},{10,1},{14,5},{14,8}});
        p.drawPolyline(QPolygon{{10,1},{10,5},{14,5}});
        p.drawLine(12,9,12,15);
        p.drawLine(9,12,15,12);
        break;
    case Glyph::Save:
        p.drawPolygon(QPolygon{{2,2},{11,2},{14,5},{14,14},{2,14}});
        p.drawRect(5,9,6,5);
        p.drawLine(5,5,9,5);
        break;
    case Glyph::Flow:
        p.setPen(QPen(QColor("#e5ad63"), 1.5));
        p.drawLine(4, 5, 4, 11);
        p.drawPolyline(QPolygon{{4, 7}, {12, 7}, {12, 11}});
        for (auto point : {QPoint(4, 3), QPoint(4, 13), QPoint(12, 13)})
            p.drawRect(QRectF(point.x() - 1.6, point.y() - 1.6, 3.2, 3.2));
        break;
    case Glyph::Folder:
        p.drawPolygon(QPolygon{{1, 3}, {6, 3}, {8, 5}, {15, 5}, {15, 13}, {1, 13}});
        break;
    case Glyph::Float:
        p.drawRect(3, 6, 8, 7);
        p.drawPolyline(QPolygon{{6, 4}, {6, 3}, {13, 3}, {13, 10}, {12, 10}});
        break;
    case Glyph::Close:
        p.drawLine(4, 4, 12, 12);
        p.drawLine(4, 12, 12, 4);
        break;
    case Glyph::Layout:
        p.drawRect(1, 2, 14, 12);
        p.drawLine(5, 2, 5, 14);
        p.drawLine(5, 10, 15, 10);
        break;
    case Glyph::Reset:
        p.drawArc(3, 3, 10, 10, 140 * 16, -285 * 16);
        p.drawPolyline(QPolygon{{3, 2}, {3, 6}, {7, 6}});
        break;
    case Glyph::ZoomIn:
        p.drawLine(8, 3, 8, 13);
        [[fallthrough]];
    case Glyph::ZoomOut:
        p.drawLine(3, 8, 13, 8);
        break;
    }
    p.end();
    pixmap.setDevicePixelRatio(2);
    return QIcon(pixmap);
}

QLabel *hint(const QString &text)
{
    auto *label = new QLabel(text);
    label->setAlignment(Qt::AlignCenter);
    label->setProperty("hint", true);
    return label;
}


}

MainWindow::MainWindow(QSettings &workspace, QWidget *parent)
    : QMainWindow(parent), m_workspace(workspace)
{
    setWindowTitle(tr("Hacknet Extension Flow Worker · M10"));
    setWindowIcon(icon(Glyph::Flow));
    resize(1280, 800);
    setMinimumSize(640,440);
    setDockNestingEnabled(true);
    setCorner(Qt::BottomLeftCorner, Qt::LeftDockWidgetArea);
    setCorner(Qt::BottomRightCorner, Qt::RightDockWidgetArea);
    setStyleSheet(R"(
        QWidget { color: #d5d8dc; font: 13px "Segoe UI", "Microsoft YaHei UI", sans-serif; }
        QToolTip { background: #303339; color:#ebedf0; border:1px solid #52565d; padding:5px; }
        QScrollBar:vertical { background:#202225; width:11px; margin:0; }
        QScrollBar:horizontal { background:#202225; height:11px; margin:0; }
        QScrollBar::handle { background:#484c53; min-width:22px; min-height:22px; border:2px solid #202225; border-radius:4px; }
        QScrollBar::handle:hover { background:#717781; }
        QScrollBar::add-line,QScrollBar::sub-line { width:0; height:0; }
        QScrollBar::add-page,QScrollBar::sub-page { background:transparent; }
        QSplitter::handle { background:#131416; }
        QSplitter::handle:hover { background:#b78952; }
        QAbstractItemView { selection-background-color:#504332; selection-color:#fff; }
        QTreeView::item:hover:!selected, QTableView::item:hover:!selected { background:#303338; }
        QTableView::item { padding:0 6px; }
        QToolButton:focus, QComboBox:focus, QLineEdit:focus, QPushButton:focus { border:1px solid #e5ad63; }
        QWidget#startPage { background:transparent; }
        #startPage QLabel#startTitle { color:#f0f1f3; font-size:24px; font-weight:600; }
        #startPage QLabel#startSub { color:#a6abb3; font-size:13px; }
        #startPage QPushButton { background:transparent; border:1px solid transparent; border-radius:3px;
            padding:7px 10px; text-align:left; color:#e1e4e9; font-size:14px; }
        #startPage QPushButton:hover { background:#292c30; }
        #startPage QPushButton:focus { background:#292c30; border-color:#ce9b58; }
        #startPage QLabel#keyHint { color:#979ea9; background:transparent; font:12px "Consolas"; }
        #startPage QPushButton#startOpen { color:#efb968; }
        QToolBar::separator { width:1px; background:#43464b; margin:7px 5px; }
        QDialog { background: #232427; }
        QDialog QPushButton { background: #414247; padding: 6px 18px; }
        QDialog QPushButton:hover { background: #514333; }
        QMainWindow, QMainWindow::separator { background: #101113; }
        QMainWindow::separator { width: 3px; height: 3px; }
        QMainWindow::separator:hover { background: #bf945c; }
        QDockWidget, QAbstractItemView, QTabWidget::pane, QLabel[hint="true"] {
            background: #232427; border: none;
        }
        QToolBar, QStatusBar, QWidget#caption, QTabBar {
            background: #292a2d; border: none;
        }
        QToolBar { spacing: 4px; padding: 3px 8px; border-bottom: 1px solid #111214; }
        QLabel#brand { font: bold 16px "Consolas"; padding: 0 12px 0 5px; }
        QLabel[hint="true"] { color: #929498; }
        QToolButton { padding: 3px; border: 1px solid transparent; border-radius:3px; }
        QToolBar QToolButton { padding: 4px 6px; }
        QToolBar QToolButton:checked { background:#40372d; }
        QToolButton:focus { border-color:#e5ad63; }
        QToolButton:hover, QMenu::item:selected { background: #414247; }
        QToolButton::menu-indicator { image: none; }
        QMenu { background: #2b2c30; border: 1px solid #494a4e; padding: 4px; }
        QMenu::item { padding: 5px 28px; }
        QTabBar::tab { padding: 6px 12px; color: #a7a8ac; border-bottom: 2px solid transparent; }
        QTabBar::tab:selected { color: #eeeeee; border-bottom-color: #d4a260; }
        QTabBar::tab:hover { background: #343539; }
        QTabWidget::tab-bar { left: 0; }
        QHeaderView::section { background: #252629; color: #999ba0; padding: 4px 9px;
            border: none; border-right: 1px solid #393a3e; }
        QTextBrowser { background:#1d1f22; border:none; padding:5px; }
        QComboBox, QLineEdit { background:#292b2e; border:1px solid #3b3d40; padding:4px 6px; color:#e1e3e6; }
        QComboBox QAbstractItemView { background:#282a2d; selection-background-color:#524432; }
        QToolButton:disabled { color:#787a7f; }
        QTreeWidget#simulationState::item { height:22px; }
        QGraphicsView { border: none; }
        QStatusBar { border-top: 1px solid #111214; padding: 0 8px; }
        QStatusBar::item { border: none; }
        QStatusBar QLabel { color:#b7bdc5; font-size:12px; padding:3px 6px; }
        QStatusBar QLabel#location { color:#adb3bc; }
        QStatusBar QLabel#environment { color:#e4b679; }
    )");

    auto *bar = addToolBar(tr("主工具栏"));
    bar->setIconSize(QSize(16, 16));
    bar->setObjectName("mainToolbar");
    bar->setMovable(false);
    bar->toggleViewAction()->setEnabled(false);
    auto *mark = new QLabel;
    mark->setPixmap(windowIcon().pixmap(20));
    bar->addWidget(mark);
    auto *brand = new QLabel("HEFW");
    brand->setObjectName("brand");
    bar->addWidget(brand);
    auto *files = new QToolButton;
    files->setText(tr("文件"));
    files->setIcon(icon(Glyph::Folder));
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
    m_tabs = new FileTabs(map, icon(Glyph::Flow));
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
    body->setMaximumWidth(410);
    body->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Preferred);
    center->addWidget(body);
    auto *start = new QVBoxLayout(body);
    start->setContentsMargins(8,0,8,0);
    start->setSpacing(4);
    start->addStretch(4);
    auto *name = new QLabel("Hacknet Extension Flow Worker");
    name->setObjectName("startTitle");
    name->setContentsMargins(10,0,0,0);
    name->setWordWrap(true);
    name->setAlignment(Qt::AlignLeft);
    start->addWidget(name);
    auto *sub = new QLabel(tr("扩展流程编辑器    /    M10"));
    sub->setObjectName("startSub");
    sub->setContentsMargins(10,0,0,0);
    start->addWidget(sub);
    start->addSpacing(16);
    auto launch = [start](QAction *command, Glyph glyph, QString id) {
        auto *button = new QPushButton(icon(glyph), "  " + QString(command->text()).remove("…"));
        button->setObjectName(id);
        button->setAccessibleName(command->text());
        button->setCursor(Qt::PointingHandCursor);
        button->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Preferred);
        auto *row = new QHBoxLayout(button);
        row->setContentsMargins(0,0,12,0);
        auto *key = new QLabel(command->shortcut().toString(QKeySequence::NativeText));
        key->setObjectName("keyHint");
        key->setAttribute(Qt::WA_TransparentForMouseEvents);
        row->addStretch();
        row->addWidget(key);
        QObject::connect(button,&QPushButton::clicked,command,&QAction::trigger);
        start->addWidget(button);
    };
    launch(open,Glyph::Folder,"startOpen");
    launch(create,Glyph::New,"startCreate");
    launch(importProject,Glyph::Import,"startImport");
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
    launch(openDocument,Glyph::Folder,"startDocument");
    auto *recent = new QPushButton;
    recent->setObjectName("recentProject");
    recent->setCursor(Qt::PointingHandCursor);
    recent->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    recent->setStyleSheet("QPushButton#recentProject {color:#b1b8c3; font-size:13px; text-align:left;}");
    auto updateRecent = [this,recent] {
        const auto path = m_workspace.value("lastProject").toString();
        recent->setVisible(QFileInfo(path).isFile());
        recent->setToolTip(QDir::toNativeSeparators(path));
        recent->setText(tr("最近打开    ") + recent->fontMetrics().elidedText(QFileInfo(path).fileName(),Qt::ElideMiddle,260).replace("&","&&"));
    };
    connect(recent,&QPushButton::clicked,this,[this] { openProject(m_workspace.value("lastProject").toString()); });
    connect(m_tabs,&FileTabs::rootChanged,this,updateRecent);
    updateRecent();
    start->addSpacing(8);
    start->addWidget(recent);
    start->addStretch(5);
    auto *save = fileMenu->addAction(icon(Glyph::Save),tr("保存文件"), QKeySequence::Save, m_tabs, &FileTabs::saveCurrent);
    addAction(save);
    bar->addAction(save);
    bar->addSeparator();
    addAction(fileMenu->addAction(tr("全部保存"), QKeySequence("Ctrl+Shift+S"), m_tabs, &FileTabs::saveAll));
    auto *split = new QToolButton;
    split->setText(tr("分屏"));
    split->setIcon(icon(Glyph::Split));
    split->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    split->setCheckable(true);
    split->setToolTip(tr("在 XML 左侧显示流程图"));
    connect(split, &QToolButton::toggled, m_tabs, &FileTabs::setSplit);
    bar->addWidget(split);
    addAction(fileMenu->addAction(tr("撤销"), QKeySequence::Undo, m_tabs, &FileTabs::undo));
    auto *redo = fileMenu->addAction(tr("重做"), m_tabs, &FileTabs::redo);
    redo->setShortcuts({QKeySequence("Ctrl+Y"), QKeySequence("Ctrl+Shift+Z")});
    addAction(redo);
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
    m_tree->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_tree, &QTreeView::customContextMenuRequested, this, [this, createResource](QPoint pos) {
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
            menu.addAction(tr("打开文件"),this,[this,path]{ openFile(path); });
        }
        menu.addAction(createResource);
        menu.exec(m_tree->viewport()->mapToGlobal(pos));
    });
    m_tree->setHeaderHidden(true);
    m_tree->setUniformRowHeights(true);
    m_tree->setIndentation(16);
    m_tree->setTextElideMode(Qt::ElideMiddle);
    m_tree->setIconSize(QSize(16,16));
    m_tree->setStyleSheet("QTreeView::item { height: 25px; padding-left:2px; }"
                          "QTreeView::item:selected { background: #514333; color: white; }");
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
    auto *calls = new CallsPanel(m_tabs, inspector, output);
    auto *structure = new GamePanel(m_tabs);
    inspector->addTab(structure, tr("结构"));
    inspector->addTab(calls->properties(), tr("属性"));

    auto *delays = new QTreeWidget;
    delays->setObjectName("delayedActions");
    delays->setHeaderLabel(tr("延迟动作"));
    delays->setRootIsDecorated(false);
    delays->setStyleSheet("QTreeWidget::item { height: 23px; }");
    auto *preview = new PreviewPanel(m_tabs,inspector,delays);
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
    errors->verticalHeader()->setDefaultSectionSize(25);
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
    errors->setColumnWidth(4, 48);
    auto *reports = new QWidget;
    auto *diagnostics = new QVBoxLayout(reports);
    diagnostics->setContentsMargins(0,0,0,0);
    diagnostics->setSpacing(0);
    auto *tools = new QHBoxLayout;
    tools->setContentsMargins(8,4,8,4);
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
    summary->setStyleSheet("color:#bbc0c8;");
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
    output->addTab(hint(tr("未启动终端")), tr("终端"));
    output->addTab(new QTreeView, tr("搜索"));
    output->setTabEnabled(2,false);
    output->setTabEnabled(3,false);
    auto *bottom = addPanel("output", tr("输出"), output, Qt::BottomDockWidgetArea);

    auto *panels = new QToolButton;
    panels->setIcon(icon(Glyph::Layout));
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
    panels->setMenu(menu);
    bar->addWidget(panels);
    auto *reset = bar->addAction(icon(Glyph::Reset), tr("恢复默认布局"), this, [this] {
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
    auto *fit = bar->addAction(tr("适应画布"), this, [this] {
        if (auto *view = m_tabs->visibleMap())
            view->fit();
    });
    auto *out = bar->addAction(icon(Glyph::ZoomOut), tr("缩小"), this, [this] {
        if (auto *view = m_tabs->visibleMap())
            view->zoom(view->level() - 10);
    });
    auto *scale = new QLabel("100%");
    scale->setAlignment(Qt::AlignCenter);
    scale->setFixedWidth(46);
    auto *scaleItem = bar->addWidget(scale);
    auto *in = bar->addAction(icon(Glyph::ZoomIn), tr("放大"), this, [this] {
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
    review.setStyleSheet("QPlainTextEdit { background:#191b1e; color:#d9dcdf; border:1px solid #393c40; padding:9px; selection-background-color:#554431; }"
                         "QPushButton { background:#34363a; border:1px solid #505359; padding:6px 16px; }"
                         "QPushButton#confirmPublish { background:#e4ad62; color:#18191b; border-color:#e4ad62; }"
                         "QPushButton:hover { border-color:#e4ad62; }");
    auto *layout = new QVBoxLayout(&review);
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
    page(tr("发布清单"),result.files);
    page(tr("排除项 (%1)").arg(result.excluded.size()),result.excluded);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    auto *publish = buttons->addButton(result.errors.isEmpty() ? tr("发布副本") : tr("忽略错误并发布副本"),
                                       QDialogButtonBox::AcceptRole);
    publish->setObjectName("confirmPublish");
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
    auto error = result.commit(true);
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

    QDialog dialog(this);
    dialog.setWindowTitle(create ? tr("新建项目") : tr("导入扩展"));
    auto *layout = new QVBoxLayout(&dialog);
    auto *location = new QLabel(QDir::toNativeSeparators(dir));
    location->setTextFormat(Qt::PlainText);
    location->setWordWrap(true);
    layout->addWidget(location);
    layout->addWidget(new QLabel(tr("目标环境")));
    auto *vanilla = new QRadioButton(tr("Hacknet 原版"));
    vanilla->setChecked(true);
    layout->addWidget(vanilla);
    auto *pf = new QRadioButton(tr("Pathfinder（扫描 Plugins 下的 DLL）"));
    if (!create && QDir(dir).exists("Plugins"))
        pf->setChecked(true);
    layout->addWidget(pf);
    layout->addWidget(new QLabel(create ? tr("以文件夹名命名项目，创建入口和起始任务。")
                                        : tr("仅新增 .hefw 项目配置，保留所有原始文件。")));
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setText(create ? tr("创建") : tr("导入"));
    buttons->button(QDialogButtonBox::Cancel)->setText(tr("取消"));
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    if (dialog.exec() != QDialog::Accepted)
        return;
    const auto result = create ? Project::create(dir, pf->isChecked()) : Project::importExtension(dir, pf->isChecked());
    if (!result.error.isEmpty())
        QMessageBox::warning(this, dialog.windowTitle(), result.error);
    else
        setProject(result.file, result.pathfinder);
}

void MainWindow::openProject(const QString &file)
{
    const auto result = Project::open(file);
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
    row->setContentsMargins(0, 0, 3, 0);
    row->setSpacing(0);
    if (auto *tabs = qobject_cast<QTabWidget *>(content)) {
        tabs->tabBar()->hide();
        auto *strip = new QTabBar;
        strip->setDrawBase(false);
        strip->setUsesScrollButtons(true);
        strip->setExpanding(false);
        for (int i = 0; i < tabs->count(); ++i) {
            if (!tabs->isTabEnabled(i)) continue;
            strip->addTab(tabs->tabText(i));
        }
        connect(strip, &QTabBar::currentChanged, tabs, &QTabWidget::setCurrentIndex);
        connect(tabs, &QTabWidget::currentChanged, strip, &QTabBar::setCurrentIndex);
        row->addWidget(strip);
    } else {
        row->addSpacing(11);
        if (id == "project") {
            auto *folder = new QLabel;
            folder->setPixmap(icon(Glyph::Folder).pixmap(16));
            row->addWidget(folder);
            row->addSpacing(7);
        }
        row->addWidget(new QLabel(title));
    }
    row->addStretch();
    row->addSpacing(8);
    auto *detach = new QToolButton;
    detach->setIcon(icon(Glyph::Float));
    detach->setAccessibleName(title + tr(" 浮动或停靠"));
    detach->setToolTip(tr("浮动或停靠"));
    connect(detach, &QToolButton::clicked, dock, [dock] { dock->setFloating(!dock->isFloating()); });
    row->addWidget(detach);
    auto *close = new QToolButton;
    close->setIcon(icon(Glyph::Close));
    close->setAccessibleName(tr("隐藏") + title);
    close->setToolTip(tr("隐藏面板"));
    connect(close, &QToolButton::clicked, dock, &QDockWidget::hide);
    row->addWidget(close);
    caption->setMinimumHeight(32);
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

void MainWindow::closeEvent(QCloseEvent *event)
{
    if (!m_tabs->confirmExit()) {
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
