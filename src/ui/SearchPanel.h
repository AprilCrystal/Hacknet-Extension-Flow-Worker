#pragma once
#include "FileTabs.h"
#include <QFutureWatcher>
#include <QRegularExpression>
#include <QTimer>
#include <atomic>
#include <memory>

class QComboBox;
class QLabel;
class QLineEdit;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace hefw {

struct SearchHit
{
    // 位置以去除 BOM 后的 UTF-8 字节计，与编辑器一致。
    int begin = 0, end = 0;
    int line = 1;
    QString before, match, after, replacement;
};

struct SearchResult
{
    struct File { QString path; QList<SearchHit> hits; };
    QList<File> files;
    int hits = 0, unread = 0;
    bool truncated = false;
};

// 搜索项目文本。buffers 为已打开文件的当前内容，键为绝对路径，优先于磁盘。
SearchResult searchText(const QString &root, const QString &only, const QMap<QString, QByteArray> &buffers,
                        const QRegularExpression &pattern, const QString &replacement, bool captures,
                        const std::atomic_bool *cancel = nullptr);

class SearchPanel final : public QWidget
{
    Q_OBJECT
public:
    explicit SearchPanel(FileTabs *tabs);
    // 从当前编辑器取选中文字作为搜索词。
    void begin(bool currentFile);
    void step(int direction);

protected:
    void showEvent(QShowEvent *event) override;
    bool eventFilter(QObject *object, QEvent *event) override;

private:
    void schedule(int delay);
    void run();
    void show(const SearchResult &result);
    void open(QTreeWidgetItem *item, bool focus);
    void replace(bool all);
    QRegularExpression pattern() const;
    FileTabs *m_tabs;
    QLineEdit *m_query, *m_replacement;
    QToolButton *m_case, *m_word, *m_regex, *m_swap;
    QComboBox *m_scope;
    QLabel *m_summary;
    QTreeWidget *m_list;
    QWidget *m_replaceRow;
    QTimer m_delay;
    QFutureWatcher<SearchResult> m_job;
    std::shared_ptr<std::atomic_bool> m_cancel;
    SearchResult m_result;
    bool m_stale = true;
};
}
