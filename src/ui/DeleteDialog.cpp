#include "DeleteDialog.h"
#include "Theme.h"
#include <QDialogButtonBox>
#include <QDir>
#include <QDirIterator>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace hefw {
DeleteDialog::DeleteDialog(FileTabs *tabs, const QString &path, ElementRef current, QWidget *parent)
    : QDialog(parent), m_tabs(tabs), m_path(path)
{
    setObjectName("deleteDialog");
    setWindowTitle(tr("删除资源"));
    resize(720, 420);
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
    const auto full = QDir(tabs->projectRoot()).filePath(path);
    const bool folder = QFileInfo(full).isDir();
    label(path, "heading");
    if (folder) {
        int count = 0;
        for (QDirIterator it(full, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories); it.hasNext(); it.next()) ++count;
        label(tr("文件夹，内有 %1 个文件，会一起删除。").arg(count), "body");
    }
    m_items = EditService(tabs->index()).removals(path);
    m_summary = label({}, "muted");
    m_summary->setObjectName("deleteSummary");
    m_list = new QTreeWidget;
    m_list->setObjectName("deleteReferences");
    m_list->setHeaderLabels({tr("引用位置"), tr("现在"), tr("处理方式")});
    m_list->setUniformRowHeights(true);
    m_list->setRootIsDecorated(false);
    m_list->setTextElideMode(Qt::ElideMiddle);
    m_list->header()->setStretchLastSection(true);
    m_list->setColumnWidth(0, 270);
    m_list->setColumnWidth(1, 200);
    for (const auto &item : std::as_const(m_items)) {
        const auto *e = EditService(tabs->index()).element(item.ref);
        auto way = item.kind == Removal::Clear ? tr("改为 NONE")
            : item.kind == Removal::Attribute ? tr("移除属性 %1").arg(item.fields.join(", "))
            : item.kind == Removal::Entry ? tr("移除条目") : item.note;
        if (item.careful) way += "  ·  " + item.note;
        auto *row = new QTreeWidgetItem(m_list, {
            QString("%1:%2  %3").arg(item.ref.path).arg(item.line).arg(e ? e->tag : QString()), item.before, way});
        if (item.ref == current) {
            auto bold = row->font(0);
            bold.setBold(true);
            row->setFont(0, bold);
            row->setText(0, row->text(0) + "  ·  " + tr("当前"));
        }
        for (int i = 0; i < 3; ++i) row->setToolTip(i, row->text(i));
        if (item.kind == Removal::Manual || item.careful) row->setForeground(2, theme::kAccent);
        if (item.kind != Removal::Manual) row->setCheckState(0, item.careful ? Qt::Unchecked : Qt::Checked);
    }
    m_list->setVisible(!m_items.isEmpty());
    layout->addWidget(m_list, 1);
    label(tr("文件优先移入系统回收站，不可用时移入项目的 .hefw/trash，支持撤销。只检查已识别的 XML，脚本和插件配置中的引用请用「在项目中查找」确认。"), "muted");
    if (m_items.isEmpty()) layout->addStretch(1);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Cancel)->setText(tr("取消"));
    auto *erase = buttons->addButton(m_items.isEmpty() ? tr("删除文件") : tr("删除文件及勾选的引用"), QDialogButtonBox::DestructiveRole);
    erase->setObjectName("deleteApply");
    if (current.id >= 0) {
        auto *detach = buttons->addButton(tr("仅解除当前引用"), QDialogButtonBox::AcceptRole);
        detach->setObjectName("deleteDetach");
        detach->setProperty("primary", true);
        detach->setDefault(true);
        connect(detach, &QPushButton::clicked, this, [this] {
            m_result = Detach;
            accept();
        });
    } else {
        // 避免误按回车就删除。
        erase->setAutoDefault(false);
        buttons->button(QDialogButtonBox::Cancel)->setDefault(true);
    }
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(erase, &QPushButton::clicked, this, &DeleteDialog::remove);
    connect(m_list, &QTreeWidget::itemChanged, this, &DeleteDialog::summarize);
    summarize();
}

void DeleteDialog::summarize()
{
    int chosen = 0;
    for (int i = 0; i < m_items.size(); ++i)
        chosen += m_items.at(i).kind != Removal::Manual && m_list->topLevelItem(i)->checkState(0) == Qt::Checked;
    m_summary->setText(m_items.isEmpty() ? tr("没有找到引用")
        : chosen == m_items.size() ? tr("%1 处引用会一并处理").arg(chosen)
        : tr("%1 处引用，处理其中 %2 处，其余会失效").arg(m_items.size()).arg(chosen));
}

void DeleteDialog::remove()
{
    if (!m_tabs->dirtyPaths().isEmpty()) {
        if (QMessageBox::question(this, tr("删除资源"), tr("需要先保存全部修改。现在保存？"),
                QMessageBox::Save | QMessageBox::Cancel, QMessageBox::Save) != QMessageBox::Save || !m_tabs->saveAll())
            return;
    }
    QList<Removal> chosen;
    for (int i = 0; i < m_items.size(); ++i)
        if (m_items.at(i).kind != Removal::Manual && m_list->topLevelItem(i)->checkState(0) == Qt::Checked)
            chosen.append(m_items.at(i));
    if (const auto error = m_tabs->deleteResource(m_path, chosen); !error.isEmpty()) {
        QMessageBox::warning(this, tr("未完成"), error);
        return;
    }
    m_result = Deleted;
    accept();
}

DeleteDialog::Result DeleteDialog::choose()
{
    exec();
    return m_result;
}
}
