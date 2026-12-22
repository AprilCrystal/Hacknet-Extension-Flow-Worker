#include "FileTabs.h"
#include "ProjectGuard.h"
#include "XmlAssist.h"
#include "canvas/MapView.h"
#include <QDir>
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
#include <QToolButton>

namespace hefw {
namespace {
constexpr int kTextLimit = 16 * 1024 * 1024;
constexpr int kMaxVisible = 12;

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
    setStyleSheet(R"(
        #fileTabs, QStackedWidget { background: #191a1c; }
        #strip { background: #292a2d; }
        #strip QToolButton { background: #292a2d; padding: 0 3px; border: none;
            border-left: 1px solid #1c1d20; border-bottom: 2px solid transparent; }
        #strip QToolButton:hover { background: #38393d; }
        #strip QToolButton:focus { border-bottom: 2px solid #e5ad63; }
        #strip QToolButton:checked { background: #1e1f22; border-bottom: 2px solid #d4a260; }
        QPlainTextEdit { background: #191a1c; color: #dedede; border: none;
            selection-background-color: #465670; font: 14px "Consolas"; padding: 8px; }
        QToolButton:checked { color: #e5ad63; }
    )");
    setMinimumWidth(160);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    auto *strip = new QWidget;
    strip->setObjectName("strip");
    strip->setFixedHeight(32);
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
    m_mapButton->setFixedSize(92, 32);
    m_mapButton->setCheckable(true);
    connect(m_mapButton, &QToolButton::clicked, this, [this, map] { activate(map); });
    m_row->addWidget(m_mapButton);
    m_row->addStretch();
    m_more = new QToolButton;
    m_more->setObjectName("allFiles");
    m_more->setArrowType(Qt::DownArrow);
    m_more->setAccessibleName(tr("全部文件"));
    m_more->setToolTip(tr("全部文件"));
    m_more->setFixedSize(30, 32);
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
    addTab(page, key, media ? "▶" : mime.startsWith("image/") ? "▧" : editor(page) ? "≡" : "#");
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
    addTab(text,path,"≡");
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
    text->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(text, &QWidget::customContextMenuRequested, this, [this, text, assist](QPoint pos) {
        QMenu menu(this);
        if (assist) assist->menu(menu,pos);
        menu.addAction(tr("撤销"), this, &FileTabs::undo)->setEnabled(!m_undo.isEmpty());
        menu.addAction(tr("重做"), this, &FileTabs::redo)->setEnabled(!m_redo.isEmpty());
        menu.addSeparator();
        const bool writable = !text->send(SCI_GETREADONLY);
        const bool selected = !text->send(SCI_GETSELECTIONEMPTY);
        menu.addAction(tr("剪切"), text, [text] { text->send(SCI_CUT); })->setEnabled(writable && selected);
        menu.addAction(tr("复制"), text, [text] { text->send(SCI_COPY); })->setEnabled(selected);
        menu.addAction(tr("粘贴"), text, [text] { text->send(SCI_PASTE); })->setEnabled(text->send(SCI_CANPASTE));
        menu.addAction(tr("全选"), text, [text] { text->send(SCI_SELECTALL); });
        menu.exec(text->viewport()->mapToGlobal(pos));
    });
}

void FileTabs::addTab(QWidget *page, const QString &key, const QString &glyph)
{
    auto *tab = new QToolButton;
    tab->setCheckable(true);
    tab->setFixedHeight(32);
    tab->setObjectName("documentTab");
    auto *close = new QToolButton(tab);
    close->setObjectName("closeTab");
    close->setFixedSize(21, 21);
    close->setText("×");
    close->setToolTip(tr("关闭文件"));
    close->setStyleSheet("#strip QToolButton#closeTab { border:none; background: transparent; padding:0; }"
                         "#strip QToolButton#closeTab:hover { background: #49494b; }");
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

void FileTabs::connectMap(MapView *map)
{
    connect(map, &MapView::elementPicked, this, [this](ElementRef ref) {
        emit elementPicked(ref);
        if (m_splitEnabled)
            locate(ref);
    });
    connect(map, &MapView::layoutMenu, this, &FileTabs::layoutMenu);
    connect(map, &MapView::axesMoved, this, [this](QStringList ids, QPointF delta) {
        auto next = m_workspace;
        auto axes = next["axes"].toObject();
        for (const auto &id : ids) {
            if (!axes.contains(id)) return;
            auto axis = axes[id].toObject();
            axis["x"] = axis["x"].toDouble() + delta.x();
            axis["y"] = axis["y"].toDouble() + delta.y();
            axes[id] = axis;
        }
        next["axes"] = axes;
        if (!saveWorkspace(next))
            emit layoutChanged();
    });
    connect(map, &MapView::nodeMenu, this, &FileTabs::nodeMenu);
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
    addTab(view, (resource ? tr("资源") : tr("时间轴")) + "/" + section, "↦");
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
        if (qobject_cast<MapView *>(page))
            closePage(page);
    showMap();
    guard->checkpoint();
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

void FileTabs::followCursor(ScintillaEditor *text)
{
    if (m_editing || m_root.isEmpty() || text != m_stack->currentWidget())
        return;
    const auto path = QDir(m_root).relativeFilePath(pathOf(text));
    const auto *doc = EditService(m_index).document(path);
    if (!doc || !text->property("indexed").toBool())
        return;
    const int pos = text->send(SCI_COUNTCODEUNITS, 0, text->send(SCI_GETSELECTIONSTART));
    for (int i = doc->elements.size() - 1; i >= 0; --i) {
        const auto &e = doc->elements.at(i);
        if (pos >= e.begin && pos < e.end) {
            if (m_splitEnabled)
                m_split->highlight({path, i});
            emit caretMoved({path, i});
            break;
        }
    }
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
    struct Patch { ScintillaEditor *text; int from, to; QByteArray content; };
    QList<Patch> patches;
    auto *previous = m_stack->currentWidget();
    for (const auto &[path, value] : change.replacements.asKeyValueRange()) {
        const auto *doc = EditService(m_index).document(path);
        if (!doc)
            return tr("无法编辑无效的 XML。");
        if (value == doc->source)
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
        const QByteArray old = doc->source.toUtf8();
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
    if (patches.isEmpty())
        return {};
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
    identities.prepare(change,m_index);
    arrange();
    return {};
}

void FileTabs::reviewChanges() { guard->review(); }
void FileTabs::clearDrafts() { guard->clearDrafts(); }

void FileTabs::publishSaved()
{
    if (!m_index.disk || !dirtyPaths().isEmpty()) return;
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
        severity->setForeground(QColor("#ff8585"));
        m_errors->appendRow({severity, message, file, new QStandardItem(QString::number(error.line)),
                              new QStandardItem(QString::number(error.column))});
    }
    for (const auto &[path, doc] : m_index.files.asKeyValueRange()) {
        const auto absolute = QDir(m_root).filePath(path);
        if (invalid.contains(absolute.toCaseFolded()))
            continue;
        for (const auto &issue : doc.issues) {
            auto *file = new QStandardItem(QFileInfo(path).fileName());
            file->setToolTip(path);
            file->setData(absolute, Qt::UserRole);
            file->setData(issue.line, Qt::UserRole + 1);
            auto *message = new QStandardItem(issue.message);
            message->setToolTip(issue.message);
            bool fatal = doc.malformed || issue.message.contains("引用超出") || issue.message.contains("引用类型不符") ||
                         issue.message.contains("不是有效数字");
            auto *level = new QStandardItem(fatal ? tr("错误") : tr("警告"));
            level->setForeground(QColor(fatal ? "#ff8585" : "#e5ad63"));
            m_errors->appendRow({level, message, file, new QStandardItem(QString::number(issue.line)),
                                 new QStandardItem});
        }
    }
    for (const auto &r : std::as_const(m_index.reports)) {
        auto *file = new QStandardItem(r.path.isEmpty() ? "Plugins" : QFileInfo(r.path).fileName());
        if (!r.path.isEmpty()) {
            file->setData(QDir(m_root).filePath(r.path),Qt::UserRole);
            file->setData(r.line,Qt::UserRole + 1);
            file->setToolTip(r.path);
        }
        auto *message = new QStandardItem(r.message);
        message->setToolTip(r.message.toHtmlEscaped());
        auto *severity = new QStandardItem(r.error ? tr("错误") : tr("警告"));
        severity->setForeground(QColor(r.error ? "#ff8585" : "#e5ad63"));
        m_errors->appendRow({severity,message,file,new QStandardItem(QString::number(r.line)),new QStandardItem});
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
    const int normal = qBound(32, available / visible, 178);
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
            tab->setStyleSheet(compactTab ? "QToolButton#documentTab { font-size: 11px; }" : "");
        }
        tab->setVisible(i >= start && i < start + limit);
        tab->setFixedWidth(size);
        tab->setChecked(page == active);
        const auto name = (qobject_cast<MapView *>(page) ? tr("轴 · ") : QString()) +
                          QFileInfo(pathOf(page)).fileName();
        const auto glyph = page->property("externalChange").toBool() ? QString("⚠") : modified(page) ? QString("●") : page->property("pinned").toBool()
            ? QString("◆") : page == m_preview ? QString("◇") : page->property("glyph").toString();
        auto label = tab->fontMetrics().elidedText(name, Qt::ElideMiddle, size - 48);
        tab->setText(size < 78 ? glyph : glyph + "  " + label.replace("&", "&&") + "   ");
        auto *close = tab->findChild<QToolButton *>("closeTab");
        close->setAccessibleName(tr("关闭 %1").arg(name));
        close->setVisible(size >= 78);
        close->move(size - 23, 5);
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
    menu.setStyleSheet("QMenu { background:#222224; padding:5px; border:1px solid #39393b; }"
                       "QMenu::item { padding:5px 20px; color:#dedede; }"
                       "QMenu::item:selected { background:#38383b; border-radius:4px; }"
                       "QMenu::item:disabled { color:#79797d; }"
                       "QMenu::separator { height:1px; background:#353538; margin:4px 0; }");
    const auto path = page && qobject_cast<MapView *>(page) ?
        QDir(m_root).filePath(page->property("section").toString()) : page ? pathOf(page) : QString();
    const auto relative = m_root.isEmpty() ? QString() : QDir(m_root).relativeFilePath(path);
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
    add(tr("复制路径"), "Shift+Alt+C", page != nullptr, [path] {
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

void FileTabs::closePage(QWidget *page, bool confirmed)
{
    if (!m_files.contains(page) || (!confirmed && !confirm(page)))
        return;
    m_files.removeOne(page);
    if (m_preview == page)
        m_preview = nullptr;
    if (auto *text = editor(page)) {
        guard->closed(text);
        resetHistory(text);
        disconnect(text, nullptr, this, nullptr);
        refreshErrors();
        emit sourcesChanged();
    }
    button(page)->hide();
    m_row->removeWidget(button(page));
    button(page)->deleteLater();
    m_stack->removeWidget(page);
    page->deleteLater();
    activate(m_stack->currentWidget());
}
}
