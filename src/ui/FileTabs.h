#pragma once
#include <QWidget>
#include <QJsonObject>
#include "game/VanillaAdapter.h"
#include "editor/EditService.h"
#include "canvas/CanvasEdit.h"
#include "project/Identity.h"
#include <functional>

class QHBoxLayout;
class QMenu;
class QStackedWidget;
class QToolButton;
class QStandardItemModel;

namespace hefw {
class ScintillaEditor;
class ProjectGuard;
class MapView;
struct FlowLayout;

// 以 UTF-8 字节定位的替换。old 用于确认内容没有变化。
struct TextPatch { int from, to; QByteArray old, content; };

class FileTabs final : public QWidget
{
    Q_OBJECT
public:
    FileTabs(QWidget *map, const QIcon &icon, QWidget *parent = nullptr);
    void openFile(const QString &path, bool preview = false);
    void setProjectRoot(const QString &root, bool pf = false);
    const QString &projectRoot() const { return m_root; }
    bool pathfinder() const { return m_pf; }
    void setPathfinder(bool pf) { m_pf = pf; emit diskChanged(); }
    void setGameIndex(const GameIndex &index);
    IdentityBook identities;
    // 调用表与流程图共用的条目剪贴板。cut 只在 source 仍是当前源码时有效。
    struct Clip {
        QStringList copies;
        QList<ElementRef> cut;
        QString type, source;
    } clip;
    // 复制同一父元素下的条目，返回失败原因。
    QString copyEntries(const QList<ElementRef> &rows, bool cut);
    // 打开资源：时间轴类在画布中打开，其余定位源码。
    void openTarget(const QString &path);
    // 工具页面，不对应单个文件。同名页面已打开时切换过去并返回它。
    QWidget *toolPage(const QString &key) const;
    void openTool(QWidget *page, const QString &key, const QIcon &glyph);
    // 在管理器中打开资源，没有对应管理器时返回 false。
    std::function<bool(const QString &path)> manage;
    // 在游戏预览中连接到节点。
    std::function<void(const QString &path)> preview;
    QSet<QString> dirtyPaths() const;
    QMap<QString, QByteArray> buffers() const;
    void navigate(const QString &path, int line);
    void locate(ElementRef ref);
    QString applyChange(const Change &change);
    // 索引与编辑器中的内容一致，元素序号可以直接使用。
    bool current(const QString &path) const;
    // 编辑器中的内容，未打开时为索引中的源码。
    QString textOf(const QString &path) const;
    // 重新缩进当前 XML，可撤销，不自动保存。
    QString formatCurrent();
    // 替换任意文本文件的内容，全部成功或全部不改，合并为一步撤销。键为绝对路径。
    QString replaceText(const QMap<QString, QList<TextPatch>> &changes);
    // 移动或重命名项目内的文件或文件夹，改写选中的引用并保存，合并为一步撤销。返回失败原因。
    QString moveResource(const QString &from, const QString &to, const QList<Mention> &changes);
    // 把文件或文件夹移入系统回收站或项目回收站，处理选中的引用并保存，合并为一步撤销。返回失败原因。
    QString deleteResource(const QString &path, const QList<Removal> &items);
    // 固定位置的文件和编辑器数据，不能移动或删除。
    static bool isFixed(const QString &path);
    // 已打开文本的当前内容，键为绝对路径。
    QMap<QString, QByteArray> texts() const;
    const GameIndex &index() const { return m_index; }
    bool saveAll();
    void reviewChanges();
    void clearDrafts();
    void setSplit(bool enabled);
    // 是否在所有画布上显示源码注释。
    void showNotes(bool visible);
    // 在所有画布上标出真实游戏当前所在的任务，传空清除。
    void setLive(const QString &mission);
    void highlight(ElementRef ref);
    // 在流程图中定位，多处展示且无法判断时在 at 处列出供选择。
    void revealInFlow(ElementRef ref, QPoint at);
    // 光标所在的源码对象。源码尚未重新解析时无效。
    ElementRef elementAt(ScintillaEditor *text) const;
    ScintillaEditor *currentEditor() const;
    MapView *activeMap() const;
    MapView *visibleMap() const;
    QJsonObject workspace() const { return m_workspace; }
    bool saveWorkspace(QJsonObject next, bool record = true);
    void addAxis(ElementRef ref, QString owner = {});
    void remapWorkspace(const QMap<QString,QString> &changes);
    void updateFlow(const FlowLayout &flow);
    void showMap();
    void openTimeline(const QString &section);
    bool saveCurrent();
    void closeCurrent();
    bool confirmExit();
    void cycle(int step);
    void undo();
    void redo();
    void showError(int row);
    QStandardItemModel *errors() const { return m_errors; }

signals:
    void layoutChanged();
    void indexChanged();
    void elementPicked(ElementRef ref);
    void caretMoved(ElementRef ref);
    void nodeMenu(QMenu *menu, ElementRef ref);
    void canvasEdit(const CanvasEdit &edit, MapView *map);
    void rootChanged(const QString &root);
    void sourcesChanged();
    // 可视化编辑后立即重新解析，不等待输入停顿。
    void refreshRequested();
    // 保存前提交工具页面中正在编辑的内容。
    void flushRequested();
    void diskChanged();
    void activeFileChanged(const QString &path);
    void mapZoomChanged(int level);
    void revealRequested(const QString &path);

protected:
    void resizeEvent(QResizeEvent *event) override;
    bool eventFilter(QObject *object, QEvent *event) override;

private:
    friend class ProjectGuard;
    ProjectGuard *guard;
    void publishSaved();
    void resetHistory(ScintillaEditor *text);
    void openRecovered(const QString &path, const QByteArray &base);
    void attachEditor(ScintillaEditor *text, bool xml, QString suffix);
    void addTab(QWidget *page, const QString &key, const QIcon &glyph);
    void connectMap(MapView *map);
    void refreshResource(MapView *view);
    ScintillaEditor *findEditor(const QString &path) const;
    void followCursor(ScintillaEditor *text);
    MapView *m_split;
    bool m_pf = false;
    bool m_splitEnabled = false;
    bool m_notes = true;
    QString m_live;
    bool m_editing = false;
    std::shared_ptr<const FlowLayout> m_flow;
    void activate(QWidget *page);
    void populateMenu(QMenu &menu, QWidget *page);
    void closeGroup(const QList<QWidget *> &pages);
    QString m_root;
    GameIndex m_index;
    QWidget *m_preview = nullptr;
    void arrange();
    void refreshErrors();
    void replay(bool redo);
    bool confirm(QWidget *page);
    void closePage(QWidget *page, bool confirmed = false);
    QStackedWidget *m_stack;
    QHBoxLayout *m_row;
    QToolButton *m_mapButton;
    QToolButton *m_more;
    QList<QWidget *> m_files;
    struct Group : QList<ScintillaEditor *> {
        using QList::QList;
        QJsonObject snapshot;
        // 移动资源的前后相对路径，为空表示普通操作。
        QString from, to;
        // 删除资源时 to 为空，bin 是它在回收站中的位置。
        QString bin;
        // 一并新建的文件，撤销后对应它们在回收站中的位置。
        QMap<QString, QString> created;
        bool deletes() const { return !from.isEmpty() && to.isEmpty(); }
    };
    // 移入回收站。restore 从 bin 移回原处。
    QString discard(const QString &path, QString &bin);
    QString restore(const QString &path, const QString &bin);
    QString relocate(const QString &from, const QString &to);
    bool saveTexts(const QList<ScintillaEditor *> &texts);
    static QJsonObject remapped(QJsonObject layout, const QMap<QString,QString> &changes);
    // 已移动文件但索引尚未重建，流程中的路径暂时不可用于校正布局。
    bool m_relocated = false;
    struct Edit { ScintillaEditor *text; int from, to; QByteArray content; };
    QString commit(const QList<Edit> &edits);
    void readWorkspace();
    bool writeWorkspace(const QJsonObject &next, bool report);
    void followAnchors();
    void flushLayout();
    // 内存中的布局比磁盘新，等源码保存后再写入。
    bool m_layoutPending = false;
    // 已关闭但仍被跨文件历史引用的编辑器。重新打开或撤销时复用。
    QList<ScintillaEditor *> m_parked;
    bool park(ScintillaEditor *text);
    ScintillaEditor *unpark(const QString &path);
    void layoutMenu(QMenu *menu, QString section, int index, QStringList selected);
    QJsonObject m_workspace;
    QString m_joinFrom, m_focus;
    // 跨任务触发的起点，确认前只保存在内存。
    QJsonObject m_linkFrom;
    void announce(int places);
    QByteArray m_savedLayout;
    QList<Group> m_undo, m_redo;
    QSet<ScintillaEditor *> m_linked;
    QStandardItemModel *m_errors;
};

QWidget *makePreview(const QString &path, const QByteArray &sample, const QString &mime);
}
