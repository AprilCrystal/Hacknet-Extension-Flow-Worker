#include "EntryDialog.h"
#include "Theme.h"
#include <QComboBox>
#include <QCompleter>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSplitter>
#include <QTimer>
#include <QVBoxLayout>
#include <QXmlStreamReader>

namespace hefw {
namespace {
QString escaped(QString text, bool attribute)
{
    text = text.toHtmlEscaped();
    if (attribute) text.replace('\n', "&#10;").replace('\t', "&#9;");
    return text;
}

QString kindName(const QString &kind)
{
    static const QMap<QString, const char *> names{
        {"computer", QT_TRANSLATE_NOOP("EntryDialog", "计算机 ID")}, {"faction", QT_TRANSLATE_NOOP("EntryDialog", "阵营 ID")},
        {"mission", QT_TRANSLATE_NOOP("EntryDialog", "任务文件")}, {"actions", QT_TRANSLATE_NOOP("EntryDialog", "条件动作文件")},
        {"script", QT_TRANSLATE_NOOP("EntryDialog", "脚本文件")}, {"theme", QT_TRANSLATE_NOOP("EntryDialog", "主题名或文件")},
        {"factionFile", QT_TRANSLATE_NOOP("EntryDialog", "阵营文件")}, {"file", QT_TRANSLATE_NOOP("EntryDialog", "项目文件")},
        {"music", QT_TRANSLATE_NOOP("EntryDialog", "音乐文件")}, {"image", QT_TRANSLATE_NOOP("EntryDialog", "图片文件")},
        {"number", QT_TRANSLATE_NOOP("EntryDialog", "数字")}, {"function", QT_TRANSLATE_NOOP("EntryDialog", "任务函数")}};
    const auto *name = names.value(kind);
    return name ? QCoreApplication::translate("EntryDialog", name) : QString();
}
}

EntryDialog::EntryDialog(const GameIndex &index, ElementRef parent, const QString &table, QWidget *owner,
                         const QMap<QString, QString> &presets, ElementRef edit)
    : QDialog(owner), m_index(index), m_parent(parent), m_edit(edit), m_table(table), m_values(presets)
{
    setObjectName("entryDialog");
    setWindowTitle(tr("新建条目"));
    resize(820, 540);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 16, 16, 14);
    layout->setSpacing(10);
    auto *split = new QSplitter;
    split->setChildrenCollapsible(false);
    layout->addWidget(split, 1);
    auto *left = new QWidget, *right = new QWidget;
    auto *types = new QVBoxLayout(left), *details = new QVBoxLayout(right);
    types->setContentsMargins(0, 0, 8, 0);
    details->setContentsMargins(8, 0, 0, 0);
    m_search = new QLineEdit;
    m_search->setObjectName("entrySearch");
    m_search->setPlaceholderText(tr("筛选类型，或输入自定义标签"));
    m_search->setClearButtonEnabled(true);
    m_search->installEventFilter(this);
    m_list = new QListWidget;
    m_list->setObjectName("entryTypes");
    types->addWidget(m_search);
    types->addWidget(m_list, 1);
    m_help = new QLabel;
    m_help->setWordWrap(true);
    m_help->setTextFormat(Qt::PlainText);
    m_help->setProperty("role", "muted");
    m_area = new QScrollArea;
    m_area->setWidgetResizable(true);
    m_area->setFrameShape(QFrame::NoFrame);
    m_preview = new QPlainTextEdit;
    m_preview->setObjectName("entryPreview");
    m_preview->setReadOnly(true);
    m_preview->setFont(theme::mono(12));
    m_preview->setFixedHeight(92);
    m_preview->setAccessibleName(tr("将插入的 XML"));
    details->addWidget(m_help);
    details->addWidget(m_area, 1);
    details->addWidget(m_preview);
    split->addWidget(left);
    split->addWidget(right);
    split->setSizes({270, 550});
    auto *bottom = new QHBoxLayout;
    m_note = new QLabel;
    m_note->setObjectName("entryNote");
    m_note->setWordWrap(true);
    m_note->setProperty("role", "muted");
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Cancel)->setText(tr("取消"));
    m_insert = buttons->addButton(tr("插入"), QDialogButtonBox::AcceptRole);
    m_insert->setObjectName("entryInsert");
    m_insert->setProperty("primary", true);
    m_insert->setAutoDefault(true);
    m_insert->setDefault(true);
    bottom->addWidget(m_note, 1);
    bottom->addWidget(buttons);
    layout->addLayout(bottom);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_search, &QLineEdit::textChanged, this, &EntryDialog::filter);
    connect(m_list, &QListWidget::currentRowChanged, this, &EntryDialog::choose);
    if (const auto *e = EditService(m_index).element(m_edit)) {
        setWindowTitle(tr("编辑 %1").arg(e->tag));
        m_insert->setText(tr("确定"));
        left->hide();
        details->setContentsMargins(0, 0, 0, 0);
        resize(600, 480);
        // 按源码中的先后显示，便于和原文对照。
        QXmlStreamReader opening(m_index.files.value(edit.path).source.mid(e->begin, e->openEnd - e->begin));
        if (opening.readNextStartElement())
            for (const auto &a : opening.attributes()) m_present << a.qualifiedName().toString();
        m_values = e->attributes;
        m_choice = {e->tag, e->attributes.value("type")};
        choose();
        for (const auto &field : std::as_const(m_fields))
            if (field.input->isEnabled()) { field.input->setFocus(); break; }
        return;
    }
    filter();
    m_search->setFocus();
}

