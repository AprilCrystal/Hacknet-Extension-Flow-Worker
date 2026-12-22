#pragma once
#include <QWidget>

class QLineEdit;
class QLabel;
class QPlainTextEdit;
class QTreeWidget;
class QToolButton;

namespace hefw {
class SimulationHost;
class FileTabs;

class SystemPanel final : public QWidget
{
public:
    SystemPanel(FileTabs *tabs, SimulationHost *host);
    void refresh();
    void run(const QString &line);
private:
    SimulationHost *host;
    QTreeWidget *tree;
    QPlainTextEdit *body, *output;
    QLineEdit *input;
    QLabel *title;
    QToolButton *source;
    QString node;
    int generation = -1;
    void showFile();
    QString selected() const;
};
}
