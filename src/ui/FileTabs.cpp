#include "FileTabs.h"
#include "xml/XmlFormat.h"
#include "Theme.h"
#include "ProjectGuard.h"
#include "XmlAssist.h"
#include "canvas/MapView.h"
#include <QDir>
#include <QUuid>
#include <QApplication>
#include <QClipboard>
#include <QProcess>
#include <QShortcut>

#include <QFileInfo>
#include <QHBoxLayout>
#include <QMenu>
#include <QMessageBox>
#include <QMimeDatabase>
#include <QMouseEvent>
#include <QStackedWidget>
#include <QSplitter>
#include <QXmlStreamReader>
#include "ScintillaEditor.h"
#include <QStandardItemModel>
#include <QStatusBar>
#include <QToolButton>
#include <QStyle>

namespace hefw {
namespace {
constexpr int kTextLimit = 16 * 1024 * 1024;
constexpr int kMaxVisible = 12;
constexpr int kStripHeight = 36;

QString pathOf(QWidget *page) { return page->property("filePath").toString(); }

ScintillaEditor *editor(QWidget *page)
{
    return dynamic_cast<ScintillaEditor *>(page);
}

bool modified(QWidget *page)
{
    return editor(page) && editor(page)->isModified();
}

QToolButton *button(QWidget *page)
{
    return qobject_cast<QToolButton *>(page->property("tabButton").value<QObject *>());
}
}

FileTabs::FileTabs(QWidget *map, const QIcon &icon, QWidget *parent) : QWidget(parent)
{
    setObjectName("fileTabs");
    m_errors = new QStandardItemModel(this);
    m_errors->setHorizontalHeaderLabels({tr("级别"), tr("说明"), tr("文件"), tr("行"), tr("列")});
    setAttribute(Qt::WA_StyledBackground);
    theme::style(this, R"(
        #fileTabs, QStackedWidget { background:@canvas; }
        #strip { background:@chrome; }
        #strip QToolButton { background:transparent; color:@muted; padding:0 4px 0 10px; border:none; border-radius:0;
            border-right:1px solid @canvas; border-top:2px solid transparent; text-align:left; }
        #strip QToolButton:hover { background:@raised; color:@text; }
        #strip QToolButton:focus { border-top-color:@muted; }
        #strip QToolButton:checked { background:@canvas; color:@text; border-top-color:@accent; }
        #strip QToolButton[compact="true"] { padding:0; }
        #strip QToolButton#allFiles { padding:0; border-right:none; }
        #strip QToolButton#closeTab { border:none; border-radius:4px; padding:0; }
        #strip QToolButton#closeTab:hover { background:@hover; }
    )");
    connect(theme::notifier(), &theme::Notifier::changed, this, &FileTabs::refreshErrors);
    setMinimumWidth(160);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    auto *strip = new QWidget;
    strip->setObjectName("strip");
    strip->setFixedHeight(kStripHeight);
    strip->setAttribute(Qt::WA_StyledBackground);
    strip->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    m_row = new QHBoxLayout(strip);
    m_row->setContentsMargins(0, 0, 0, 0);
    m_row->setSpacing(0);
    layout->addWidget(strip);
    guard = new ProjectGuard(this);
    m_stack = new QStackedWidget;
    m_stack->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    auto *splitter = new QSplitter(Qt::Horizontal);
    m_split = new MapView;
    m_split->hide();
    splitter->addWidget(m_split);
    splitter->addWidget(m_stack);
    splitter->setHandleWidth(4);
    splitter->setChildrenCollapsible(false);
    splitter->setStretchFactor(0, 1);
    splitter->setStretchFactor(1, 1);
    layout->addWidget(splitter, 1);
    m_stack->addWidget(map);
    connectMap(qobject_cast<MapView *>(map));
    connectMap(m_split);
    m_mapButton = new QToolButton;
    m_mapButton->setIcon(icon);
    m_mapButton->setText(tr("流程图"));
    m_mapButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_mapButton->setFixedSize(96, kStripHeight);
    m_mapButton->setCheckable(true);
    connect(m_mapButton, &QToolButton::clicked, this, [this, map] { activate(map); });
    m_row->addWidget(m_mapButton);
    m_row->addStretch();
    m_more = new QToolButton;
    m_more->setObjectName("allFiles");
    m_more->setArrowType(Qt::DownArrow);
    m_more->setAccessibleName(tr("全部文件"));
    m_more->setToolTip(tr("全部文件"));
    m_more->setFixedSize(30, kStripHeight);
    m_more->setPopupMode(QToolButton::InstantPopup);
    auto *menu = new QMenu(m_more);
    m_more->setMenu(menu);
    connect(menu, &QMenu::aboutToShow, this, [this, menu] {
        menu->clear();
        for (auto *page : m_files) {
            auto *action = menu->addAction((modified(page) ? "● " : "") +
                QDir::toNativeSeparators(pathOf(page)).replace("&", "&&"), page,
                [this, page] { activate(page); });
            action->setCheckable(true);
            action->setChecked(page == m_stack->currentWidget());
        }
    });
    m_row->addWidget(m_more);
    QMenu shortcuts(this);
    populateMenu(shortcuts, nullptr);
    for (auto *item : shortcuts.actions()) {
        if (item->shortcut().isEmpty())
            continue;
        const auto key = item->shortcut();
        new QShortcut(key, this, [this, key] {
            QMenu commands(this);
            populateMenu(commands, m_stack->currentIndex() ? m_stack->currentWidget() : nullptr);
            for (auto *command : commands.actions())
                if (command->shortcut() == key && command->isEnabled())
                    command->trigger();
        });
    }
    arrange();
}

void FileTabs::openFile(const QString &path, bool preview)
{
    const QFileInfo info(path);
    const QString key = info.canonicalFilePath();
    for (auto *page : m_files) {
        if (pathOf(page).compare(key, Qt::CaseInsensitive) == 0) {
            if (!preview && page == m_preview)
                m_preview = nullptr;
            activate(page);
            return;
        }
    }
    if (auto *text = unpark(key)) {
        if (preview) {
            if (m_preview && !modified(m_preview) && !m_preview->property("externalChange").toBool())
                closePage(m_preview);
            m_preview = text;
            arrange();
        }
        return;
    }
    QFile file(key);
    if (!info.isFile() || !file.open(QIODevice::ReadOnly)) {
        QMessageBox::warning(this, tr("打开失败"), tr("无法读取文件 %1").arg(path));
        return;
    }
    auto sample = file.peek(4096);
    auto mime = QMimeDatabase().mimeTypeForFile(info).name();
    if (sample.startsWith("OggS") && !mime.startsWith("video/"))
        mime = "audio/ogg";
    QWidget *page = nullptr;
    const bool media = mime.startsWith("audio/") || mime.startsWith("video/");
    if (!media && (!mime.startsWith("image/") || mime == "image/svg+xml") &&
        mime != "application/pdf" && file.size() <= kTextLimit) {
        auto *text = new ScintillaEditor;
        const bool xml = info.suffix().compare("xml", Qt::CaseInsensitive) == 0 || mime == "image/svg+xml";
        if (text->load(file.readAll(), xml, !info.isWritable()) && file.error() == QFile::NoError) {
            page = text;
            attachEditor(text,xml,info.suffix());
        } else {
            delete text;
        }
    }
    file.close();
    if (!page)
        page = makePreview(key, sample, mime);
    if (preview) {
        if (m_preview && !modified(m_preview) && !m_preview->property("externalChange").toBool())
            closePage(m_preview);
        m_preview = page;
    }
    addTab(page, key, theme::fileIcon(key));
    if (editor(page) && (key.endsWith(".xml", Qt::CaseInsensitive) || key.endsWith(".txt", Qt::CaseInsensitive)))
        emit sourcesChanged();
}

void FileTabs::openRecovered(const QString &path, const QByteArray &base)
{
    auto *text = new ScintillaEditor;
    auto suffix = QFileInfo(path).suffix();
    const bool xml = suffix.compare("xml",Qt::CaseInsensitive) == 0;
    if (!text->load(base,xml,false)) { delete text; return; }
    attachEditor(text,xml,suffix);
    addTab(text,path,theme::fileIcon(path));
}