void EntryDialog::filter()
{
    const auto text = m_search->text().trimmed();
    const auto &tables = m_index.disk->definitions.tables;
    m_list->blockSignals(true);
    m_list->clear();
    auto add = [&](const QString &title, const Choice &choice, const QString &help) {
        auto *item = new QListWidgetItem(title, m_list);
        item->setData(Qt::UserRole, choice.tag);
        item->setData(Qt::UserRole + 1, choice.type);
        item->setToolTip(help);
        return item;
    };
    bool exact = false;
    for (const auto &d : tables.value(m_table)) {
        // 目标和管理员按 type 细分，直接列出各种类型。
        const auto kind = d.attributes.value("type");
        const auto variants = kind == "goalTypes" || kind == "admins" ? tables.value(kind) : QMap<QString, Definition>();
        exact |= d.tag == text;
        if (variants.isEmpty()) {
            if (d.tag.contains(text, Qt::CaseInsensitive) || d.description.contains(text, Qt::CaseInsensitive))
                add(d.tag, {d.tag, {}}, d.help());
        }
        for (const auto &v : variants)
            if (v.tag.contains(text, Qt::CaseInsensitive) || d.tag.contains(text, Qt::CaseInsensitive) || v.description.contains(text, Qt::CaseInsensitive))
                add(d.tag + "  ·  " + v.tag, {d.tag, v.tag}, v.help());
    }
    static const QRegularExpression name(R"(^[\p{L}_][\p{L}\p{N}_.-]*$)");
    if (!text.isEmpty() && !exact && name.match(text).hasMatch())
        add(tr("自定义标签 %1").arg(text), {text, {}}, tr("定义库中没有此标签，按原样插入"));
    m_list->blockSignals(false);
    m_list->setCurrentRow(m_list->count() ? 0 : -1);
    choose();
}

