#include "SearchPanel.h"
#include "ScintillaEditor.h"
#include "Theme.h"
#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QDirIterator>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QStringDecoder>
#include <QStyledItemDelegate>
#include <QToolButton>
#include <QTreeWidget>
#include <QtConcurrent>

namespace hefw {
namespace {
constexpr int kMaxHits = 5000;
constexpr int kMaxFiles = 60;
constexpr qint64 kMaxBytes = 16 * 1024 * 1024;

bool searchable(const QString &path)
{
    static const QSet<QString> types{"xml", "txt", "json", "md", "cs", "csv", "ini", "cfg", "html", "htm", "css", "js", "log", "svg"};
    return types.contains(QFileInfo(path).suffix().toLower());
}

QString expand(const QString &pattern, const QRegularExpressionMatch &match)
{
    QString out;
    for (int i = 0; i < pattern.size(); ++i) {
        const auto next = i + 1 < pattern.size() ? pattern.at(i + 1) : QChar();
        if (pattern.at(i) == '\\' && next.isDigit()) { out += match.captured(next.digitValue()); ++i; }
        else if (pattern.at(i) == '\\' && next == 'n') { out += '\n'; ++i; }
        else if (pattern.at(i) == '\\' && next == 't') { out += '\t'; ++i; }
        else if (pattern.at(i) == '\\' && next == '\\') { out += '\\'; ++i; }
        else out += pattern.at(i);
    }
    return out;
}

// 结果行：行号、上文、命中、下文。填写替换内容时在命中后显示新内容。
class HitDelegate final : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter *p, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        const auto parts = index.data(Qt::UserRole + 2).toStringList();
        if (parts.size() < 5) {
            QStyledItemDelegate::paint(p, option, index);
            return;
        }
        auto base = option;
        initStyleOption(&base, index);
        base.text.clear();
        option.widget->style()->drawControl(QStyle::CE_ItemViewItem, &base, p, option.widget);
        p->save();
        p->setClipRect(option.rect);
        p->setFont(theme::mono(12));
        const QFontMetrics fm(p->font());
        int x = option.rect.left() + 6;
        auto text = [&](const QString &s, const QColor &ink, const QColor &back = {}) {
            const int width = fm.horizontalAdvance(s);
            const QRect box(x, option.rect.top(), width, option.rect.height());
            if (back.isValid()) p->fillRect(box.adjusted(-1, 4, 1, -4), back);
            p->setPen(ink);
            p->drawText(box, Qt::AlignVCenter | Qt::AlignLeft, s);
            x += width;
        };
        text(parts.at(0).rightJustified(5) + "   ", theme::kDisabled);
        text(parts.at(1), theme::kMuted);
        const bool swap = index.data(Qt::UserRole + 3).toBool();
        text(parts.at(2), swap ? theme::kRed : theme::kText, theme::mix(swap ? theme::kRed : theme::kAccent, theme::kPanel, .28));
        if (swap) text(parts.at(4), theme::kGreen, theme::mix(theme::kGreen, theme::kPanel, .22));
        text(parts.at(3), theme::kMuted);
        p->restore();
    }
};
}