void FileTabs::attachEditor(ScintillaEditor *text, bool xml, QString suffix)
{
    connect(text, &ScintillaEditor::dirtyChanged, this, &FileTabs::arrange);
    if (xml || suffix.compare("txt", Qt::CaseInsensitive) == 0)
        connect(text, &ScintillaEditor::dirtyChanged, this, [this, text] {
            text->setProperty("indexed", false);
            emit sourcesChanged();
        });
    connect(text, &ScintillaEditor::diagnosticsChanged, this, &FileTabs::refreshErrors);
    connect(text, &ScintillaEditor::actionStarted, this, [this, text] {
        if (m_preview == text)
            m_preview = nullptr;
        if (!m_editing) {
            m_redo.clear();
            m_undo.append(Group{text});
        }
    });
    connect(text, &ScintillaEditBase::updateUi, this, [this, text](Scintilla::Update flags) {
        if (int(flags) & SC_UPDATE_SELECTION)
            followCursor(text);
    });
    auto *assist = xml ? new XmlAssist(text,this) : nullptr;
    if (assist) assist->setObjectName("xmlAssist");
    text->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(text, &QWidget::customContextMenuRequested, this, [this, text, assist](QPoint pos) {
        QMenu menu(this);
        if (assist) assist->menu(menu,pos);
        menu.addAction(tr("撤销"), this, &FileTabs::undo)->setEnabled(!m_undo.isEmpty());
        menu.addAction(tr("重做"), this, &FileTabs::redo)->setEnabled(!m_redo.isEmpty());
        menu.addSeparator();
        if (const auto ref = elementAt(text); ref.id >= 0) {
            menu.addAction(tr("在流程图中定位\tCtrl+L"), this, [this, ref, at = QCursor::pos()] { revealInFlow(ref, at); });
            auto *view = m_splitEnabled ? m_split : qobject_cast<MapView *>(m_stack->widget(0));
            const auto places = view->places(ref);
            if (places.size() > 1) {
                auto *others = menu.addMenu(tr("定位到其他位置 (%1)").arg(places.size()));
                for (const auto &place : places)
                    others->addAction(menu.fontMetrics().elidedText(place.label, Qt::ElideMiddle, 620).replace("&", "&&"), this,
                                      [this, view, place] {
                        if (view != m_split)
                            activate(view);
                        view->reveal(place);
                    });
            }
            menu.addSeparator();
        }
        const bool writable = !text->send(SCI_GETREADONLY);
        const bool selected = !text->send(SCI_GETSELECTIONEMPTY);
        menu.addAction(tr("剪切"), text, [text] { text->send(SCI_CUT); })->setEnabled(writable && selected);
        menu.addAction(tr("复制"), text, [text] { text->send(SCI_COPY); })->setEnabled(selected);
        menu.addAction(tr("粘贴"), text, [text] { text->send(SCI_PASTE); })->setEnabled(text->send(SCI_CANPASTE));
        menu.addAction(tr("全选"), text, [text] { text->send(SCI_SELECTALL); });
        menu.exec(text->viewport()->mapToGlobal(pos));
    });
}

void FileTabs::addTab(QWidget *page, const QString &key, const QIcon &glyph)
{
    auto *tab = new QToolButton;
    tab->setCheckable(true);
    tab->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    tab->setFixedHeight(kStripHeight);
    tab->setIconSize(QSize(16, 16));
    tab->setFocusPolicy(Qt::TabFocus);
    tab->setObjectName("documentTab");
    auto *close = new QToolButton(tab);
    close->setObjectName("closeTab");
    close->setFixedSize(20, 20);
    close->setIconSize(QSize(14, 14));
    close->setIcon(theme::icon(theme::Icon::Close));
    close->setToolTip(tr("关闭文件"));
    connect(close, &QToolButton::clicked, page, [this, page] { closePage(page); });
    tab->setToolTip(QDir::toNativeSeparators(key));
    tab->installEventFilter(this);
    tab->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(tab, &QWidget::customContextMenuRequested, page, [this, tab, page](QPoint point) {
        QMenu menu(this);
        populateMenu(menu, page);
        menu.exec(tab->mapToGlobal(point));
    });
    connect(tab, &QToolButton::clicked, page, [this, page] { activate(page); });
    page->setProperty("filePath", key);
    page->setProperty("tabButton", QVariant::fromValue<QObject *>(tab));
    page->setProperty("glyph", glyph);
    m_row->insertWidget(2, tab);
    m_files.append(page);
    if (auto *text = editor(page)) guard->opened(text);
    m_stack->addWidget(page);
    activate(page);
}

MapView *FileTabs::activeMap() const
{
    return qobject_cast<MapView *>(m_stack->currentWidget());
}

MapView *FileTabs::visibleMap() const
{
    return m_splitEnabled && editor(m_stack->currentWidget()) ? m_split : activeMap();
}

void FileTabs::showNotes(bool visible)
{
    m_notes = visible;
    m_split->showNotes(visible);
    for (int i = 0; i < m_stack->count(); ++i)
        if (auto *view = qobject_cast<MapView *>(m_stack->widget(i)))
            view->showNotes(visible);
}

void FileTabs::setLive(const QString &mission)
{
    if (m_live == mission) return;
    m_live = mission;
    m_split->setLive(mission);
    for (int i = 0; i < m_stack->count(); ++i)
        if (auto *view = qobject_cast<MapView *>(m_stack->widget(i)))
            view->setLive(mission);
}

void FileTabs::connectMap(MapView *map)
{
    map->showNotes(m_notes);
    map->setLive(m_live);
    connect(map, &MapView::elementPicked, this, [this, map](ElementRef ref) {
        if (map != m_split)
            m_split->setAnchor(map->anchor());
        emit elementPicked(ref);
        if (m_splitEnabled)
            locate(ref);
    });
    connect(map, &MapView::layoutMenu, this, &FileTabs::layoutMenu);
    connect(map, &MapView::axesMoved, this, [this, map](QStringList ids, QStringList nodes, double shift, QPointF delta) {
        auto next = m_workspace;
        auto axes = next["axes"].toObject(), spots = next["spots"].toObject(), shifts = next["shifts"].toObject();
        auto move = [&](QJsonObject at) {
            at["x"] = at["x"].toDouble() + delta.x();
            at["y"] = at["y"].toDouble() + delta.y();
            return at;
        };
        for (const auto &s : map->model().sections) {
            if (ids.contains(s.path) && s.floating() && axes.contains(s.path)) {
                // 所属时间轴一起移动时，游离轴的相对位置不变。
                if (!ids.contains(s.owner)) axes[s.path] = move(axes[s.path].toObject());
            } else if (ids.contains(s.path) && !s.floating()) {
                spots[s.path] = move(spots[s.path].toObject());
            }
            for (const auto &n : s.nodes) {
                const auto key = shifts.contains(n.viewId) || !n.viewId.isEmpty() ? n.viewId : n.key;
                if (n.kind == FlowKind::Trigger || !nodes.contains(s.path + "|" + n.key)) continue;
                shifts.remove(n.key);
                if (n.shift + shift) shifts[key] = n.shift + shift;
                else shifts.remove(key);
            }
        }
        next["axes"] = axes;
        if (!spots.isEmpty()) next["spots"] = spots;
        if (!shifts.isEmpty() || next.contains("shifts")) next["shifts"] = shifts;
        if (next == m_workspace || !saveWorkspace(next))
            emit layoutChanged();
    });
    connect(map, &MapView::placeRequested, this, [this](QString section, int node) {
        auto *main = qobject_cast<MapView *>(m_stack->widget(0));
        const bool present = main->containsSection(section);
        if (present) activate(main);
        else openTimeline(section);
        if (auto *view = activeMap()) view->focusNode(section, node);
    });
    connect(map, &MapView::nodeMenu, this, &FileTabs::nodeMenu);
    connect(map, &MapView::canvasEdit, this, [this, map](const CanvasEdit &edit) { emit canvasEdit(edit, map); });
    connect(map, &MapView::editSource, this, &FileTabs::locate);
    connect(map, &MapView::sourceRequested, this, [this](const QString &path, int line) {
        navigate(QDir(m_root).filePath(path), line);
    });
    connect(map, &MapView::zoomChanged, this, &FileTabs::mapZoomChanged);
    connect(map, &MapView::timelineRequested, this, &FileTabs::openTimeline);
}