void EntryDialog::choose()
{
    const auto *item = m_list->currentItem();
    const bool editing = m_edit.id >= 0;
    if (!editing) m_choice = item ? Choice{item->data(Qt::UserRole).toString(), item->data(Qt::UserRole + 1).toString()} : Choice{};
    m_definition = m_index.disk->definitions.get(m_table, m_choice.tag, m_choice.type);
    m_fields.clear();
    m_body = nullptr;
    m_form = new QWidget;
    auto *form = new QFormLayout(m_form);
    form->setContentsMargins(0, 4, 8, 4);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    m_help->setText(m_definition.description);
    m_help->setVisible(!m_definition.description.isEmpty());
    if (item || editing) {
        // 模板写明了常用字段、初值和顺序，其余字段随后列出。
        QStringList order = m_present;
        QMap<QString, QString> initial;
        QXmlStreamReader start("<" + (m_definition.initial.isEmpty() ? m_choice.tag : m_definition.initial) + "/>");
        if (start.readNextStartElement())
            for (const auto &a : start.attributes()) {
                const auto name = a.name().toString();
                if (!order.contains(name)) order << name;
                if (!editing) initial[name] = a.value().toString();
            }
        QStringList filled = initial.keys();
        if (editing) {
            initial = m_values;
            filled.clear();
        } else {
            for (auto [name, value] : m_values.asKeyValueRange())
                if (m_definition.attributes.contains(name) || initial.contains(name)) initial[name] = value;
        }
        if (!m_choice.type.isEmpty()) initial["type"] = m_choice.type;
        for (const auto &name : m_definition.required) if (!order.contains(name)) order << name;
        for (const auto &name : m_definition.attributes.keys()) if (!order.contains(name)) order << name;
        auto input = [&](const QString &name, const QString &kind, const QString &value) {
            auto *box = new QComboBox;
            box->setEditable(true);
            box->setInsertPolicy(QComboBox::NoInsert);
            box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
            box->setMinimumContentsLength(16);
            box->setObjectName("entry_" + name);
            box->setAccessibleName(name);
            box->addItems(valueChoices(m_index, kind, value, m_choice.tag));
            box->completer()->setFilterMode(Qt::MatchContains);
            box->completer()->setCompletionMode(QCompleter::PopupCompletion);
            box->setCurrentText(value);
            box->lineEdit()->setPlaceholderText(kindName(kind));
            connect(box, &QComboBox::editTextChanged, this, [this, box, kind](const QString &text) {
                // 命令确定后，候选项换成该命令的参数。
                const auto command = kind == "function" ? text.section(':', 0, 0) + (text.contains(':') ? ":" : "") : QString();
                if (kind == "function" && box->property("command").toString() != command && (command.endsWith(':') || !box->property("command").isNull())) {
                    box->setProperty("command", command);
                    const QSignalBlocker quiet(box);
                    const int at = box->lineEdit()->cursorPosition();
                    auto choices = valueChoices(m_index, kind, text);
                    if (choices.isEmpty()) choices = valueChoices(m_index, kind, {});
                    box->clear();
                    box->addItems(choices);
                    box->setCurrentText(text);
                    box->lineEdit()->setCursorPosition(at);
                }
                update();
            });
            // 更换目标或管理员的类型后，字段随之改变，已填写的内容保留。
            if (m_edit.id >= 0 && (kind == "goalTypes" || kind == "admins"))
                connect(box, &QComboBox::activated, this, [this, box] {
                    const auto type = box->currentText();
                    m_values = attributes();
                    m_choice.type = type;
                    QTimer::singleShot(0, this, &EntryDialog::choose);
                });
            return box;
        };
        for (const auto &name : order) {
            const bool required = m_definition.required.contains(name) || filled.contains(name);
            const auto kind = m_definition.attributes.value(name);
            auto *box = input(name, kind, initial.value(name));
            form->addRow(required ? name + " *" : name, box);
            m_fields.append({name, kind, required, box});
        }
        const auto *old = EditService(m_index).element(m_edit);
        const auto &elements = m_index.files.value(m_edit.path).elements;
        const bool nested = old && m_edit.id + 1 < elements.size() && elements.at(m_edit.id + 1).parent == m_edit.id;
        if (m_definition.content.isEmpty() && !nested) {
            const auto text = old ? old->text : QString();
            if (m_definition.value.isEmpty() || m_definition.value == "body" || text.contains('\n')) {
                auto *box = new QPlainTextEdit;
                box->setPlainText(text);
                box->setObjectName("entry_body");
                box->setAccessibleName(tr("正文"));
                box->setTabChangesFocus(true);
                box->setFixedHeight(m_definition.value == "body" || !text.isEmpty() ? 116 : 62);
                connect(box, &QPlainTextEdit::textChanged, this, &EntryDialog::update);
                m_body = box;
            } else {
                m_body = input("body", m_definition.value, text);
            }
            form->addRow(tr("正文"), m_body);
        }
    }
    m_area->setWidget(m_form);
    update();
}