SearchResult searchText(const QString &root, const QString &only, const QMap<QString, QByteArray> &buffers,
                        const QRegularExpression &pattern, const QString &replacement, bool captures,
                        const std::atomic_bool *cancel)
{
    SearchResult result;
    if (!pattern.isValid() || pattern.pattern().isEmpty())
        return result;
    QStringList paths;
    if (!only.isEmpty()) {
        paths << only;
    } else if (!root.isEmpty()) {
        QStringList pending{root};
        while (!pending.isEmpty()) {
            const QDir dir(pending.takeLast());
            for (const auto &info : dir.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::NoSymLinks)) {
                const auto name = info.fileName().toCaseFolded();
                if (info.isDir()) {
                    if (name != ".hefw" && name != ".git" && name != ".vs" && name != ".idea" && name != ".vscode")
                        pending << info.absoluteFilePath();
                } else if (searchable(name)) {
                    paths << info.absoluteFilePath();
                }
            }
        }
        std::sort(paths.begin(), paths.end(), [](const auto &a, const auto &b) { return a.compare(b, Qt::CaseInsensitive) < 0; });
    }
    for (const auto &path : std::as_const(paths)) {
        if (cancel && cancel->load())
            break;
        QString text;
        if (const auto open = buffers.constFind(path); open != buffers.cend()) {
            text = QString::fromUtf8(*open);
        } else {
            QFile file(path);
            if (file.size() > kMaxBytes || !file.open(QIODevice::ReadOnly)) { ++result.unread; continue; }
            const auto bytes = file.readAll();
            QStringDecoder decoder(QStringConverter::encodingForData(bytes).value_or(QStringConverter::Utf8),
                                   QStringConverter::Flag::Stateless);
            text = decoder.decode(bytes);
            if (decoder.hasError()) { ++result.unread; continue; }
        }
        SearchResult::File found{path, {}};
        int at = 0, bytes = 0, line = 1;
        auto it = pattern.globalMatch(text);
        while (it.hasNext()) {
            const auto match = it.next();
            if (!match.capturedLength())
                continue;
            if (result.hits == kMaxHits) { result.truncated = true; break; }
            const int from = match.capturedStart(), to = match.capturedEnd();
            const auto skipped = QStringView(text).mid(at, from - at);
            bytes += skipped.toUtf8().size();
            line += skipped.count('\n');
            SearchHit hit;
            hit.begin = bytes;
            hit.line = line;
            hit.match = match.captured();
            hit.end = bytes + hit.match.toUtf8().size();
            const int start = from ? text.lastIndexOf('\n', from - 1) + 1 : 0;
            int stop = text.indexOf('\n', to);
            if (stop < 0) stop = text.size();
            int lead = qMax(start, from - 60);
            while (lead < from && text.at(lead).isSpace()) ++lead;
            hit.before = text.mid(lead, from - lead);
            hit.after = text.mid(to, qMin(stop - to, 160)).remove('\r');
            hit.replacement = captures ? expand(replacement, match) : replacement;
            found.hits.append(hit);
            ++result.hits;
            line += hit.match.count('\n');
            bytes = hit.end;
            at = to;
        }
        if (!found.hits.isEmpty())
            result.files.append(found);
        if (result.truncated)
            break;
    }
    return result;
}