void FileTabs::showMap()
{
    activate(m_stack->widget(0));
}

void FileTabs::refreshResource(MapView *view)
{
    const auto path = view->property("section").toString();
    if (m_index.files.value(path).malformed) {
        auto prior = view->model();
        prior.stale.insert(path);
        view->setFlow(prior,path);
        return;
    }
    auto flow = FlowLayout::resource(m_index,path,m_workspace);
    if (m_flow) {
        for (const auto &s : m_flow->sections)
            if (s.floating() && s.owner == path)
                flow.sections.append(s);
    }
    view->setFlow(flow,path);
}

void FileTabs::openTimeline(const QString &section)
{
    if (!m_flow)
        return;
    for (auto *page : m_files) {
        if (page->property("section").toString() == section) {
            activate(page);
            return;
        }
    }
    auto *view = new MapView;
    connectMap(view);
    view->setProperty("section", section);
    view->setProperty("hasProject", true);
    const auto kind = m_index.files.value(section).kind;
    const bool resource = kind == ResourceKind::Computer || kind == ResourceKind::Faction ||
                          kind == ResourceKind::HackScript || kind == ResourceKind::Actions;
    view->setProperty("resourceView",resource);
    if (resource)
        refreshResource(view);
    else
        view->setFlow(*m_flow, section);
    addTab(view, (resource ? tr("资源") : tr("时间轴")) + "/" + section, theme::icon(theme::Icon::Flow, theme::kGreen));
}

void FileTabs::updateFlow(const FlowLayout &flow)
{
    m_flow = std::make_shared<FlowLayout>(flow);
    if (m_splitEnabled)
        m_split->setFlow(flow);
    qobject_cast<MapView *>(m_stack->widget(0))->setFlow(flow);
    for (auto *page : std::as_const(m_files))
        if (auto *view = qobject_cast<MapView *>(page))
            if (!view->property("resourceView").toBool())
                view->setFlow(flow, page->property("section").toString());
    if (!m_focus.isEmpty() && visibleMap() && visibleMap()->containsSection(m_focus)) {
        visibleMap()->focusNode(m_focus, 0);
        m_focus.clear();
    }
    followAnchors();
}

void FileTabs::activate(QWidget *page)
{
    if (auto *old = editor(m_stack->currentWidget()); old && old != page)
        old->finishGroup();
    m_stack->setCurrentWidget(page);
    m_split->setVisible(m_splitEnabled && editor(page));
    page->setFocus();
    arrange();
    if (auto *view = visibleMap())
        emit mapZoomChanged(view->level());
    emit activeFileChanged(activeMap() ? QString() : pathOf(page));
    if (editor(page))
        followCursor(editor(page));
}

void FileTabs::setProjectRoot(const QString &root, bool pf)
{
    m_pf = pf;
    for (auto *page : QList<QWidget *>(m_files))
        if (qobject_cast<MapView *>(page) || page->property("tool").toBool())
            closePage(page);
    showMap();
    guard->checkpoint();
    for (auto *text : std::exchange(m_parked, {})) {
        resetHistory(text);
        text->deleteLater();
    }
    m_root = root;
    identities.open(root);
    guard->reset();
    readWorkspace();
    setGameIndex({});
    emit rootChanged(root);
}

void FileTabs::setGameIndex(const GameIndex &index)
{
    m_index = index;
    if (std::exchange(m_relocated, false))
        followAnchors();
    for (auto *page : m_files) {
        if (!page->property("resourceView").toBool()) continue;
        refreshResource(qobject_cast<MapView *>(page));
    }
    for (auto *page : m_files) {
        if (auto *text = editor(page)) {
            const auto path = QDir(m_root).relativeFilePath(pathOf(page));
            const auto *doc = EditService(m_index).document(path);
            text->setProperty("indexed", doc && text->utf8() == doc->source.toUtf8());
        }
    }
    refreshErrors();
    emit indexChanged();
    if (auto *text = editor(m_stack->currentWidget()))
        followCursor(text);
}

QSet<QString> FileTabs::dirtyPaths() const
{
    QSet<QString> paths;
    for (auto *page : m_files) {
        auto rel = QDir(m_root).relativeFilePath(pathOf(page));
        if (modified(page) && !rel.startsWith("../") && !QDir::isAbsolutePath(rel)) paths.insert(rel);
    }
    return paths;
}

QMap<QString, QByteArray> FileTabs::buffers() const
{
    QMap<QString, QByteArray> result;
    for (auto *page : m_files) {
        if (editor(page) && (pathOf(page).endsWith(".xml", Qt::CaseInsensitive) || pathOf(page).endsWith(".txt", Qt::CaseInsensitive))) {
            const auto path = QDir(m_root).relativeFilePath(pathOf(page));
            if (!path.startsWith("../") && !QDir::isAbsolutePath(path))
                result.insert(path.toCaseFolded(), editor(page)->utf8());
        }
    }
    return result;
}

ScintillaEditor *FileTabs::findEditor(const QString &path) const
{
    const auto absolute = QFileInfo(QDir(m_root).filePath(path)).absoluteFilePath();
    for (auto *page : m_files)
        if (pathOf(page).compare(absolute, Qt::CaseInsensitive) == 0)
            return editor(page);
    return nullptr;
}

void FileTabs::setSplit(bool enabled)
{
    m_splitEnabled = enabled;
    if (enabled && m_flow)
        m_split->setFlow(*m_flow);
    m_split->setVisible(enabled && editor(m_stack->currentWidget()));
    if (auto *map = visibleMap())
        emit mapZoomChanged(map->level());
    if (auto *text = editor(m_stack->currentWidget()))
        followCursor(text);
}

void FileTabs::highlight(ElementRef ref)
{
    if (activeMap())
        activeMap()->highlight(ref);
    if (m_splitEnabled)
        m_split->highlight(ref);
}

void FileTabs::announce(int places)
{
    auto *bar = window()->findChild<QStatusBar *>();
    if (places > 1 && bar)
        bar->showMessage(tr("此条目在流程图中出现 %1 处，按 Ctrl+L 选择").arg(places), 6000);
}

ScintillaEditor *FileTabs::currentEditor() const { return editor(m_stack->currentWidget()); }

ElementRef FileTabs::elementAt(ScintillaEditor *text) const
{
    if (!text || m_root.isEmpty())
        return {};
    const auto path = QDir(m_root).relativeFilePath(pathOf(text));
    const auto *doc = EditService(m_index).document(path);
    if (!doc || !text->property("indexed").toBool())
        return {};
    const int pos = text->send(SCI_COUNTCODEUNITS, 0, text->send(SCI_GETSELECTIONSTART));
    for (int i = doc->elements.size() - 1; i >= 0; --i)
        if (pos >= doc->elements.at(i).begin && pos < doc->elements.at(i).end)
            return {path, i};
    return {};
}

void FileTabs::followCursor(ScintillaEditor *text)
{
    if (m_editing || text != m_stack->currentWidget())
        return;
    const auto ref = elementAt(text);
    if (ref.id < 0)
        return;
    if (m_splitEnabled)
        announce(m_split->highlight(ref));
    emit caretMoved(ref);
}

void FileTabs::revealInFlow(ElementRef ref, QPoint at)
{
    EditService service(m_index);
    if (!service.element(ref))
        return;
    auto *view = m_splitEnabled ? m_split : qobject_cast<MapView *>(m_stack->widget(0));
    const auto origin = ref;
    auto places = view->places(ref);
    // 子字段没有自己的节点时，定位到所属条目。
    while (places.isEmpty() && service.element(ref)->parent >= 0) {
        ref.id = service.element(ref)->parent;
        places = view->places(ref);
    }
    const auto kind = service.document(ref.path)->kind;
    if (places.isEmpty() && (kind == ResourceKind::Actions || kind == ResourceKind::Computer ||
                             kind == ResourceKind::Faction || kind == ResourceKind::HackScript)) {
        // 任务流程没有引用到的资源，在独立视图中定位。
        openTimeline(ref.path);
        view = activeMap();
        ref = origin;
        while (view && (places = view->places(ref)).isEmpty() && service.element(ref)->parent >= 0)
            ref.id = service.element(ref)->parent;
    }
    if (!view || places.isEmpty()) {
        if (auto *bar = window()->findChild<QStatusBar *>())
            bar->showMessage(tr("流程图中没有此条目"), 6000);
        return;
    }
    int chosen = view->preferred(places);
    if (chosen < 0) {
        QMenu menu(this);
        menu.setObjectName("placeMenu");
        for (int i = 0; i < places.size(); ++i)
            menu.addAction(menu.fontMetrics().elidedText(places.at(i).label, Qt::ElideMiddle, 620).replace("&", "&&"))->setData(i);
        const auto *picked = menu.exec(at);
        if (!picked)
            return;
        chosen = picked->data().toInt();
    }
    if (view != m_split && view != activeMap())
        activate(view);
    view->reveal(places.at(chosen));
}