QString EntryDialog::body() const
{
    if (const auto *text = qobject_cast<QPlainTextEdit *>(m_body)) return text->toPlainText();
    const auto *box = qobject_cast<QComboBox *>(m_body);
    return box ? box->currentText() : QString();
}

QMap<QString, QString> EntryDialog::attributes() const
{
    QMap<QString, QString> result;
    for (const auto &field : m_fields) {
        const auto value = field.input->currentText();
        // 原来就写着的空属性保持原样，其余留空的字段不写入。
        const bool blank = m_present.contains(field.name) && m_values.contains(field.name) && m_values.value(field.name).isEmpty();
        if (!value.isEmpty() || field.required || blank) result.insert(field.name, value);
    }
    return result;
}

QString EntryDialog::build(const QString &separator) const
{
    if (m_choice.tag.isEmpty()) return {};
    QString out = "<" + m_choice.tag;
    for (const auto &field : m_fields) {
        const auto value = field.input->currentText();
        if (field.required || !value.isEmpty())
            out += " " + field.name + "=\"" + escaped(value, true) + "\"";
    }
    out += ">";
    if (!m_definition.content.isEmpty() && m_edit.id < 0)
        out += separator + "    " + QString(m_definition.content).replace(
            QRegularExpression("(</[^>]+>|/>)(?=<[^/])"), "\\1" + separator + "    ") + separator;
    else if (m_body)
        out += escaped(body(), false);
    return out + "</" + m_choice.tag + ">";
}

QString EntryDialog::xml() const { return build(QString(QChar(2))); }

int EntryDialog::before() const
{
    const auto &doc = m_index.files.value(m_parent.path);
    if (m_definition.order)
        for (const auto &e : doc.elements)
            if (e.parent == m_parent.id && m_index.disk->definitions.get(m_table, e.tag).order > m_definition.order)
                return e.ordinal;
    return -1;
}

void EntryDialog::update()
{
    m_preview->setPlainText(build("\n"));
    QStringList notes, missing;
    for (const auto &field : m_fields) {
        const auto value = field.input->currentText().trimmed();
        if (field.required && value.isEmpty()) missing << field.name;
        bool number;
        value.toDouble(&number);
        if (field.kind == "number" && !value.isEmpty() && !number) notes << tr("%1 应为数字").arg(field.name);
        static const QStringList references{"computer", "faction", "mission", "actions", "script", "factionFile", "file", "image"};
        if (!value.isEmpty() && value != "NONE" && references.contains(field.kind) && resolveValue(m_index, field.kind, value).isEmpty())
            notes << tr("%1 指向的对象不存在").arg(field.name);
    }
    // 预设的延迟在此类动作上不起作用时说明原因。
    if (m_edit.id < 0 && m_values.contains("Delay") && !m_choice.tag.isEmpty() && !m_definition.attributes.contains("Delay"))
        notes << tr("%1 不支持延迟，将立即执行").arg(m_choice.tag);
    if (!missing.isEmpty()) notes.prepend(tr("尚未填写 %1").arg(missing.join("、")));
    const auto &doc = m_index.files.value(m_parent.path);
    if (m_edit.id < 0 && m_definition.unique && std::any_of(doc.elements.cbegin(), doc.elements.cend(), [&](const auto &e) {
            return e.parent == m_parent.id && e.tag == m_choice.tag; }))
        notes.prepend(tr("%1 已存在，通常只应有一个").arg(m_choice.tag));
    m_note->setText(notes.join(tr("；")));
    m_insert->setEnabled(!m_choice.tag.isEmpty());
}
}
