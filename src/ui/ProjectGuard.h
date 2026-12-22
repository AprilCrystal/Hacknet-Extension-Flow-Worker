#pragma once
#include <QFileSystemWatcher>
#include <QFutureWatcher>
#include <QTimer>
#include <QSet>
#include <QMap>

class QLabel;
class QPushButton;
class QWidget;
namespace hefw {
class FileTabs;
class ScintillaEditor;
class ProjectGuard : public QObject {
public:
    explicit ProjectGuard(FileTabs *owner);
    void reset();
    void opened(ScintillaEditor *editor);
    void closed(ScintillaEditor *editor);
    void saved(ScintillaEditor *editor);
    void clearDrafts();
    // 移动前停止监听该路径及其内容，之后调用 poke 重新扫描。
    void release(const QString &path);
    void poke() { changes.start(); }
    void checkpoint();
    void review();
    bool preflight(ScintillaEditor *text);
    void resolve(ScintillaEditor *editor);
    static QString merge(QString base, QString local, QString disk);
private:
    struct Snapshot {
        QMap<QString,QByteArray> files;
        QSet<QString> directories;
        int generation;
    };
    FileTabs *tabs;
    QWidget *bar;
    QLabel *notice;
    QPushButton *action;
    QFileSystemWatcher watch;
    QFutureWatcher<Snapshot> scan;
    QTimer changes, periodic, autosave;
    int generation = 0;
    bool busy = false, again = false, comparing = false;
    QMap<QString,QByteArray> known, own;
    QSet<ScintillaEditor *> pending;
    QStringList recovery;
    QString problem;
    QString session;
    void request();
    void accept(const Snapshot &snapshot);
    void inspect(ScintillaEditor *editor);
    void refresh();
    void recover(const QString &file);
    void discard(ScintillaEditor *editor);
    void rebase(ScintillaEditor *editor, const QByteArray &bytes, const QByteArray &result);
    QString relative(const QString &path) const;
};
}