SearchPanel::SearchPanel(FileTabs *tabs) : m_tabs(tabs)
{
    setObjectName("searchPanel");
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    auto row = [&](QWidget *host) {
        auto *line = new QHBoxLayout(host);
        line->setContentsMargins(8, 8, 8, 0);
        line->setSpacing(6);
        layout->addWidget(host);
        return line;
    };
    auto *first = row(new QWidget);
    auto input = [this](const QString &hint, const char *name) {
        auto *edit = new QLineEdit;
        edit->setObjectName(name);
        edit->setPlaceholderText(hint);
        edit->setAccessibleName(hint);
        edit->setClearButtonEnabled(true);
        edit->setMinimumWidth(80);
        edit->installEventFilter(this);
        return edit;
    };
    auto toggle = [this](const QString &text, const QString &tip, const char *name) {
        auto *button = new QToolButton;
        button->setText(text);
        button->setToolTip(tip);
        button->setAccessibleName(tip);
        button->setObjectName(name);
        button->setCheckable(true);
        button->setFixedSize(30, 28);
        connect(button, &QToolButton::toggled, this, [this] { schedule(0); });
        return button;
    };
    m_query = input(tr("搜索项目或当前文件"), "searchQuery");
    m_case = toggle("Aa", tr("区分大小写"), "searchCase");
    m_word = toggle("W", tr("全字匹配"), "searchWord");
    m_regex = toggle(".*", tr("正则表达式"), "searchRegex");
    m_scope = new QComboBox;
    m_scope->setObjectName("searchScope");
    m_scope->setAccessibleName(tr("搜索范围"));
    m_scope->addItems({tr("整个项目"), tr("当前文件")});
    m_swap = new QToolButton;
    m_swap->setText(tr("替换"));
    m_swap->setObjectName("searchSwap");
    m_swap->setCheckable(true);
    m_swap->setToolTip(tr("显示替换栏"));
    m_swap->setFixedHeight(28);
    first->addWidget(m_query, 1);
    for (auto *item : {m_case, m_word, m_regex}) first->addWidget(item);
    first->addWidget(m_scope);
    first->addWidget(m_swap);
    m_replaceRow = new QWidget;
    auto *second = row(m_replaceRow);
    m_replacement = input(tr("替换为"), "searchReplacement");
    auto *some = new QPushButton(tr("替换所选")), *all = new QPushButton(tr("全部替换"));
    some->setObjectName("replaceSelected");
    all->setObjectName("replaceAll");
    for (auto *button : {some, all}) button->setAutoDefault(false);
    second->addWidget(m_replacement, 1);
    second->addWidget(some);
    second->addWidget(all);
    m_replaceRow->hide();
    m_summary = new QLabel;
    m_summary->setObjectName("searchSummary");
    m_summary->setProperty("role", "muted");
    m_summary->setContentsMargins(10, 6, 10, 6);
    layout->addWidget(m_summary);
    m_list = new QTreeWidget;
    m_list->setObjectName("searchResults");
    m_list->setHeaderHidden(true);
    m_list->setUniformRowHeights(true);
    m_list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_list->setItemDelegate(new HitDelegate(m_list));
    layout->addWidget(m_list, 1);

    m_delay.setSingleShot(true);
    connect(&m_delay, &QTimer::timeout, this, &SearchPanel::run);
    connect(&m_job, &QFutureWatcher<SearchResult>::finished, this, [this] {
        if (!m_cancel || m_cancel->load()) return;
        show(m_job.result());
    });
    connect(m_query, &QLineEdit::textChanged, this, [this] { schedule(200); });
    connect(m_replacement, &QLineEdit::textChanged, this, [this] { schedule(200); });
    connect(m_scope, &QComboBox::currentIndexChanged, this, [this] { schedule(0); });
    connect(m_swap, &QToolButton::toggled, this, [this](bool on) {
        m_replaceRow->setVisible(on);
        schedule(0);
        (on ? m_replacement : m_query)->setFocus();
    });
    connect(some, &QPushButton::clicked, this, [this] { replace(false); });
    connect(all, &QPushButton::clicked, this, [this] { replace(true); });
    connect(m_list, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *item) { open(item, true); });
    connect(m_list, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem *item) {
        if (item->parent() && m_list->selectedItems().size() == 1) open(item, false);
    });
    connect(m_tabs, &FileTabs::rootChanged, this, [this] { m_result = {}; m_list->clear(); schedule(0); });
    connect(m_tabs, &FileTabs::sourcesChanged, this, [this] { schedule(500); });
    connect(m_tabs, &FileTabs::diskChanged, this, [this] { schedule(500); });
    connect(m_tabs, &FileTabs::activeFileChanged, this, [this] { if (m_scope->currentIndex()) schedule(100); });
}

void SearchPanel::begin(bool currentFile)
{
    auto *text = m_tabs->currentEditor();
    m_scope->setCurrentIndex(currentFile && text ? 1 : 0);
    if (text) {
        const auto selected = text->utf8().mid(text->send(SCI_GETSELECTIONSTART),
                                               text->send(SCI_GETSELECTIONEND) - text->send(SCI_GETSELECTIONSTART));
        if (!selected.isEmpty() && selected.size() < 200 && !selected.contains('\n')) {
            m_regex->setChecked(false);
            m_query->setText(QString::fromUtf8(selected));
        }
    }
    m_query->setFocus();
    m_query->selectAll();
    schedule(0);
}

void SearchPanel::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    if (m_stale) schedule(0);
}

bool SearchPanel::eventFilter(QObject *object, QEvent *event)
{
    if (event->type() == QEvent::KeyPress && (object == m_query || object == m_replacement)) {
        const auto *key = static_cast<QKeyEvent *>(event);
        if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
            step(key->modifiers().testFlag(Qt::ShiftModifier) ? -1 : 1);
            return true;
        }
        if (key->key() == Qt::Key_Down && !m_result.files.isEmpty()) {
            m_list->setFocus();
            return true;
        }
        if (key->key() == Qt::Key_Escape) {
            if (auto *text = m_tabs->currentEditor()) text->setFocus();
            return true;
        }
    }
    return QWidget::eventFilter(object, event);
}

