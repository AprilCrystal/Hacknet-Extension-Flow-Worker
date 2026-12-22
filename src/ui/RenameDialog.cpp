#include "RenameDialog.h"
#include "Theme.h"
#include <QDialogButtonBox>
#include <QDir>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace hefw {
namespace {
QString keyOf(const Mention &m) { return m.ref.path + "|" + QString::number(m.from); }
}

RenameDialog::RenameDialog(FileTabs *tabs, const QString &path, QWidget *parent)
    : QDialog(parent), m_tabs(tabs), m_from(path)
{
    setObjectName("renameDialog");
    setWindowTitle(tr("重命名或移动"));
    resize(720, 460);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(20, 18, 20, 16);
    layout->setSpacing(8);
    auto label = [&](const QString &text, const char *role) {
        auto *item = new QLabel(text);
        item->setTextFormat(Qt::PlainText);
        item->setWordWrap(true);
        item->setProperty("role", role);
        layout->addWidget(item);
        return item;
    };
    label(path, "heading");
    label(tr("新路径，相对项目目录。更改文件夹部分即可移动。"), "muted");
    m_path = new QLineEdit(path);
    m_path->setObjectName("renamePath");
    m_path->setAccessibleName(tr("新路径"));
    layout->addWidget(m_path);
    m_notes = label({}, "body");
    m_notes->setObjectName("renameNotes");
    theme::style(m_notes, "color:@accentHover;");
    layout->addSpacing(4);
    m_summary = label({}, "muted");
    m_summary->setObjectName("renameSummary");
    m_list = new QTreeWidget;
    m_list->setObjectName("renameReferences");
    m_list->setHeaderLabels({tr("引用位置"), tr("现在"), tr("改为")});
    m_list->setUniformRowHeights(true);
    m_list->setRootIsDecorated(false);
    m_list->setTextElideMode(Qt::ElideMiddle);
    m_list->header()->setStretchLastSection(true);
    m_list->setColumnWidth(0, 270);
    m_list->setColumnWidth(1, 200);
    layout->addWidget(m_list, 1);
    label(tr("只检查已识别的 XML。脚本、插件配置等文件中的旧路径可用「在项目中查找」确认。"), "muted");
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Cancel)->setText(tr("取消"));
    m_apply = buttons->addButton(tr("重命名并保存"), QDialogButtonBox::AcceptRole);
    m_apply->setObjectName("renameApply");
    m_apply->setProperty("primary", true);
    m_apply->setDefault(true);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &RenameDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    m_delay.setSingleShot(true);
    connect(&m_delay, &QTimer::timeout, this, &RenameDialog::refresh);
    connect(m_path, &QLineEdit::textChanged, this, [this] {
        m_apply->setEnabled(false);
        m_delay.start(120);
    });
    connect(m_list, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem *item) {
        if (!m_filling) m_choices[item->data(0, Qt::UserRole).toString()] = item->checkState(0) == Qt::Checked;
    });
    refresh();
    m_path->setFocus();
    const int name = path.lastIndexOf('/') + 1, dot = path.lastIndexOf('.');
    m_path->setSelection(name, (dot > name ? dot : int(path.size())) - name);
}

void RenameDialog::refresh()
{
    const auto to = QDir::cleanPath(QDir::fromNativeSeparators(m_path->text().trimmed()));
    const EditService service(m_tabs->index());
    const bool same = to == m_from || m_path->text().trimmed().isEmpty();
    // 路径未改时用占位名列出引用，便于先了解影响范围。
    m_changes = service.mentions(m_from, same ? "\x01/" + m_from : to);
    if (same) m_changes.removeIf([](const Mention &m) { return m.from < 0; });
    m_filling = true;
    m_list->clear();
    int manual = 0;
    for (const auto &change : std::as_const(m_changes)) {
        const bool fixed = change.from < 0;
        manual += fixed;
        auto *item = new QTreeWidgetItem(m_list, {
            QString("%1:%2  %3").arg(change.ref.path).arg(change.line).arg(change.field),
            change.before, fixed ? change.note : same ? QString() : change.after});
        for (int i = 0; i < 3; ++i) item->setToolTip(i, item->text(i));
        if (fixed) {
            item->setForeground(2, theme::kAccent);
            continue;
        }
        item->setData(0, Qt::UserRole, keyOf(change));
        item->setCheckState(0, m_choices.value(keyOf(change), change.certain) ? Qt::Checked : Qt::Unchecked);
        if (!change.certain) item->setToolTip(0, tr("文字与路径相同，但不确定是引用，默认不改"));
    }
    m_filling = false;
    auto text = m_changes.isEmpty() ? tr("没有找到引用") : tr("%1 处引用，勾选的会一并修改").arg(m_changes.size() - manual);
    if (manual) text += tr("，另有 %1 处需要留意").arg(manual);
    m_summary->setText(text);
    auto notes = same ? QStringList() : service.moveWarnings(m_from, to);
    if (!same && QFileInfo(m_from).suffix().compare(QFileInfo(to).suffix(), Qt::CaseInsensitive) != 0)
        notes.prepend(tr("扩展名发生了变化。"));
    m_notes->setText(notes.join('\n'));
    m_notes->setVisible(!notes.isEmpty());
    m_apply->setEnabled(!same);
}

void RenameDialog::accept()
{
    if (m_delay.isActive()) {
        m_delay.stop();
        refresh();
    }
    if (!m_apply->isEnabled())
        return;
    QList<Mention> chosen;
    for (int i = 0; i < m_changes.size(); ++i)
        if (m_changes.at(i).from >= 0 && m_list->topLevelItem(i)->checkState(0) == Qt::Checked)
            chosen.append(m_changes.at(i));
    const auto error = m_tabs->moveResource(m_from, m_path->text(), chosen);
    if (error.isEmpty())
        QDialog::accept();
    else
        QMessageBox::warning(this, tr("未完成"), error);
}
}