void FileTabs::locate(ElementRef ref)
{
    EditService service(m_index);
    const auto *e = service.element(ref);
    auto *text = findEditor(ref.path);
    if (!text) {
        openFile(QDir(m_root).filePath(ref.path));
        text = findEditor(ref.path);
    } else {
        activate(text);
    }
    if (!text || !e)
        return;
    const auto &source = service.document(ref.path)->source;
    if (text->utf8() != source.toUtf8())
        return;
    text->setProperty("indexed", true);
    text->selectRange(source.first(e->begin).toUtf8().size(), source.first(e->role == Role::Script ? e->closeBegin : e->openEnd).toUtf8().size());
}

QString FileTabs::applyChange(const Change &change)
{
    if (!change.error.isEmpty())
        return change.error;
    QList<Edit> patches;
    auto *previous = m_stack->currentWidget();
    const QDir root(m_root);
    for (const auto &path : change.created.keys())
        if (QFileInfo::exists(root.filePath(path)))
            return tr("%1 已存在。").arg(path);
    for (const auto &[path, value] : change.replacements.asKeyValueRange()) {
        const auto *doc = EditService(m_index).document(path);
        if (!doc)
            return tr("无法编辑无效的 XML。");
        const auto base = change.bases.value(path, doc->source);
        if (value == base)
            continue;
        QXmlStreamReader check(value);
        while (!check.atEnd())
            check.readNext();
        if (doc->kind != ResourceKind::HackScript && check.hasError())
            return tr("修改会造成 XML 语法错误：%1").arg(check.errorString());
        auto *text = findEditor(path);
        if (!text) {
            if (!QFileInfo(QDir(m_root).filePath(path)).isFile())
                return tr("文件已移除，请按 F5 刷新。");
            openFile(QDir(m_root).filePath(path));
            text = findEditor(path);
            activate(previous);
        }
        const QByteArray old = base.toUtf8();
        if (!text || text->send(SCI_GETREADONLY) || text->utf8() != old)
            return tr("文件只读或源码已改变，请等待重新解析后再试。");
        const auto next = value.toUtf8();
        int start = 0, end = old.size(), stop = next.size();
        while (start < end && start < stop && old[start] == next[start])
            ++start;
        while (start && start < end && (old[start] & 0xc0) == 0x80)
            --start;
        while (end > start && stop > start && old[end - 1] == next[stop - 1]) {
            --end;
            --stop;
        }
        while (end < old.size() && (old[end] & 0xc0) == 0x80) {
            ++end;
            ++stop;
        }
        patches.append({text, start, end, next.mid(start, stop - start)});
    }
    if (patches.isEmpty() && change.created.isEmpty())
        return {};
    QStringList written;
    auto rollback = [&](const QString &error) {
        for (const auto &path : written) QFile::remove(root.filePath(path));
        return error;
    };
    for (const auto &[path, text] : change.created.asKeyValueRange()) {
        QFile file(root.filePath(path));
        const auto bytes = text.toUtf8();
        if (!root.mkpath(QFileInfo(path).path()) || !file.open(QIODevice::WriteOnly | QIODevice::NewOnly))
            return rollback(tr("无法创建 %1：%2").arg(path, file.errorString()));
        written << path;
        if (file.write(bytes) != bytes.size() || !file.flush())
            return rollback(tr("无法创建 %1：%2").arg(path, file.errorString()));
    }
    if (patches.isEmpty()) {
        m_redo.clear();
        m_undo.append(Group());
    } else if (const auto error = commit(patches); !error.isEmpty()) {
        return rollback(error);
    }
    for (const auto &path : written) m_undo.last().created.insert(path, {});
    // 索引落后于编辑器时，移动记录中的序号已经失效。
    auto hint = change;
    for (const auto &[path, text] : change.bases.asKeyValueRange())
        if (m_index.files.value(path).source != text) hint.moving.clear();
    identities.prepare(hint,m_index);
    if (written.isEmpty()) emit refreshRequested();
    else emit diskChanged();
    return {};
}

QString FileTabs::copyEntries(const QList<ElementRef> &rows, bool cut)
{
    const EditService svc(m_index);
    if (rows.isEmpty() || !svc.element(rows.first())) return {};
    const int parent = svc.element(rows.first())->parent;
    QStringList copies;
    for (const auto &ref : rows) {
        const auto *e = svc.element(ref);
        if (!e || ref.path != rows.first().path || parent < 0 || e->parent != parent)
            return tr("请选择同一调用表下的条目。");
        copies.append(svc.fragment(ref));
    }
    clip = {copies, cut ? rows : QList<ElementRef>(), svc.tableType({rows.first().path, parent}), svc.document(rows.first().path)->source};
    QApplication::clipboard()->setText(copies.join("\n"));
    return {};
}

void FileTabs::openTarget(const QString &path)
{
    const auto kind = m_index.files.value(path).kind;
    if (kind == ResourceKind::Mission) {
        auto *main = qobject_cast<MapView *>(m_stack->widget(0));
        if (main->containsSection(path)) {
            activate(main);
            main->leaveGroup();
            main->focusNode(path, 0);
            return;
        }
    }
    if (kind == ResourceKind::Computer && manage && manage(path)) return;
    if (kind == ResourceKind::Computer || kind == ResourceKind::Faction || kind == ResourceKind::HackScript || kind == ResourceKind::Actions)
        return openTimeline(path);
    if (m_index.files.contains(path)) locate({path, 0});
    else openFile(QDir(m_root).filePath(path));
}

QWidget *FileTabs::toolPage(const QString &key) const
{
    for (auto *page : m_files)
        if (page->property("tool").toBool() && pathOf(page) == key) return page;
    return nullptr;
}

void FileTabs::openTool(QWidget *page, const QString &key, const QIcon &glyph)
{
    if (toolPage(key) == page) return activate(page);
    page->setProperty("tool", true);
    addTab(page, key, glyph);
}

bool FileTabs::current(const QString &path) const
{
    const auto doc = m_index.files.constFind(path);
    if (doc == m_index.files.cend()) return false;
    const auto *text = findEditor(path);
    return !text || text->utf8() == doc->source.toUtf8();
}

QString FileTabs::textOf(const QString &path) const
{
    const auto *text = findEditor(path);
    return text ? QString::fromUtf8(text->utf8()) : m_index.files.value(path).source;
}

QMap<QString, QByteArray> FileTabs::texts() const
{
    QMap<QString, QByteArray> result;
    for (auto *page : m_files)
        if (editor(page))
            result.insert(pathOf(page), editor(page)->utf8());
    return result;
}

QString FileTabs::formatCurrent()
{
    auto *page = m_stack->currentWidget();
    auto *text = editor(page);
    if (!text || !pathOf(page).endsWith(".xml", Qt::CaseInsensitive))
        return tr("请先打开一个 XML 文件");
    const auto source = text->utf8();
    QXmlStreamReader check(QString::fromUtf8(source));
    while (!check.atEnd()) check.readNext();
    if (check.hasError())
        return tr("XML 无效，请先修复语法错误再格式化。");
    QList<TextPatch> patches;
    for (const auto &gap : formatXml(source))
        patches.append({gap.from, gap.to, source.mid(gap.from, gap.to - gap.from), gap.content});
    return replaceText({{pathOf(page), patches}});
}