QRegularExpression SearchPanel::pattern() const
{
    auto text = m_query->text();
    if (text.isEmpty()) return {};
    if (!m_regex->isChecked()) text = QRegularExpression::escape(text);
    if (m_word->isChecked()) text = "(?<!\\w)(?:" + text + ")(?!\\w)";
    auto options = QRegularExpression::UseUnicodePropertiesOption | QRegularExpression::MultilineOption;
    if (!m_case->isChecked()) options |= QRegularExpression::CaseInsensitiveOption;
    return QRegularExpression(text, options);
}

void SearchPanel::schedule(int delay)
{
    m_stale = true;
    if (isVisible()) m_delay.start(delay);
}

void SearchPanel::run()
{
    if (m_cancel) m_cancel->store(true);
    m_stale = false;
    const auto expression = pattern();
    // 已打开文件以规范路径为键，搜索也从规范路径开始，避免漏掉未保存的内容。
    const auto root = m_tabs->projectRoot().isEmpty() ? QString() : QDir(m_tabs->projectRoot()).canonicalPath();
    QString only;
    if (m_scope->currentIndex()) {
        auto *text = m_tabs->currentEditor();
        only = text ? text->property("filePath").toString() : QString();
    }
    const bool idle = m_query->text().isEmpty() || !expression.isValid() || (m_scope->currentIndex() ? only.isEmpty() : root.isEmpty());
    if (idle) {
        m_cancel.reset();
        m_result = {};
        m_list->clear();
        m_summary->setText(m_query->text().isEmpty() ? tr("Enter 跳到下一处，Shift+Enter 跳到上一处")
            : !expression.isValid() ? tr("正则表达式有误：%1").arg(expression.errorString())
            : m_scope->currentIndex() ? tr("请先打开一个文本文件") : tr("未打开项目"));
        return;
    }
    m_cancel = std::make_shared<std::atomic_bool>(false);
    const bool swap = m_swap->isChecked();
    m_job.setFuture(QtConcurrent::run([=, buffers = m_tabs->texts(), stop = m_cancel,
                                       with = swap ? m_replacement->text() : QString(), captures = m_regex->isChecked()] {
        return searchText(root, only, buffers, expression, with, captures, stop.get());
    }));
}

void SearchPanel::show(const SearchResult &result)
{
    // 刷新后仍停在原来的命中处。
    const auto *current = m_list->currentItem();
    const auto path = current ? current->data(0, Qt::UserRole).toString() : QString();
    const int begin = current ? current->data(0, Qt::UserRole + 1).toInt() : -1;
    m_result = result;
    m_list->clear();
    const QDir root(QDir(m_tabs->projectRoot()).canonicalPath());
    QTreeWidgetItem *restore = nullptr;
    for (const auto &file : result.files) {
        auto *group = new QTreeWidgetItem(m_list, {root.relativeFilePath(file.path) + "   " + QString::number(file.hits.size())});
        group->setIcon(0, theme::fileIcon(file.path));
        group->setData(0, Qt::UserRole, file.path);
        group->setData(0, Qt::UserRole + 1, -1);
        for (const auto &hit : file.hits) {
            auto *item = new QTreeWidgetItem(group);
            auto flat = [](QString s) { return s.replace('\n', ' ').replace('\r', ' ').replace('\t', ' ').left(200); };
            item->setData(0, Qt::UserRole, file.path);
            item->setData(0, Qt::UserRole + 1, hit.begin);
            item->setData(0, Qt::UserRole + 2, QStringList{QString::number(hit.line), flat(hit.before), flat(hit.match), flat(hit.after), flat(hit.replacement)});
            item->setData(0, Qt::UserRole + 3, m_swap->isChecked());
            item->setData(0, Qt::AccessibleTextRole, tr("第 %1 行 %2").arg(hit.line).arg(flat(hit.before + hit.match + hit.after)));
            if (file.path == path && hit.begin == begin) restore = item;
        }
        group->setExpanded(result.files.size() <= 40 || file.hits.size() <= 20);
    }
    if (restore) m_list->setCurrentItem(restore);
    auto text = result.hits ? tr("%1 个文件，%2 处").arg(result.files.size()).arg(result.hits) : tr("没有找到");
    if (result.truncated) text += tr("，结果过多，仅显示前 %1 处").arg(kMaxHits);
    if (result.unread) text += tr("，%1 个文件因过大或编码无法识别而跳过").arg(result.unread);
    m_summary->setText(text);
}

