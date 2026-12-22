#pragma once
#include <QObject>

class QMenu;
namespace hefw {
class FileTabs;
class ScintillaEditor;

class XmlAssist final : public QObject {
public:
    XmlAssist(ScintillaEditor *editor, FileTabs *tabs);
    void menu(QMenu &menu, QPoint point);
    static void library(FileTabs *tabs, QString table = {}, QString name = {});
protected:
    bool eventFilter(QObject *object, QEvent *event) override;
private:
    void complete();
    void insert(const QString &choice);
    void lookup(int position, bool references, bool hover = false);
    ScintillaEditor *edit;
    FileTabs *tabs;
};
}