QString FileTabs::replaceText(const QMap<QString, QList<TextPatch>> &changes)
{
    QList<Edit> edits;
    auto *previous = m_stack->currentWidget();
    for (const auto &[path, patches] : changes.asKeyValueRange()) {
        if (patches.isEmpty())
            continue;
        auto *text = findEditor(path);
        if (!text) {
            openFile(path);
            text = findEditor(path);
            activate(previous);
        }
        if (!text || text->send(SCI_GETREADONLY))
            return tr("无法编辑 %1，未做任何修改。").arg(path);
        const auto source = text->utf8();
        QByteArray content;
        int at = patches.first().from;
        for (const auto &patch : patches) {
            if (patch.from < at || patch.to > source.size() || source.mid(patch.from, patch.to - patch.from) != patch.old)
                return tr("%1 的内容已变化，未做任何修改。请重新搜索。").arg(path);
            content += source.mid(at, patch.from - at) + patch.content;
            at = patch.to;
        }
        if (path.endsWith(".xml", Qt::CaseInsensitive)) {
            auto broken = [](const QByteArray &bytes) {
                QXmlStreamReader check(QString::fromUtf8(bytes));
                while (!check.atEnd()) check.readNext();
                return check.hasError();
            };
            if (!broken(source) && broken(source.first(patches.first().from) + content + source.mid(at)))
                return tr("替换会破坏 %1 的 XML 语法，未做任何修改。").arg(path);
        }
        if (content != source.mid(patches.first().from, at - patches.first().from))
            edits.append({text, patches.first().from, at, content});
    }
    return edits.isEmpty() ? QString() : commit(edits);
}

// 移动磁盘文件，并让已打开的标签、对象标识和布局跟随。索引随后由 diskChanged 重建。
QString FileTabs::relocate(const QString &from, const QString &to)
{
    const QDir root(m_root);
    const auto source = root.filePath(from), target = root.filePath(to);
    const QFileInfo before(source), after(target);
    if (!before.exists() || before.isSymLink())
        return tr("找不到 %1。").arg(from);
    if (after.exists() && after.canonicalFilePath() != before.canonicalFilePath())
        return tr("%1 已存在。").arg(to);
    auto next = [&](const QString &path) {
        return path == from || path.startsWith(from + "/") ? to + path.mid(from.size()) : QString();
    };
    // 媒体预览可能占用文件，先关闭。
    for (auto *page : QList<QWidget *>(m_files))
        if (!editor(page) && !qobject_cast<MapView *>(page) && !next(root.relativeFilePath(pathOf(page))).isEmpty()) {
            closePage(page, true);
            delete page;
        }
    guard->release(source);
    const bool folder = before.isDir();
    QFile file(source);
    if (!root.mkpath(QFileInfo(to).path()) || !(folder ? QDir().rename(source, target) : file.rename(target))) {
        guard->poke();
        return folder ? tr("无法移动文件夹 %1，其中的文件可能正被使用。").arg(from)
                      : tr("无法移动 %1：%2").arg(from, file.errorString());
    }
    QMap<QString, QString> changes{{from, to}};
    if (m_index.disk)
        for (const auto &path : m_index.disk->names)
            if (const auto name = next(path); !name.isEmpty())
                changes.insert(path, name);
    for (auto *page : m_files + QList<QWidget *>(m_parked.cbegin(), m_parked.cend())) {
        const bool view = qobject_cast<MapView *>(page);
        const auto name = next(view ? page->property("section").toString() : root.relativeFilePath(pathOf(page)));
        if (name.isEmpty())
            continue;
        if (view) {
            page->setProperty("filePath", pathOf(page).section('/', 0, 0) + "/" + name);
            page->setProperty("section", name);
        } else {
            page->setProperty("filePath", QFileInfo(root.filePath(name)).canonicalFilePath());
        }
        if (auto *tab = button(page))
            tab->setToolTip(QDir::toNativeSeparators(pathOf(page)));
    }
    identities.move(from, to);
    m_workspace = remapped(m_workspace, changes);
    for (auto *history : {&m_undo, &m_redo})
        for (auto &step : *history)
            if (step.isEmpty() && step.from.isEmpty() && step.created.isEmpty())
                step.snapshot = remapped(step.snapshot, changes);
    m_relocated = m_layoutPending = true;
    flushLayout();
    m_index = {};
    guard->poke();
    arrange();
    return {};
}

bool FileTabs::saveTexts(const QList<ScintillaEditor *> &texts)
{
    QList<ScintillaEditor *> dirty;
    for (auto *text : texts) {
        if (!text->isModified())
            continue;
        if (!guard->preflight(text))
            return false;
        dirty.append(text);
    }
    if (!ScintillaEditor::saveGroup(dirty))
        return false;
    for (auto *text : dirty) {
        guard->saved(text);
        m_linked.remove(text);
    }
    return true;
}

QString FileTabs::moveResource(const QString &from, const QString &to, const QList<Mention> &changes)
{
    if (m_root.isEmpty() || !m_index.disk)
        return tr("项目仍在索引，请稍后再试。");
    for (auto *page : m_files)
        if (modified(page) || page->property("externalChange").toBool())
            return tr("请先保存全部文件并处理外部更改。");
    const auto path = QDir::cleanPath(QDir::fromNativeSeparators(to.trimmed()));
    const auto folded = path.toCaseFolded();
    static const QRegularExpression illegal(R"([<>:"|?*\x00-\x1f]|[. ](/|$))");
    if (path == from || path.isEmpty() || path == "." || path == ".." || path.startsWith("../") || QDir::isAbsolutePath(path) ||
        path.contains(illegal) || folded.startsWith(".hefw/") || folded == ".hefw" || folded.startsWith(from.toCaseFolded() + "/"))
        return tr("请填写项目内的新路径，不使用 Windows 文件名禁用的字符。");
    QMap<QString, QList<TextPatch>> patches;
    for (const auto &change : changes) {
        const auto &file = change.ref.path;
        const auto source = m_index.files.value(file).source;
        if (change.from < 0 || change.to > source.size())
            continue;
        const auto now = file == from || file.startsWith(from + "/") ? path + file.mid(from.size()) : file;
        const int begin = int(QStringView(source).first(change.from).toUtf8().size());
        const auto old = QStringView(source).mid(change.from, change.to - change.from).toUtf8();
        patches[QDir(m_root).filePath(now)].append({begin, begin + int(old.size()), old, change.after.toUtf8()});
    }
    if (const auto error = relocate(from, path); !error.isEmpty())
        return error;
    auto *shown = m_stack->currentWidget();
    const auto opened = m_files;
    const auto depth = m_undo.size();
    auto error = replaceText(patches);
    if (error.isEmpty() && m_undo.size() == depth) {
        m_redo.clear();
        m_undo.append(Group());
    }
    if (error.isEmpty()) {
        m_undo.last().from = from;
        m_undo.last().to = path;
        if (!saveTexts(m_undo.last())) {
            error = tr("引用未能保存，已恢复原来的路径和内容。");
            for (auto *text : m_undo.takeLast())
                text->replay(false);
        }
    }
    if (!error.isEmpty())
        if (const auto back = relocate(path, from); !back.isEmpty())
            error += "\n" + tr("文件未能移回原处：%1").arg(back);
    for (auto *page : QList<QWidget *>(m_files))
        if (!opened.contains(page))
            closePage(page, true);
    if (m_stack->indexOf(shown) >= 0)
        activate(shown);
    emit diskChanged();
    return error;
}

bool FileTabs::isFixed(const QString &path)
{
    return path.isEmpty() || path != QDir::cleanPath(QDir::fromNativeSeparators(path)) ||
        path == "." || path.startsWith("..") || QDir::isAbsolutePath(path) ||
        path.compare(".hefw", Qt::CaseInsensitive) == 0 || path.startsWith(".hefw/", Qt::CaseInsensitive) ||
        path.endsWith(".hefw", Qt::CaseInsensitive) || path.compare("ExtensionInfo.xml", Qt::CaseInsensitive) == 0;
}

