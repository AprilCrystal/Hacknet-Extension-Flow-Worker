#pragma once
#include <QWidget>
#include <QJsonObject>
#include "game/VanillaAdapter.h"
#include "editor/EditService.h"
#include "project/Identity.h"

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
    QSet<QString> dirtyPaths() const;
    QMap<QString, QByteArray> buffers() const;
    void navigate(const QString &path, int line);
    void locate(ElementRef ref);
    QString applyChange(const Change &change);
    const GameIndex &index() const { return m_index; }
    bool saveAll();
    void reviewChanges();
    void clearDrafts();
    void setSplit(bool enabled);
    void highlight(ElementRef ref);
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
    void rootChanged(const QString &root);
    void sourcesChanged();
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
    void addTab(QWidget *page, const QString &key, const QString &glyph);
    void connectMap(MapView *map);
    void refreshResource(MapView *view);
    ScintillaEditor *findEditor(const QString &path) const;
    void followCursor(ScintillaEditor *text);
    MapView *m_split;
    bool m_pf = false;
    bool m_splitEnabled = false;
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
    };
    void readWorkspace();
    void layoutMenu(QMenu *menu, QString section, int index, QStringList selected);
    QJsonObject m_workspace;
    QString m_joinFrom, m_focus;
    QByteArray m_savedLayout;
    QList<Group> m_undo, m_redo;
    QSet<ScintillaEditor *> m_linked;
    QStandardItemModel *m_errors;
};

QWidget *makePreview(const QString &path, const QByteArray &sample, const QString &mime);
}
