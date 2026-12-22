#pragma once
#include "game/VanillaAdapter.h"
#include "project/Identity.h"
#include "layout/FlowLayout.h"
#include <QFutureWatcher>
#include <QTimer>
#include <QTreeWidget>

namespace hefw {
class FileTabs;

class GamePanel final : public QTreeWidget
{
    Q_OBJECT
public:
    explicit GamePanel(FileTabs *tabs);
signals:
    void flowReady(const FlowLayout &flow);

private:
    void request();
    void scan();
    void render();
    FileTabs *m_tabs;
    QString m_root;
    QString m_current;
    GameIndex m_index;
    QTimer m_delay;
    struct Result { IdentityBook identities; GameIndex index; FlowLayout flow; GameIndex valid; FlowCache cache; qint64 spent = 0; };
    GameIndex m_valid;
    FlowCache m_cache;
    // 停止输入后等待的时间，随分析耗时调整。
    int m_pause = 350;
    QFutureWatcher<Result> m_job;
    quint64 m_revision = 0;
    quint64 m_started = 0;
    bool m_busy = false;
};
}