// 系统回收站可能因沙箱或卷设置不可用。只在项目内移动，不永久删除。
static QString projectTrash(QDir root, const QFileInfo &source)
{
    for (const auto &name : {QStringLiteral(".hefw"), QStringLiteral("trash")}) {
        const QFileInfo entry(root.filePath(name));
        if (entry.isSymLink() || entry.isJunction() ||
            (!entry.exists() && !root.mkdir(name)) || !root.cd(name)) return {};
    }
    // 每次删除单独存放，同名资源和非空目录都不覆盖。
    const auto id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    if (!root.mkdir(id)) return {};
    const auto bin = root.filePath(id + "/" + source.fileName());
    if (root.rename(source.absoluteFilePath(), bin)) return bin;
    root.rmdir(id);
    return {};
}

QString FileTabs::discard(const QString &path, QString &bin)
{
    const QDir root(m_root);
    const auto source = root.filePath(path);
    const QFileInfo info(source);
    if (isFixed(path) || !info.exists() || info.isSymLink() || info.isJunction() ||
        QDir(root.canonicalPath()).relativeFilePath(info.canonicalFilePath()).startsWith(".."))
        return tr("找不到 %1。").arg(path);
    for (auto *page : QList<QWidget *>(m_files)) {
        const auto name = qobject_cast<MapView *>(page) ? page->property("section").toString()
                                                        : root.relativeFilePath(pathOf(page));
        if (name != path && !name.startsWith(path + "/")) continue;
        const bool media = !editor(page) && !qobject_cast<MapView *>(page);
        closePage(page, true);
        // 媒体预览会占用文件，需要立即释放。
        if (media) delete page;
    }
    guard->release(source);
    bin.clear();
    if (!QFile::moveToTrash(source, &bin) && (bin = projectTrash(root, info)).isEmpty()) {
        guard->poke();
        return tr("无法把 %1 移入回收站，未删除。文件可能正被使用，或所在磁盘没有回收站。").arg(path);
    }
    m_index = {};
    guard->poke();
    arrange();
    return {};
}

QString FileTabs::restore(const QString &path, const QString &bin)
{
    const auto target = QDir(m_root).filePath(path);
    if (QFileInfo::exists(target))
        return tr("%1 已存在。").arg(path);
    if (bin.isEmpty() || !QFileInfo::exists(bin))
        return tr("回收站中已没有 %1，无法撤销删除。").arg(path);
    const auto folder = QFileInfo(bin).absoluteDir();
    const bool local = folder.absolutePath().startsWith(QDir(m_root).absoluteFilePath(".hefw/trash/"));
    if (!QDir().mkpath(QFileInfo(target).absolutePath()) || !QDir().rename(bin, target))
        return local ? tr("无法还原 %1，文件保留在 %2。").arg(path, bin)
                     : tr("无法从回收站还原 %1，请在系统回收站中手动还原。").arg(path);
    if (local) QDir().rmdir(folder.absolutePath());
    m_index = {};
    guard->poke();
    return {};
}

QString FileTabs::deleteResource(const QString &path, const QList<Removal> &items)
{
    if (m_root.isEmpty() || !m_index.disk)
        return tr("项目仍在索引，请稍后再试。");
    if (isFixed(path))
        return tr("ExtensionInfo.xml 和 HEFW 项目数据不能删除。");
    for (auto *page : m_files)
        if (modified(page) || page->property("externalChange").toBool())
            return tr("请先保存全部文件并处理外部更改。");
    const auto change = EditService(m_index).detach(items);
    if (!change.error.isEmpty())
        return change.error;
    auto *shown = m_stack->currentWidget();
    const auto opened = m_files;
    const auto depth = m_undo.size();
    // 先在内存中修改引用，成功后再移走文件，最后写盘。
    auto error = applyChange(change);
    if (error.isEmpty() && m_undo.size() == depth) {
        m_redo.clear();
        m_undo.append(Group());
    }
    if (error.isEmpty()) {
        m_undo.last().from = path;
        QString bin;
        error = discard(path, bin);
        const bool moved = error.isEmpty();
        // 关闭标签可能裁剪历史，但不会移除最后这一步。
        m_undo.last().bin = bin;
        if (moved && !saveTexts(m_undo.last())) {
            error = tr("引用未能保存，已恢复原来的文件和内容。");
            if (const auto back = restore(path, bin); !back.isEmpty())
                error += "\n" + back;
        }
        if (!error.isEmpty())
            for (auto *text : m_undo.takeLast())
                text->replay(false);
    }
    for (auto *page : QList<QWidget *>(m_files))
        if (!opened.contains(page) && !modified(page))
            closePage(page, true);
    if (m_stack->indexOf(shown) >= 0)
        activate(shown);
    emit diskChanged();
    return error;
}

QString FileTabs::commit(const QList<Edit> &patches)
{
    Group group;
    m_editing = true;
    for (const auto &patch : patches) {
        if (!patch.text->replaceRange(patch.from, patch.to, patch.content)) {
            for (auto *text : group)
                text->replay(false);
            m_editing = false;
            return tr("未能提交操作，已回退。");
        }
        group.append(patch.text);
    }
    m_editing = false;
    if (group.size() > 1)
        for (auto *text : group)
            m_linked.insert(text);
    m_redo.clear();
    m_undo.append(group);
    arrange();
    return {};
}

void FileTabs::reviewChanges() { guard->review(); }
void FileTabs::clearDrafts() { guard->clearDrafts(); }

void FileTabs::publishSaved()
{
    if (!m_index.disk || !dirtyPaths().isEmpty()) return;
    flushLayout();
    auto snapshot = m_index;
    const auto texts = buffers();
    for (auto [path,bytes] : texts.asKeyValueRange()) {
        const auto actual = snapshot.disk->names.value(path);
        const auto it = snapshot.files.constFind(actual);
        if (it == snapshot.files.cend() || it->source.toUtf8() == bytes) continue;
        const auto source = QString::fromUtf8(bytes);
        snapshot.files[actual] = it->kind == ResourceKind::HackScript ?
            Content::script("HackScripts/" + actual,source) :
            VanillaAdapter::parse(actual,source,m_pf ? &snapshot.disk->mods : nullptr);
    }
    identities.reconcile(snapshot);
    const auto error = identities.publish({});
    if (!error.isEmpty()) QMessageBox::warning(this,tr("对象标识未保存"),error);
}

bool FileTabs::saveAll()
{
    Group dirty;
    for (auto *page : m_files)
        if (modified(page))
            dirty.append(editor(page));
    for (auto *text : dirty)
        if (!guard->preflight(text)) return false;
    if (!ScintillaEditor::saveGroup(dirty))
        return false;
    for (auto *text : dirty) guard->saved(text);
    m_linked.clear();
    publishSaved();
    emit diskChanged();
    return true;
}


void FileTabs::navigate(const QString &path, int line)
{
    if (!QFileInfo(path).isFile())
        return;
    openFile(path);
    if (auto *text = editor(m_stack->currentWidget()); text && pathOf(text) == QFileInfo(path).canonicalFilePath()) {
        int row = qBound(0, line - 1, int(text->send(SCI_GETLINECOUNT)) - 1);
        text->selectRange(text->send(SCI_POSITIONFROMLINE, row), text->send(SCI_GETLINEENDPOSITION, row));
    }
}

void FileTabs::refreshErrors()
{
    m_errors->removeRows(0, m_errors->rowCount());
    QSet<QString> invalid;
    for (auto *page : m_files) {
        auto *text = editor(page);
        if (!text || text->diagnostic().message.isEmpty())
            continue;
        const auto &error = text->diagnostic();
        const auto path = pathOf(page);
        invalid.insert(path.toCaseFolded());
        auto *file = new QStandardItem(QFileInfo(path).fileName());
        file->setData(path, Qt::UserRole);
        file->setToolTip(path);
        auto *message = new QStandardItem(error.message);
        message->setToolTip(error.message);
        auto *severity = new QStandardItem(tr("错误"));
        severity->setForeground(theme::kRed);
        m_errors->appendRow({severity, message, file, new QStandardItem(QString::number(error.line)),
                              new QStandardItem(QString::number(error.column))});
    }
    for (const auto &r : m_index.findings()) {
        const auto absolute = r.path.isEmpty() ? QString() : QDir(m_root).filePath(r.path);
        if (invalid.contains(absolute.toCaseFolded()))
            continue;
        auto *file = new QStandardItem(r.path.isEmpty() ? tr("项目") : QFileInfo(r.path).fileName());
        if (!r.path.isEmpty()) {
            file->setData(absolute, Qt::UserRole);
            file->setData(r.line, Qt::UserRole + 1);
            file->setToolTip(r.path);
        }
        auto *message = new QStandardItem(r.message);
        message->setToolTip(r.message.toHtmlEscaped());
        message->setData(r.code, Qt::UserRole);
        auto *severity = new QStandardItem(r.error() ? tr("错误") : tr("警告"));
        severity->setForeground(r.error() ? theme::kRed : theme::kAccent);
        m_errors->appendRow({severity, message, file, new QStandardItem(QString::number(r.line)), new QStandardItem});
    }
}