void SearchPanel::step(int direction)
{
    if (m_stale || m_delay.isActive() || (m_job.isRunning() && m_cancel && !m_cancel->load())) {
        m_delay.stop();
        run();
        m_job.waitForFinished();
        if (m_cancel) {
            show(m_job.result());
            m_cancel->store(true);
        }
    }
    QList<QTreeWidgetItem *> hits;
    int at = -1;
    for (int i = 0; i < m_list->topLevelItemCount(); ++i) {
        auto *group = m_list->topLevelItem(i);
        if (group == m_list->currentItem()) at = int(hits.size()) - (direction > 0 ? 1 : 0);
        for (int j = 0; j < group->childCount(); ++j) {
            if (group->child(j) == m_list->currentItem()) at = int(hits.size());
            hits << group->child(j);
        }
    }
    if (hits.isEmpty()) return;
    const int next = m_list->currentItem() ? (at + direction + int(hits.size())) % int(hits.size()) : direction > 0 ? 0 : int(hits.size()) - 1;
    m_list->setCurrentItem(hits.at(next));
    m_list->scrollToItem(hits.at(next));
    open(hits.at(next), false);
}

void SearchPanel::open(QTreeWidgetItem *item, bool focus)
{
    auto *keep = QApplication::focusWidget();
    const auto path = item->data(0, Qt::UserRole).toString();
    const int begin = item->data(0, Qt::UserRole + 1).toInt();
    const SearchHit *hit = nullptr;
    for (const auto &file : std::as_const(m_result.files))
        if (file.path == path)
            for (const auto &one : file.hits)
                if (one.begin == begin) hit = &one;
    const auto wanted = hit ? *hit : SearchHit{};
    m_tabs->openFile(path, !focus);
    auto *text = m_tabs->currentEditor();
    if (!text) return;
    if (hit) {
        if (text->utf8().mid(wanted.begin, wanted.end - wanted.begin) == wanted.match.toUtf8())
            text->selectRange(wanted.begin, wanted.end);
        else
            m_tabs->navigate(path, wanted.line);
    }
    if (!focus && keep) keep->setFocus();
}

void SearchPanel::replace(bool all)
{
    if (m_stale || m_delay.isActive() || (m_job.isRunning() && m_cancel && !m_cancel->load())) {
        m_summary->setText(tr("结果正在更新，请稍后再替换"));
        return;
    }
    QMap<QString, QList<TextPatch>> patches;
    int count = 0;
    for (int i = 0; i < m_list->topLevelItemCount(); ++i) {
        auto *group = m_list->topLevelItem(i);
        const auto &file = m_result.files.at(i);
        for (int j = 0; j < group->childCount(); ++j) {
            if (!all && !group->child(j)->isSelected() && !group->isSelected()) continue;
            const auto &hit = file.hits.at(j);
            patches[file.path].append({hit.begin, hit.end, hit.match.toUtf8(), hit.replacement.toUtf8()});
            ++count;
        }
    }
    if (patches.isEmpty()) {
        m_summary->setText(all ? tr("没有可替换的内容") : tr("请先在结果中选择要替换的条目"));
        return;
    }
    if (all && m_result.truncated) {
        QMessageBox::information(this, tr("全部替换"), tr("结果超过 %1 处，未全部列出。请缩小范围后再替换。").arg(kMaxHits));
        return;
    }
    if (patches.size() > kMaxFiles) {
        QMessageBox::information(this, tr("替换"), tr("涉及 %1 个文件，一次最多替换 %2 个。请缩小范围。").arg(patches.size()).arg(kMaxFiles));
        return;
    }
    if (patches.size() > 1 && QMessageBox::question(this, tr("替换"),
            tr("将修改 %1 个文件中的 %2 处。修改后的文件会打开但不会保存，可以一次撤销。").arg(patches.size()).arg(count),
            QMessageBox::Ok | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Ok)
        return;
    const auto error = m_tabs->replaceText(patches);
    schedule(0);
    if (!error.isEmpty()) QMessageBox::warning(this, tr("未替换"), error);
}
}
