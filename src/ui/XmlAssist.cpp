#include "XmlAssist.h"
#include <QRegularExpression>
#include "FileTabs.h"
#include "ScintillaEditor.h"
#include <QDialog>
#include <QDir>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QTextBrowser>
#include <QToolTip>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QXmlStreamReader>

namespace hefw {
namespace {
struct Browser : QDialog {
    QTreeWidget *list = new QTreeWidget;
    QLineEdit *search = new QLineEdit;
    Browser(QWidget *owner, QString title, QStringList columns) : QDialog(owner) {
        setAttribute(Qt::WA_DeleteOnClose);
        setWindowTitle(title);
        setStyleSheet(R"(
            QDialog { background: #1a1b1e; }
            QTreeWidget, QTextBrowser, QLineEdit { color: #d1d1d2; background: #232427; border: 1px solid #37383b; }
            QTreeWidget::item { height: 25px; }
            QTreeWidget::item:selected { background: #514333; color: white; }
            QHeaderView::section { color: #bcc0c6; background: #292a2d; border: none; padding: 5px; }
            QLineEdit { padding: 6px; }
            QLineEdit:focus { border: 1px solid #b58b51; }
            QTextBrowser { padding: 4px; }
        )");
        resize(780,480);
        auto *layout = new QVBoxLayout(this);
        layout->addWidget(search);
        search->setPlaceholderText("筛选名称、文件或字段…");
        search->setClearButtonEnabled(true);
        layout->addWidget(list);
        list->setHeaderLabels(columns);
        list->setRootIsDecorated(false);
        list->setUniformRowHeights(true);
        list->setColumnWidth(0,225);
        list->setColumnWidth(1,165);
        connect(search,&QLineEdit::textChanged,this,[this](QString word) {
            QTreeWidgetItem *first = nullptr;
            for (int i = 0; i < list->topLevelItemCount(); ++i) {
                auto *item = list->topLevelItem(i);
                const auto text = item->text(0)+" "+item->text(1)+" "+item->text(2)+" "+item->toolTip(0);
                item->setHidden(!text.contains(word.trimmed(),Qt::CaseInsensitive));
                if (!first && !item->isHidden()) first = item;
            }
            list->setCurrentItem(first);
        });
        connect(search,&QLineEdit::returnPressed,this,[this] {
            if (list->currentItem()) emit list->itemActivated(list->currentItem(),0);
        });
    }
};

QString unescape(QString text)
{
    if (!text.contains('&')) return text;
    QXmlStreamReader xml("<v>" + text + "</v>");
    xml.readNextStartElement();
    auto value = xml.readElementText();
    return xml.hasError() ? text : value;
}

XmlCursor cursor(ScintillaEditor *edit, int byte)
{
    return XmlCursor::read(QString::fromUtf8(edit->utf8()),edit->send(SCI_COUNTCODEUNITS,0,byte));
}
}

static const GameIndex &assistanceIndex(FileTabs *tabs)
{
    if (tabs->index().disk) return tabs->index();
    static const auto builtins = [] {
        auto disk = std::make_shared<ProjectSnapshot>();
        disk->definitions.load({},*disk);
        GameIndex index;
        index.disk = disk;
        return index;
    }();
    return builtins;
}

void XmlAssist::library(FileTabs *tabs, QString table, QString name)
{
    auto *dialog = new Browser(tabs,"XML 定义库",{"名称","所属范围","定义来源"});
    dialog->setObjectName("definitionLibrary");
    connect(tabs,&FileTabs::rootChanged,dialog,&QDialog::close);
    connect(tabs,&FileTabs::diskChanged,dialog,&QDialog::close);
    auto *info = new QTextBrowser;
    info->setMaximumHeight(156);
    dialog->layout()->addWidget(info);
    connect(dialog->list,&QTreeWidget::currentItemChanged,dialog,[info](QTreeWidgetItem *item) {
        info->setPlainText(item ? item->data(0,Qt::UserRole).toString() : QString());
    });
    const auto &disk = assistanceIndex(tabs).disk;
    QTreeWidgetItem *selected = nullptr;
    for (auto [scope,entries] : disk->definitions.tables.asKeyValueRange()) {
        for (const auto &d : entries) {
            auto *row = new QTreeWidgetItem(dialog->list,{d.tag,scope,d.source});
            row->setToolTip(0,d.help().toHtmlEscaped().replace("\n","<br>"));
            row->setData(0,Qt::UserRole,d.help());
            if (scope == table && d.tag.compare(name,Qt::CaseInsensitive)==0) selected = row;
        }
    }
    dialog->show();
    dialog->list->setCurrentItem(selected ? selected : dialog->list->topLevelItem(0));
    if (selected) dialog->list->scrollToItem(selected,QAbstractItemView::PositionAtCenter);
    dialog->search->setFocus();
}

XmlAssist::XmlAssist(ScintillaEditor *editor, FileTabs *owner)
    : QObject(editor), edit(editor), tabs(owner)
{
    edit->installEventFilter(this);
    edit->viewport()->installEventFilter(this);
    edit->send(SCI_AUTOCSETSEPARATOR,'\n');
    edit->send(SCI_AUTOCSETTYPESEPARATOR,0);
    edit->send(SCI_AUTOCSETIGNORECASE,1);
    edit->send(SCI_AUTOCSETORDER,SC_ORDER_PERFORMSORT);
    edit->send(SCI_AUTOCSETMAXHEIGHT,12);
    edit->send(SCI_AUTOCSETMAXWIDTH,68);
    edit->send(SCI_SETMOUSEDWELLTIME,500);
    connect(edit,&ScintillaEditBase::charAdded,this,[this](int ch) {
        if (ch == '<' || ch == '/' || ch == ' ' || ch == '"' || ch == '\'' || ch == ':' || ch == '>')
            complete();
    });
    connect(edit,&ScintillaEditBase::autoCompleteSelection,this,[this](auto,const QString &value){ insert(value); });
    connect(edit,&ScintillaEditBase::dwellStart,this,[this](int x,int y) {
        if (!edit->send(SCI_AUTOCACTIVE)) lookup(edit->send(SCI_POSITIONFROMPOINTCLOSE,x,y),false,true);
    });
    connect(edit,&ScintillaEditBase::dwellEnd,this,[](int,int){ QToolTip::hideText(); });
}

bool XmlAssist::eventFilter(QObject *object, QEvent *event)
{
    if (object == edit && (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress)) {
        auto *key = static_cast<QKeyEvent *>(event);
        bool suggest = key->key() == Qt::Key_Space && key->modifiers() == Qt::ControlModifier;
        if (suggest || key->key() == Qt::Key_F12) {
            event->accept();
            if (event->type() == QEvent::KeyPress) {
                if (suggest) complete();
                else lookup(edit->send(SCI_GETCURRENTPOS),key->modifiers().testFlag(Qt::ShiftModifier));
            }
            return true;
        }
    }
    if (object == edit->viewport() && event->type() == QEvent::MouseButtonPress) {
        auto *mouse = static_cast<QMouseEvent *>(event);
        if (mouse->button() == Qt::LeftButton && mouse->modifiers() == Qt::ControlModifier) {
            auto point = mouse->pos();
            lookup(edit->send(SCI_POSITIONFROMPOINTCLOSE,point.x(),point.y()),false);
            return true;
        }
    }
    return false;
}

void XmlAssist::menu(QMenu &menu, QPoint point)
{
    int pos = edit->send(SCI_POSITIONFROMPOINTCLOSE,point.x(),point.y());
    if (pos < 0) pos = edit->send(SCI_GETCURRENTPOS);
    menu.addAction("转到定义\tF12",this,[this,pos]{ lookup(pos,false); });
    menu.addAction("查找所有引用\tShift+F12",this,[this,pos]{ lookup(pos,true); });
    menu.addAction("触发补全\tCtrl+Space",this,[this]{ complete(); });
    menu.addSeparator();
}

void XmlAssist::complete()
{
    if (edit->send(SCI_GETREADONLY) || !edit->send(SCI_GETSELECTIONEMPTY)) return;
    const int pos = edit->send(SCI_GETCURRENTPOS);
    auto c = cursor(edit,pos);
    if (c.part == XmlCursor::Attribute && pos > 0) {
        const auto prev = edit->send(SCI_GETCHARAT,pos-1);
        if (prev == '"' || prev == '\'' || prev == '/') return;
    }
    auto choices = c.candidates(assistanceIndex(tabs));
    if (choices.isEmpty()) return;
    edit->sends(SCI_AUTOCSHOW,c.prefix.toUtf8().size(),choices.join('\n').toUtf8().constData());
}

void XmlAssist::insert(const QString &choice)
{
    edit->send(SCI_AUTOCCANCEL);
    const auto source = QString::fromUtf8(edit->utf8());
    auto c = XmlCursor::read(source,edit->send(SCI_COUNTCODEUNITS,0,edit->send(SCI_GETCURRENTPOS)));
    if (c.part == XmlCursor::None || !choice.startsWith(c.prefix,Qt::CaseInsensitive)) return;
    QString replacement = choice;
    int back = 0;
    if (c.part == XmlCursor::Attribute && !c.used.contains(c.key)) {
        replacement += "=\"\"";
        back = 1;
    } else if (c.part == XmlCursor::Closing && source.mid(c.end,1) != ">") replacement += ">";
    const int start = source.first(c.start).toUtf8().size();
    const auto bytes = replacement.toUtf8();
    if (edit->replaceRange(start,start + c.token.toUtf8().size(),bytes)) {
        const int caret = start + bytes.size() - back;
        edit->selectRange(caret,caret);
        if (back || choice.endsWith(':')) QTimer::singleShot(0,this,[this]{ complete(); });
    }
}

void XmlAssist::lookup(int position, bool references, bool hover)
{
    const auto &index = assistanceIndex(tabs);
    if (position < 0 || !index.disk) return;
    const auto &defs = index.disk->definitions;
    const auto c = cursor(edit,position);
    if (c.part == XmlCursor::None) return;
    auto d = defs.get(c.table,c.tag,c.type);
    auto kind = c.kind(defs);
    auto value = unescape(c.token);
    bool onValue = c.part == XmlCursor::Value || c.part == XmlCursor::Body;
    const auto path = QDir(tabs->projectRoot()).relativeFilePath(edit->property("filePath").toString());
    const auto &doc = index.files.value(path);
    const GameElement *current = nullptr;
    if (edit->property("indexed").toBool())
        for (const auto &e : doc.elements) if (e.begin == c.opening) { current = &e; break; }
    QString target;
    if (onValue) {
        target = resolveValue(index,kind,value);
        if (current) {
            if (target.isEmpty()) target = current->links.value(c.key);
            if (target.isEmpty() && (current->reference == value || kind == "function"))
                target = current->target;
        }
    }
    if (!doc.elements.isEmpty() && ((c.key == "id" && c.table == "root") || (references && c.table == "root" && c.key.isEmpty())))
        target = path;
    QString table = c.table, name = c.tag;
    if (onValue && kind == "protocol") {
        table = "Computer.PFPorts";
        name = value;
        d = defs.get(table,name);
    }
    if (onValue && (kind == "goalTypes" || kind == "admins" || kind == "executable" || kind == "function")) {
        table = kind == "function" ? "functions" : kind;
        name = value.section(':',0,0);
        auto detail = defs.get(table,name);
        if (!detail.tag.isEmpty()) d = detail;
    }
    auto hint = [&](QString message) {
        const auto pt = QPoint(edit->send(SCI_POINTXFROMPOSITION,0,position),edit->send(SCI_POINTYFROMPOSITION,0,position)+22);
        QToolTip::showText(edit->viewport()->mapToGlobal(pt),message.toHtmlEscaped().replace("\n","<br>"),edit);
    };
    if (hover) {
        QStringList lines;
        if (!target.isEmpty()) lines << "→ " + target;
        if (!c.key.isEmpty() && !kind.isEmpty()) lines << c.key + " · " + kind;
        if (!d.tag.isEmpty()) lines << d.help();
        if (!lines.isEmpty()) hint(lines.join('\n'));
        return;
    }
    if (!references) {
        if (!target.isEmpty()) {
            if (!index.files.value(target).elements.isEmpty()) tabs->locate({target,0});
            else tabs->openFile(QDir(tabs->projectRoot()).filePath(target));
        } else if (onValue && QStringList{"computer","faction","mission","actions","script","file","theme","music","image","factionFile"}.contains(kind))
            hint("项目中未找到唯一目标 · " + value);
        else if (!d.tag.isEmpty()) library(tabs,table,name);
        else hint("未找到定义 · " + c.tag);
        return;
    }

    auto *dialog = new Browser(tabs,"引用 · " + (target.isEmpty() ? name : target),{"文件","行 / 元素","源码"});
    dialog->setObjectName("xmlReferences");
    for (auto [file,resource] : index.files.asKeyValueRange()) {
        for (const auto &e : resource.elements) {
            bool match = false;
            if (!target.isEmpty()) match = e.target == target || e.links.values().contains(target);
            else if (e.tag == c.tag && Definitions::scope(resource,e) == c.table) {
                match = c.key.isEmpty() || e.attributes.contains(c.key);
                if (onValue && kind != "function")
                    match &= (c.key.isEmpty() ? e.text : e.attributes.value(c.key)).compare(value,Qt::CaseInsensitive)==0;
            }
            if (table == "Computer.PFPorts" && e.tag == "PFPorts") {
                for (const auto &token : e.text.split(QRegularExpression("[ ,]+"),Qt::SkipEmptyParts))
                    if (token.section(':',0,0) == name) match = true;
            } else if (table == "Computer.PFPorts" && Definitions::scope(resource,e) == table)
                match = e.tag == name;
            if (target.isEmpty() && table == "functions")
                match = (e.role == Role::Command || e.tag == "RunFunction") &&
                    (e.role == Role::Command ? e.text : e.attributes.value("FunctionName")).section(':',0,0) == name;
            if (!match) continue;
            auto *item = new QTreeWidgetItem(dialog->list,{file,QString::number(e.line)+"   "+e.tag,
                resource.source.mid(e.begin,qBound(0,e.end-e.begin,180)).simplified()});
            item->setData(0,Qt::UserRole,e.ordinal);
        }
    }
    if (!dialog->list->topLevelItemCount()) {
        dialog->deleteLater();
        hint("未找到引用");
        return;
    }
    const auto snapshot = index.disk;
    // Invalidate ordinal-based results as soon as the underlying source changes.
    connect(tabs,&FileTabs::sourcesChanged,dialog,&QDialog::close);
    connect(tabs,&FileTabs::rootChanged,dialog,&QDialog::close);
    connect(tabs,&FileTabs::diskChanged,dialog,&QDialog::close);
    connect(dialog->list,&QTreeWidget::itemActivated,dialog,[owner=tabs,dialog,snapshot](QTreeWidgetItem *item) {
        if (snapshot == owner->index().disk) owner->locate({item->text(0),item->data(0,Qt::UserRole).toInt()});
        dialog->close();
    });
    dialog->list->setCurrentItem(dialog->list->topLevelItem(0));
    dialog->show();
}
}