void FileTabs::showError(int row)
{
    auto *file = m_errors->item(row, 2);
    if (!file || file->data(Qt::UserRole).toString().isEmpty())
        return;
    if (file->data(Qt::UserRole + 1).isValid()) {
        navigate(file->data(Qt::UserRole).toString(), file->data(Qt::UserRole + 1).toInt());
        return;
    }
    for (auto *page : m_files) {
        if (pathOf(page) == file->data(Qt::UserRole).toString()) {
            activate(page);
            auto *text = editor(page);
            const auto &error = text->diagnostic();
            text->selectRange(error.offset, error.offset + error.length);
            return;
        }
    }
}

void FileTabs::undo() { replay(false); }
void FileTabs::redo() { replay(true); }

void FileTabs::replay(bool redo)
{
    auto &from = redo ? m_redo : m_undo;
    auto &to = redo ? m_undo : m_redo;
    if (from.isEmpty())
        return;
    const auto group = from.takeLast();
    // 先找回已关闭的文件。磁盘内容变过时不能套用旧历史。
    auto *shown = m_stack->currentWidget();
    for (auto *text : group) {
        if (!m_parked.contains(text)) continue;
        const auto path = pathOf(text);
        if (unpark(path) == text) continue;
        QMessageBox::warning(this, tr("无法撤销"), tr("%1 关闭后已被修改，涉及它的操作不能再撤销或重做。").arg(path));
        activate(shown);
        return;
    }
    if (shown != m_stack->currentWidget()) activate(shown);
    if (!group.from.isEmpty()) {
        auto next = group;
        const auto error = group.deletes() ? (redo ? discard(group.from, next.bin) : restore(group.from, group.bin))
            : redo ? relocate(group.from, group.to) : relocate(group.to, group.from);
        if (!error.isEmpty()) {
            from.append(group);
            QMessageBox::warning(this, redo ? tr("无法重做") : tr("无法撤销"), error);
            return;
        }
        for (auto *text : group)
            text->replay(redo);
        to.append(next);
        // 路径已经变化，引用一并写盘。保存失败时文件保持未保存状态，由用户处理。
        saveTexts(group);
        emit diskChanged();
        return;
    }
    if (!group.created.isEmpty()) {
        auto next = group;
        QString error;
        for (auto [path, bin] : next.created.asKeyValueRange()) {
            const auto index = m_index;
            if (error = redo ? restore(path, bin) : discard(path, bin); !error.isEmpty()) break;
            // 其他文件没有变化，在重新扫描完成前继续使用原来的索引。
            m_index = index;
            if (!redo) m_index.files.remove(path);
        }
        if (!error.isEmpty()) {
            from.append(next);
            QMessageBox::warning(this, redo ? tr("无法重做") : tr("无法撤销"), error);
            emit diskChanged();
            return;
        }
        for (auto *text : group)
            text->replay(redo);
        to.append(next);
        emit diskChanged();
        return;
    }
    if (group.isEmpty()) {
        Group back;
        back.snapshot = m_workspace;
        if (saveWorkspace(group.snapshot, false))
            to.append(back);
        else
            from.append(group);
        return;
    }
    if (!activeMap() && !group.contains(editor(m_stack->currentWidget())))
        activate(group.first());
    for (auto *text : group)
        text->replay(redo);
    if (group.size() > 1)
        for (auto *text : group)
            m_linked.insert(text);
    to.append(group);
}

void FileTabs::arrange()
{
    auto *active = m_stack->currentWidget();
    m_mapButton->setChecked(m_stack->currentIndex() == 0);
    const int space = width() - m_mapButton->width();
    const int count = int(m_files.size());
    const int reserve = active != m_stack->widget(0) && count > 1 && space >= 184 ? 90 : 0;
    const bool overflow = count > kMaxVisible || count * 38 + reserve > space;
    m_more->setVisible(overflow);
    const int available = space - (overflow ? m_more->width() : 0);
    const int limit = qBound(1, (available-reserve) / 38, kMaxVisible);
    const int visible = qMax(1, qMin(limit, count));
    const int normal = qBound(32, available / visible, 196);
    const bool compact = normal < 78 && active != m_stack->widget(0);
    const int selected = compact ? qBound(32, available - 38 * (visible - 1), 154) : normal;
    const int other = compact ? (available - selected) / qMax(1, visible - 1) : normal;
    int start = qMax(0, count - limit);
    if (int index = m_files.indexOf(active); index >= 0)
        start = qMin(index, start);
    for (int i = 0; i < count; ++i) {
        auto *page = m_files.at(i);
        auto *tab = button(page);
        const int size = page == active ? selected : qMax(32, other);
        const bool compactTab = size < 78;
        if (tab->property("compact").toBool() != compactTab) {
            tab->setProperty("compact", compactTab);
            tab->setToolButtonStyle(compactTab ? Qt::ToolButtonIconOnly : Qt::ToolButtonTextBesideIcon);
            tab->style()->unpolish(tab);
            tab->style()->polish(tab);
        }
        tab->setVisible(i >= start && i < start + limit);
        tab->setFixedWidth(size);
        tab->setChecked(page == active);
        const auto name = (qobject_cast<MapView *>(page) ? tr("轴 · ") : QString()) +
                          QFileInfo(pathOf(page)).fileName();
        using theme::Icon;
        // 状态优先于文件类型。外部修改和未保存最先提示。
        const auto glyph = page->property("externalChange").toBool() ? theme::icon(Icon::Warning, theme::kRed)
            : modified(page) ? theme::icon(Icon::Dot, theme::kAccent)
            : page->property("pinned").toBool() ? theme::icon(Icon::Pin, theme::kAccent)
            : page == m_preview ? theme::icon(Icon::Eye) : page->property("glyph").value<QIcon>();
        tab->setIcon(glyph);
        tab->setText(" " + tab->fontMetrics().elidedText(name, Qt::ElideMiddle, size - 66).replace("&", "&&"));
        auto *close = tab->findChild<QToolButton *>("closeTab");
        close->setAccessibleName(tr("关闭 %1").arg(name));
        close->setVisible(size >= 78);
        close->move(size - 25, (kStripHeight - close->height()) / 2 + 1);
        tab->setAccessibleName(name);
    }
}

bool FileTabs::eventFilter(QObject *object, QEvent *event)
{
    if (event->type() == QEvent::MouseButtonPress) {
        auto *mouse = static_cast<QMouseEvent *>(event);
        for (auto *page : m_files) {
            auto *tab = button(page);
            if (object == tab && mouse->button() == Qt::MiddleButton) {
                closePage(page);
                return true;
            }
        }
    }
    return QWidget::eventFilter(object, event);
}

void FileTabs::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    arrange();
}

void FileTabs::cycle(int step)
{
    const int count = m_stack->count();
    activate(m_stack->widget((m_stack->currentIndex() + step + count) % count));
}

bool FileTabs::saveCurrent()
{
    auto *page = m_stack->currentWidget();
    if (page->property("tool").toBool()) {
        emit flushRequested();
        return saveAll();
    }
    if (activeMap() || m_linked.contains(editor(page)))
        return saveAll();
    if (editor(page) && !guard->preflight(editor(page))) return false;
    if (!editor(page) || !modified(page))
        return true;
    if (!editor(page)->save(pathOf(page)))
        return false;
    guard->saved(editor(page));
    publishSaved();
    emit diskChanged();
    return true;
}

