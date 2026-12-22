#pragma once
#include <QWidget>
#include <functional>

class QLineEdit;
class QLabel;
class QPlainTextEdit;
class QTreeWidget;
class QTabWidget;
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
    std::function<void(int)> openService;
private:
    SimulationHost *host;
    QTreeWidget *tree, *services, *clues, *jobs;
    QTabWidget *views;
    QWidget *meter;
    QToolButton *analyse;
    void showProcesses();
    void showServices();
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
