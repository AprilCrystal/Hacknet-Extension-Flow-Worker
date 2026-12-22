#pragma once
#include "game/VanillaAdapter.h"
#include <QWidget>
#include <functional>

class QComboBox;
class QLineEdit;
class QPlainTextEdit;
class QToolButton;

namespace hefw {
// 按取值类型选择控件的单个字段。读写由外部提供，失去焦点或确认选择时提交。
class FieldEdit final : public QWidget
{
public:
    // index 在字段存续期间必须有效，由外部保证与当前项目一致。
    FieldEdit(const QString &kind, std::function<const GameIndex &()> index, QWidget *parent = nullptr);
    QString value() const;
    // 从源码刷新。正在编辑的内容不会被覆盖。
    void refresh();
    void commit();
    void setHint(const QString &text);
    QWidget *input() const;
    std::function<QString()> read;
    std::function<void(const QString &)> write;

protected:
    bool eventFilter(QObject *object, QEvent *event) override;

private:
    void set(const QString &text);
    void choose();
    void pickColor();
    void paintColor();
    QString m_kind, m_shown;
    std::function<const GameIndex &()> m_index;
    QLineEdit *m_line = nullptr;
    QComboBox *m_combo = nullptr;
    QPlainTextEdit *m_text = nullptr;
    QToolButton *m_button = nullptr;
};
// 常用端口的名称。
const QMap<QString, QString> &portNames();
}