bool FileTabs::confirm(QWidget *page)
{
    if (page->property("missing").toBool() && !modified(page)) {
        activate(page);
        return QMessageBox::question(this,tr("文件已移除"),tr("关闭会放弃内存中保留的 %1。继续关闭？").arg(QFileInfo(pathOf(page)).fileName()),
            QMessageBox::Discard | QMessageBox::Cancel,QMessageBox::Cancel) == QMessageBox::Discard;
    }
    if (!modified(page))
        return true;
    activate(page);
    if (m_linked.contains(editor(page))) {
        const auto result = QMessageBox::question(this, tr("跨文件修改"),
            tr("该文件参与跨文件操作。保存全部修改后关闭？取消后可使用撤销恢复。"),
            QMessageBox::Save | QMessageBox::Cancel);
        return result == QMessageBox::Save && saveAll();
    }
    auto result = QMessageBox::question(this, tr("未保存的修改"),
        tr("是否保存对 %1 的修改？").arg(QFileInfo(pathOf(page)).fileName()),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    return result == QMessageBox::Discard || (result == QMessageBox::Save && saveCurrent());
}

bool FileTabs::confirmExit()
{
    for (auto *page : m_files)
        if (!confirm(page))
            return false;
    return true;
}

void FileTabs::closeCurrent()
{
    closePage(m_stack->currentWidget());
}

void FileTabs::closeGroup(const QList<QWidget *> &pages)
{
    // 先确认全部修改，取消时保留所有标签。
    for (auto *page : pages)
        if (!confirm(page))
            return;
    for (auto *page : pages)
        closePage(page, true);
}

void FileTabs::populateMenu(QMenu &menu, QWidget *page)
{
    const bool tool = page && page->property("tool").toBool();
    const auto path = tool ? QString() : page && qobject_cast<MapView *>(page) ?
        QDir(m_root).filePath(page->property("section").toString()) : page ? pathOf(page) : QString();
    const auto relative = m_root.isEmpty() || tool ? QString() : QDir(m_root).relativeFilePath(path);
    const bool local = page && !relative.isEmpty() && !QDir::isAbsolutePath(relative)
                       && !relative.startsWith("../");
    const bool pinned = page && page->property("pinned").toBool();
    QList<QWidget *> others, right, saved, all;
    // m_files 从右向左保存，右侧标签排在目标之前。
    bool before = true;
    for (auto *item : m_files) {
        if (item == page)
            before = false;
        if (item->property("pinned").toBool())
            continue;
        all.append(item);
        if (item != page)
            others.append(item);
        if (before)
            right.append(item);
        if (!modified(item) && !item->property("externalChange").toBool())
            saved.append(item);
    }
    auto add = [&](QString label, QString keys, bool enabled, auto callback) {
        auto *action = menu.addAction(label, &menu, callback);
        action->setShortcut(QKeySequence(keys));
        action->setEnabled(enabled);
    };
    if (page && page->property("externalChange").toBool())
        add(tr("比较并处理外部更改…"), {}, true, [this,page] { guard->resolve(editor(page)); });
    add(tr("关闭"), "Ctrl+F4", page != nullptr, [this, page] { closePage(page); });
    add(tr("关闭其他"), {}, page && !others.isEmpty(), [this, others] { closeGroup(others); });
    add(tr("关闭右侧标签页"), {}, page && !right.isEmpty(), [this, right] { closeGroup(right); });
    add(tr("关闭已保存"), "Ctrl+K, U", !saved.isEmpty(), [this, saved] { closeGroup(saved); });
    add(tr("全部关闭"), "Ctrl+K, W", !all.isEmpty(), [this, all] { closeGroup(all); });
    menu.addSeparator();
    add(tr("复制路径"), "Shift+Alt+C", page && !tool, [path] {
        QApplication::clipboard()->setText(QDir::toNativeSeparators(path));
    });
    add(tr("复制相对路径"), "Ctrl+K, Ctrl+Shift+C", local, [relative] {
        QApplication::clipboard()->setText(relative);
    });
    menu.addSeparator();
    add(tr("在文件资源管理器中显示"), "Shift+Alt+R", page && QFileInfo::exists(path), [this, path] {
        if (!QProcess::startDetached(qEnvironmentVariable("SystemRoot") + "/explorer.exe",
                                     {"/select,", QDir::toNativeSeparators(path)}))
            QMessageBox::warning(this, tr("定位文件"), tr("无法启动文件资源管理器。"));
    });
    add(tr("在项目资源管理器中显示"), {}, local, [this, path] { emit revealRequested(path); });
    menu.addSeparator();
    add(tr("保持打开状态"), "Ctrl+K, Return", page && page == m_preview, [this] {
        m_preview = nullptr;
        arrange();
    });
    add(pinned ? tr("取消固定") : tr("固定"), "Ctrl+K, Shift+Return", page != nullptr, [this, page, pinned] {
        if (page == m_preview)
            m_preview = nullptr;
        page->setProperty("pinned", !pinned);
        m_files.removeOne(page);
        m_row->removeWidget(button(page));
        if (pinned) {
            m_files.append(page);
            m_row->insertWidget(2, button(page));
        } else {
            m_files.prepend(page);
            m_row->insertWidget(m_row->count() - 1, button(page));
        }
        arrange();
    });
    if (page && editor(page)) {
        menu.addSeparator();
        add(tr("保存"), {}, modified(page), [this, page] { activate(page); saveCurrent(); });
    }
}


void FileTabs::resetHistory(ScintillaEditor *text)
{
    for (auto *history : {&m_undo, &m_redo}) {
        for (int i = history->size() - 1; i >= 0; --i) {
            if (!history->at(i).contains(text))
                continue;
            if (history->at(i).size() > 1) {
                history->remove(0, i + 1);
                break;
            }
            history->removeAt(i);
        }
    }
    m_linked.remove(text);
}

// 已保存的文件参与过跨文件操作时，保留编辑器及其撤销记录。
bool FileTabs::park(ScintillaEditor *text)
{
    constexpr int kMaxParked = 64;
    if (modified(text) || text->property("missing").toBool() || text->property("externalChange").toBool())
        return false;
    bool shared = false;
    for (const auto *history : {&m_undo, &m_redo})
        for (const auto &step : *history)
            shared |= (step.size() > 1 || !step.from.isEmpty() || !step.created.isEmpty()) && step.contains(text);
    if (!shared)
        return false;
    delete text->findChild<QObject *>("xmlAssist", Qt::FindDirectChildrenOnly);
    text->setParent(this);
    m_parked.append(text);
    if (m_parked.size() > kMaxParked) {
        auto *oldest = m_parked.takeFirst();
        resetHistory(oldest);
        oldest->deleteLater();
    }
    return true;
}

ScintillaEditor *FileTabs::unpark(const QString &path)
{
    for (auto *text : std::as_const(m_parked)) {
        if (pathOf(text).compare(path, Qt::CaseInsensitive) != 0)
            continue;
        m_parked.removeOne(text);
        const auto key = pathOf(text);
        QFile file(key);
        if (!file.open(QIODevice::ReadOnly) || file.readAll() != text->original()) {
            resetHistory(text);
            text->deleteLater();
            return nullptr;
        }
        const auto suffix = QFileInfo(key).suffix();
        attachEditor(text, suffix.compare("xml", Qt::CaseInsensitive) == 0, suffix);
        addTab(text, key, theme::fileIcon(key));
        emit sourcesChanged();
        return text;
    }
    return nullptr;
}

void FileTabs::closePage(QWidget *page, bool confirmed)
{
    if (!m_files.contains(page) || (!confirmed && !confirm(page)))
        return;
    m_files.removeOne(page);
    if (m_preview == page)
        m_preview = nullptr;
    bool parked = false;
    if (auto *text = editor(page)) {
        guard->closed(text);
        parked = park(text);
        if (!parked) resetHistory(text);
        disconnect(text, nullptr, this, nullptr);
        refreshErrors();
        emit sourcesChanged();
    }
    button(page)->hide();
    m_row->removeWidget(button(page));
    button(page)->deleteLater();
    m_stack->removeWidget(page);
    // 保留的编辑器会再次加入标签栏，不能留下已删除按钮的指针。
    page->setProperty("tabButton", {});
    if (parked) page->hide();
    else page->deleteLater();
    activate(m_stack->currentWidget());
}
}
