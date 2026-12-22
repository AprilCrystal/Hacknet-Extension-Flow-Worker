#include "ProjectDialog.h"
#include "Theme.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QVBoxLayout>

namespace hefw {

ProjectDialog::ProjectDialog(const QString &folder, QWidget *owner) : QDialog(owner), m_folder(folder)
{
    setObjectName("projectDialog");
    setWindowTitle(tr("新建项目"));
    resize(940, 660);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(20, 16, 20, 14);
    layout->setSpacing(10);
    auto text = [](const QString &words, const char *role) {
        auto *label = new QLabel(words);
        label->setTextFormat(Qt::PlainText);
        label->setWordWrap(true);
        label->setProperty("role", role);
        return label;
    };
    layout->addWidget(text(QDir(folder).dirName(), "heading"));
    layout->addWidget(text(QDir::toNativeSeparators(folder), "muted"));
    auto *columns = new QHBoxLayout;
    columns->setSpacing(18);
    layout->addLayout(columns, 1);

    auto *form = new QWidget;
    auto *rows = new QVBoxLayout(form);
    rows->setContentsMargins(0, 0, 14, 0);
    rows->setSpacing(6);
    auto *area = new QScrollArea;
    area->setWidget(form);
    area->setWidgetResizable(true);
    area->setFrameShape(QFrame::NoFrame);
    area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    columns->addWidget(area, 3);

    QFormLayout *group = nullptr;
    auto section = [&](const QString &title, const QString &hint) {
        rows->addSpacing(group ? 14 : 2);
        auto *label = new QLabel(title);
        label->setFont(theme::font(13, QFont::DemiBold));
        rows->addWidget(label);
        if (!hint.isEmpty()) rows->addWidget(text(hint, "muted"));
        group = new QFormLayout;
        group->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        group->setVerticalSpacing(8);
        rows->addLayout(group);
    };
    auto line = [&](const QString &label, const char *id, const QString &value) {
        auto *edit = new QLineEdit(value);
        edit->setObjectName(id);
        edit->setAccessibleName(label);
        group->addRow(label, edit);
        connect(edit, &QLineEdit::textChanged, this, &ProjectDialog::refresh);
        return edit;
    };
    auto block = [&](const QString &label, const char *id, const QString &value, int height) {
        auto *edit = new QPlainTextEdit(value);
        edit->setObjectName(id);
        edit->setAccessibleName(label);
        edit->setTabChangesFocus(true);
        edit->setFixedHeight(height);
        group->addRow(label, edit);
        connect(edit, &QPlainTextEdit::textChanged, this, &ProjectDialog::refresh);
        return edit;
    };
    auto check = [&](const QString &label, const char *id, bool on) {
        auto *box = new QCheckBox(label);
        box->setObjectName(id);
        box->setChecked(on);
        group->addRow(box);
        connect(box, &QCheckBox::toggled, this, &ProjectDialog::refresh);
        return box;
    };
    const ProjectSetup initial;

    section(tr("基本信息"), {});
    m_name = line(tr("扩展名称"), "setupName", QDir(folder).dirName());
    m_description = block(tr("说明"), "setupDescription", {}, 62);
    m_language = new QComboBox;
    m_language->setObjectName("setupLanguage");
    // 名称使用各语言本身的写法，与游戏的语言菜单一致。
    for (const auto &[code, name] : {std::pair{"zh-cn", "简体中文"}, {"en-us", "English"}, {"ja-jp", "日本語"}, {"ko-kr", "한국어"},
                                     {"de-de", "Deutsch"}, {"fr-be", "Français"}, {"ru-ru", "Русский"}, {"es-ar", "Español"}})
        m_language->addItem(QString(name) + "   " + code, QString(code));
    m_language->setCurrentIndex(QLocale().language() == QLocale::Chinese ? 0 : 1);
    group->addRow(tr("语言"), m_language);
    connect(m_language, &QComboBox::currentIndexChanged, this, &ProjectDialog::refresh);
    m_theme = new QComboBox;
    m_theme->setObjectName("setupTheme");
    m_theme->addItem(tr("游戏默认"), QString());
    for (const auto *name : {"HacknetBlue", "HacknetTeal", "HacknetYellow", "HackerGreen", "HacknetWhite", "HacknetPurple", "HacknetMint", "TerminalOnlyBlack"})
        m_theme->addItem(name, QString(name));
    group->addRow(tr("起始主题"), m_theme);
    connect(m_theme, &QComboBox::currentIndexChanged, this, &ProjectDialog::refresh);
    m_saves = check(tr("允许存档"), "setupSaves", true);
    auto *vanilla = new QRadioButton(tr("Hacknet 原版"));
    m_pathfinder = new QRadioButton(tr("Pathfinder（扫描 Plugins 下的 DLL）"));
    auto *target = new QWidget;
    auto *targets = new QVBoxLayout(target);
    targets->setContentsMargins(0, 0, 0, 0);
    targets->setSpacing(4);
    targets->addWidget(vanilla);
    targets->addWidget(m_pathfinder);
    vanilla->setChecked(true);
    group->addRow(tr("目标环境"), target);
    connect(m_pathfinder, &QRadioButton::toggled, this, &ProjectDialog::refresh);

    section(tr("起始任务"), tr("进入游戏后收到的第一封邮件，目标和后续任务可以之后在流程图中添加。"));
    m_sender = line(tr("发件人"), "setupSender", initial.sender);
    m_subject = line(tr("邮件标题"), "setupSubject", initial.subject);
    m_body = block(tr("邮件正文"), "setupBody", initial.body, 82);

    section(tr("起始内容"), tr("不需要的可以取消，之后随时能添加。"));
    m_node = check(tr("创建第一个节点，开局时显示在地图上"), "setupNode", true);
    m_nodeId = line(tr("节点 ID"), "setupNodeId", "start01");
    m_nodeName = line(tr("节点名称"), "setupNodeName", "Start Server");
    m_actions = check(tr("创建起始动作，新开局时立即执行"), "setupActions", true);
    m_faction = check(tr("创建阵营"), "setupFaction", false);
    m_factionId = line(tr("阵营 ID"), "setupFactionId", "main");
    m_factionName = line(tr("阵营名称"), "setupFactionName", "Main");
    m_intro = check(tr("显示片头文字"), "setupIntro", false);
    m_introText = block(tr("片头文字"), "setupIntroText", {}, 72);
    rows->addStretch();

    auto *side = new QVBoxLayout;
    side->setSpacing(8);
    columns->addLayout(side, 2);
    side->addWidget(text("ExtensionInfo.xml", "muted"));
    m_preview = new QPlainTextEdit;
    m_preview->setObjectName("setupPreview");
    m_preview->setReadOnly(true);
    m_preview->setFont(theme::mono(12));
    m_preview->setLineWrapMode(QPlainTextEdit::NoWrap);
    m_preview->setAccessibleName(tr("将生成的 ExtensionInfo.xml"));
    side->addWidget(m_preview, 1);
    m_files = text({}, "muted");
    m_files->setObjectName("setupFiles");
    side->addWidget(m_files);

    auto *bottom = new QHBoxLayout;
    m_note = text({}, "muted");
    m_note->setObjectName("setupNote");
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    m_create = buttons->button(QDialogButtonBox::Ok);
    m_create->setText(tr("创建"));
    m_create->setObjectName("setupCreate");
    m_create->setProperty("primary", true);
    buttons->button(QDialogButtonBox::Cancel)->setText(tr("取消"));
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    bottom->addWidget(m_note, 1);
    bottom->addWidget(buttons);
    layout->addLayout(bottom);
    refresh();
    m_name->selectAll();
    m_name->setFocus();
}

ProjectSetup ProjectDialog::setup() const
{
    ProjectSetup s;
    s.name = m_name->text().trimmed();
    s.description = m_description->toPlainText();
    s.language = m_language->currentData().toString();
    s.theme = m_theme->currentData().toString();
    s.pathfinder = m_pathfinder->isChecked();
    s.saves = m_saves->isChecked();
    s.sender = m_sender->text();
    s.subject = m_subject->text();
    s.body = m_body->toPlainText();
    if (m_node->isChecked()) {
        s.nodeId = m_nodeId->text().trimmed();
        s.nodeName = m_nodeName->text();
    }
    if (m_faction->isChecked()) {
        s.factionId = m_factionId->text().trimmed();
        s.factionName = m_factionName->text();
    }
    s.actions = m_actions->isChecked();
    s.intro = m_intro->isChecked();
    s.introText = m_introText->toPlainText();
    return s;
}

void ProjectDialog::refresh()
{
    // 各字段按顺序创建，最后一个就绪后才开始更新。
    if (!m_create) return;
    for (auto *w : {m_nodeId, m_nodeName}) w->setEnabled(m_node->isChecked());
    for (auto *w : {m_factionId, m_factionName}) w->setEnabled(m_faction->isChecked());
    m_introText->setEnabled(m_intro->isChecked());
    const auto s = setup();
    const auto files = s.files();
    m_preview->setPlainText(QString::fromUtf8(files.value("ExtensionInfo.xml")));
    auto names = files.keys();
    names << QDir(m_folder).dirName() + ".hefw";
    m_files->setText(tr("将创建 %1 个文件：").arg(names.size()) + "\n" + names.join("\n"));
    auto problem = s.problem();
    if (m_node->isChecked() && s.nodeId.isEmpty()) problem = tr("请填写节点 ID，或取消创建节点。");
    else if (m_faction->isChecked() && s.factionId.isEmpty()) problem = tr("请填写阵营 ID，或取消创建阵营。");
    m_note->setText(problem);
    m_create->setEnabled(problem.isEmpty());
}
}
