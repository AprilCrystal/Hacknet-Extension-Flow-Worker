#include "FieldEdit.h"
#include "Theme.h"
#include <QColorDialog>
#include <QComboBox>
#include <QCompleter>
#include <QEvent>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

namespace hefw {
namespace {
// 游戏用逗号、空白和斜杠分隔。
QStringList split(const QString &text, bool spaces)
{
    static const QRegularExpression all(R"([,\s/]+)"), commas(",");
    QStringList out;
    for (const auto &part : text.split(spaces ? all : commas, Qt::SkipEmptyParts))
        if (!part.trimmed().isEmpty()) out << part.trimmed();
    return out;
}
}

const QMap<QString, QString> &portNames()
{
    static const QMap<QString, QString> names{{"22", "SSH"}, {"21", "FTP"}, {"25", "SMTP"}, {"80", "HTTP"}, {"1433", "SQL"},
        {"104", "Medical"}, {"3659", "eOS"}, {"6881", "Torrent"}, {"443", "SSL"}, {"211", "Transfer"}, {"32", "Signal Scramble"},
        {"9418", "Version Control"}, {"192", "Pacific"}, {"554", "RTSP"}, {"3724", "Blizzard"}};
    return names;
}

FieldEdit::FieldEdit(const QString &kind, std::function<const GameIndex &()> index, QWidget *parent)
    : QWidget(parent), m_kind(kind), m_index(std::move(index))
{
    auto *row = new QHBoxLayout(this);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(6);
    if (kind == "body") {
        m_text = new QPlainTextEdit;
        m_text->setTabChangesFocus(true);
        m_text->setFixedHeight(96);
        m_text->installEventFilter(this);
        row->addWidget(m_text);
        // 停顿后提交，其他面板能及时看到结果。
        auto *pause = new QTimer(this);
        pause->setSingleShot(true);
        pause->setInterval(900);
        connect(m_text, &QPlainTextEdit::textChanged, pause, qOverload<>(&QTimer::start));
        connect(pause, &QTimer::timeout, this, &FieldEdit::commit);
        setFocusProxy(m_text);
        return;
    }
    const bool list = kind == "computers" || kind == "flags" || kind == "ports";
    if (kind.isEmpty() || kind == "text" || kind == "id" || kind == "number" || kind == "color" || list) {
        m_line = new QLineEdit;
        row->addWidget(m_line, 1);
        connect(m_line, &QLineEdit::editingFinished, this, &FieldEdit::commit);
        setFocusProxy(m_line);
        if (kind == "color" || list) {
            m_button = new QToolButton;
            m_button->setProperty("boxed", true);
            m_button->setText(kind == "color" ? QString() : tr("选择"));
            m_button->setAccessibleName(tr("选择"));
            row->addWidget(m_button);
            connect(m_button, &QToolButton::clicked, this, [this] { m_kind == "color" ? pickColor() : choose(); });
            if (kind == "color") connect(m_line, &QLineEdit::textChanged, this, &FieldEdit::paintColor);
        }
        return;
    }
    m_combo = new QComboBox;
    m_combo->setEditable(true);
    m_combo->setInsertPolicy(QComboBox::NoInsert);
    m_combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_combo->setMinimumContentsLength(8);
    m_combo->setMaxVisibleItems(16);
    m_combo->completer()->setCompletionMode(QCompleter::PopupCompletion);
    m_combo->completer()->setFilterMode(Qt::MatchContains);
    // 滚动页面时不误改取值。
    m_combo->installEventFilter(this);
    row->addWidget(m_combo, 1);
    connect(m_combo, &QComboBox::activated, this, &FieldEdit::commit);
    connect(m_combo->lineEdit(), &QLineEdit::editingFinished, this, &FieldEdit::commit);
    setFocusProxy(m_combo);
}

QWidget *FieldEdit::input() const
{
    if (m_text) return m_text;
    if (m_combo) return m_combo;
    return m_line;
}

QString FieldEdit::value() const
{
    return m_text ? m_text->toPlainText() : m_combo ? m_combo->currentText() : m_line->text();
}

void FieldEdit::set(const QString &text)
{
    if (value() == text) return;
    const QSignalBlocker quiet(input());
    if (m_text) m_text->setPlainText(text);
    else if (m_combo) m_combo->setEditText(text);
    else m_line->setText(text);
    paintColor();
}

void FieldEdit::refresh()
{
    const auto now = read ? read() : QString();
    // 有尚未提交的输入时保留。
    if (value() != m_shown && (input()->hasFocus() || (m_combo && m_combo->lineEdit()->hasFocus()))) return;
    m_shown = now;
    set(now);
}

void FieldEdit::commit()
{
    const auto next = value();
    if (next == m_shown || !write) return;
    m_shown = next;
    write(next);
}

void FieldEdit::setHint(const QString &text)
{
    if (m_line) m_line->setPlaceholderText(text);
    if (m_combo) m_combo->lineEdit()->setPlaceholderText(text);
    if (m_text) m_text->setPlaceholderText(text);
}

bool FieldEdit::eventFilter(QObject *object, QEvent *event)
{
    if (object == m_text && event->type() == QEvent::FocusOut) commit();
    if (object == m_combo) {
        if (event->type() == QEvent::Wheel && !m_combo->hasFocus()) { event->ignore(); return true; }
        // 展开时才取候选项，打开大表单不必逐个计算。
        if (event->type() == QEvent::FocusIn || event->type() == QEvent::MouseButtonPress) {
            auto items = valueChoices(m_index(), m_kind, value());
            items.removeDuplicates();
            if (m_combo->count() != items.size() || (!items.isEmpty() && m_combo->itemText(0) != items.first())) {
                const auto text = m_combo->currentText();
                const QSignalBlocker quiet(m_combo);
                m_combo->clear();
                m_combo->addItems(items);
                m_combo->setCurrentIndex(m_combo->findText(text));
                m_combo->setEditText(text);
            }
        }
    }
    return QWidget::eventFilter(object, event);
}

void FieldEdit::choose()
{
    auto *popup = new QFrame(this, Qt::Popup);
    popup->setObjectName("fieldChoices");
    popup->setAttribute(Qt::WA_DeleteOnClose);
    auto *layout = new QVBoxLayout(popup);
    layout->setContentsMargins(6, 6, 6, 6);
    auto *search = new QLineEdit;
    search->setPlaceholderText(tr("筛选"));
    auto *list = new QListWidget;
    list->setMinimumSize(260, 260);
    layout->addWidget(search);
    layout->addWidget(list);
    const bool spaces = m_kind != "flags";
    const auto chosen = split(value(), spaces);
    QStringList items = m_kind == "ports" ? portNames().keys() : valueChoices(m_index(), m_kind, {});
    if (m_kind == "ports") std::sort(items.begin(), items.end(), [](const auto &a, const auto &b) { return a.toInt() < b.toInt(); });
    for (const auto &item : chosen) if (!items.contains(item, Qt::CaseInsensitive)) items.prepend(item);
    for (const auto &item : std::as_const(items)) {
        auto *entry = new QListWidgetItem(m_kind == "ports" && portNames().contains(item) ? item + "   " + portNames().value(item) : item, list);
        entry->setData(Qt::UserRole, item);
        entry->setFlags(entry->flags() | Qt::ItemIsUserCheckable);
        entry->setCheckState(chosen.contains(item, Qt::CaseInsensitive) ? Qt::Checked : Qt::Unchecked);
    }
    if (items.isEmpty()) (new QListWidgetItem(tr("没有可选项，可直接输入"), list))->setFlags(Qt::NoItemFlags);
    connect(search, &QLineEdit::textChanged, list, [list](const QString &text) {
        for (int i = 0; i < list->count(); ++i) list->item(i)->setHidden(!list->item(i)->text().contains(text, Qt::CaseInsensitive));
    });
    connect(list, &QListWidget::itemChanged, this, [this, list] {
        QStringList out;
        for (int i = 0; i < list->count(); ++i)
            if (list->item(i)->checkState() == Qt::Checked) out << list->item(i)->data(Qt::UserRole).toString();
        m_line->setText(out.join(m_kind == "ports" ? ", " : ","));
    });
    connect(popup, &QObject::destroyed, this, &FieldEdit::commit);
    popup->move(mapToGlobal(QPoint(0, height() + 2)));
    popup->show();
    search->setFocus();
}

void FieldEdit::paintColor()
{
    if (m_kind != "color") return;
    const auto parts = split(m_line->text(), true);
    const QColor color = parts.size() < 3 ? QColor(Qt::white) : QColor(qBound(0, parts[0].toInt(), 255), qBound(0, parts[1].toInt(), 255), qBound(0, parts[2].toInt(), 255));
    QPixmap swatch(20, 14);
    swatch.fill(Qt::transparent);
    QPainter p(&swatch);
    p.setPen(theme::kOutline);
    p.setBrush(m_line->text().trimmed().isEmpty() ? QBrush(Qt::transparent) : QBrush(color));
    p.drawRect(0, 0, 19, 13);
    p.end();
    m_button->setIcon(QIcon(swatch));
}

void FieldEdit::pickColor()
{
    const auto parts = split(m_line->text(), true);
    const auto old = parts.size() < 3 ? QColor(Qt::white) : QColor(parts[0].toInt(), parts[1].toInt(), parts[2].toInt());
    const auto next = QColorDialog::getColor(old, this, tr("选择颜色"));
    if (!next.isValid()) return;
    m_line->setText(QString("%1,%2,%3").arg(next.red()).arg(next.green()).arg(next.blue()));
    commit();
}
}
