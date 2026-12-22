#include "ProjectGuard.h"
#include "game/Text.h"
#include "Theme.h"
#include "FileTabs.h"
#include "ScintillaEditor.h"
#include <QCryptographicHash>
#include <QDialog>
#include <QTextBlock>
#include <QDateTime>
#include <QDirIterator>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonArray>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSaveFile>
#include <QScrollBar>
#include <QStackedWidget>
#include <QToolButton>
#include <QUuid>
#include <QtConcurrent/QtConcurrentRun>

namespace hefw {
namespace {
QString pathOf(QWidget *page) { return page->property("filePath").toString(); }
QByteArray hash(const QByteArray &bytes) { return QCryptographicHash::hash(bytes,QCryptographicHash::Sha256); }
constexpr qint64 limit = 16*1024*1024;
bool readText(const QString &path, QByteArray &bytes)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly) || f.size() > limit) return false;
    bytes = f.readAll();
    return f.error() == QFile::NoError;
}
QString decode(const QByteArray &bytes, bool *valid = nullptr)
{
    QStringDecoder decoder(QStringConverter::encodingForData(bytes).value_or(QStringConverter::Utf8),
                           QStringConverter::Flag::Stateless);
    QString text = decoder.decode(bytes);
    if (valid) *valid = !decoder.hasError() && !text.contains(QChar::Null);
    return text;
}
bool write(const QString &path, const QByteArray &bytes)
{
    QSaveFile out(path);
    return out.open(QIODevice::WriteOnly) && out.write(bytes) == bytes.size() && out.commit();
}
QString folder(const QString &root) { return QDir(root).filePath(".hefw/recovery"); }
}

ProjectGuard::ProjectGuard(FileTabs *owner) : QObject(owner), tabs(owner)
{
    session = QUuid::createUuid().toString(QUuid::WithoutBraces);
    bar = new QWidget(tabs);
    bar->setObjectName("fileNotice");
    bar->setAttribute(Qt::WA_StyledBackground);
    theme::style(bar, "#fileNotice { background:@noticeBack; border-bottom:1px solid @accent; } QLabel { color:@accentHover; }");
    auto *row = new QHBoxLayout(bar);
    row->setContentsMargins(12,6,8,6);
    notice = new QLabel;
    notice->setTextFormat(Qt::PlainText);
    notice->setMinimumWidth(0);
    action = new QPushButton(tr("查看"));
    action->setObjectName("reviewChanges");
    connect(action,&QPushButton::clicked,this,&ProjectGuard::review);
    row->addWidget(notice,1);
    row->addWidget(action);
    tabs->layout()->addWidget(bar);
    bar->hide();
    changes.setSingleShot(true);
    changes.setInterval(280);
    connect(&watch,&QFileSystemWatcher::fileChanged,this,[this]{changes.start();});
    connect(&watch,&QFileSystemWatcher::directoryChanged,this,[this]{changes.start();});
    connect(&changes,&QTimer::timeout,this,&ProjectGuard::request);
    connect(&periodic,&QTimer::timeout,this,&ProjectGuard::request);
    connect(&autosave,&QTimer::timeout,this,&ProjectGuard::checkpoint);
    connect(&scan,&QFutureWatcher<Snapshot>::finished,this,[this] {
        busy = false;
        const auto result = scan.result();
        if (result.generation == generation && !comparing) accept(result);
        if (again) { again = false; changes.start(); }
    });
}

QString ProjectGuard::relative(const QString &path) const
{
    if (tabs->m_root.isEmpty()) return {};
    auto rel = QDir(tabs->m_root).relativeFilePath(path);
    if (rel == ".." || rel.startsWith("../") || QDir::isAbsolutePath(rel) ||
        rel.startsWith(".hefw/recovery/",Qt::CaseInsensitive)) return {};
    return rel;
}

void ProjectGuard::reset()
{
    ++generation;
    changes.stop();
    periodic.stop();
    pending.clear();
    autosave.stop();
    if (!watch.files().isEmpty()) watch.removePaths(watch.files());
    if (!watch.directories().isEmpty()) watch.removePaths(watch.directories());
    known.clear();
    own.clear();
    recovery.clear();
    problem.clear();
    if (!tabs->m_root.isEmpty()) {
        QDir drafts(folder(tabs->m_root));
        for (const auto &name : drafts.entryList({"*.draft"},QDir::Files|QDir::NoSymLinks,QDir::Time))
            if (!name.startsWith(session)) recovery << drafts.filePath(name);
        periodic.start(8000);
        watch.addPath(tabs->m_root);
    }
    for (auto *page : tabs->m_files) {
        if (auto *text = qobject_cast<ScintillaEditor *>(page)) {
            if (!relative(pathOf(text)).isEmpty() && text->isModified()) pending.insert(text);
            if (QFileInfo::exists(pathOf(text))) watch.addPath(pathOf(text));
        }
    }
    if (!pending.isEmpty()) autosave.start(1800);
    refresh();
    request();
}

void ProjectGuard::opened(ScintillaEditor *text)
{
    const auto path = pathOf(text);
    if (QFileInfo::exists(path) && !watch.files().contains(path)) watch.addPath(path);
    if (!periodic.isActive()) periodic.start(8000);
    connect(text,&ScintillaEditor::dirtyChanged,this,[this,text] {
        if (!tabs->m_files.contains(text)) return;
        pending.insert(text);
        if (!autosave.isActive()) autosave.start(1800);
    });
}

void ProjectGuard::discard(ScintillaEditor *text)
{
    auto file = text->property("draft").toString();
    if (!file.isEmpty() && QFileInfo(file).fileName().startsWith(session)) {
        if (QFile::exists(file) && !QFile::remove(file)) problem = tr("无法清理旧恢复副本");
        text->setProperty("draft",QString());
    }
    pending.remove(text);
}

void ProjectGuard::closed(ScintillaEditor *text)
{
    discard(text);
    disconnect(text,nullptr,this,nullptr);
    if (watch.files().contains(pathOf(text))) watch.removePath(pathOf(text));
    refresh();
}

void ProjectGuard::saved(ScintillaEditor *text)
{
    own[pathOf(text)] = hash(text->original());
    text->setProperty("externalChange",false);
    discard(text);
    changes.start();
    refresh();
}

void ProjectGuard::clearDrafts()
{
    for (auto *page : tabs->m_files)
        if (auto *text = qobject_cast<ScintillaEditor *>(page)) discard(text);
}

void ProjectGuard::release(const QString &path)
{
    QStringList held;
    for (const auto &item : watch.files() + watch.directories())
        if (item == path || item.startsWith(path + "/")) held << item;
    if (!held.isEmpty()) watch.removePaths(held);
}

void ProjectGuard::request()
{
    if (busy) { again = true; return; }
    if (comparing) { changes.start(); return; }
    const auto root = tabs->m_root;
    QSet<QString> opened;
    for (auto *page : tabs->m_files)
        if (qobject_cast<ScintillaEditor *>(page)) opened.insert(pathOf(page));
    if (root.isEmpty() && opened.isEmpty()) return;
    busy = true;
    scan.setFuture(QtConcurrent::run([root,opened,epoch=generation] {
        Snapshot snap;
        snap.generation = epoch;
        if (root.isEmpty()) return snap;
        QStringList dirs{root};
        while (!dirs.isEmpty()) {
            QDir dir(dirs.takeLast());
            snap.directories.insert(dir.path());
            for (const auto &info : dir.entryInfoList(QDir::Dirs|QDir::Files|QDir::NoDotAndDotDot|QDir::NoSymLinks)) {
                const auto path = info.absoluteFilePath();
                if (info.isJunction() || info.fileName() == ".git") continue;
                if (info.isDir()) {
                    if (dir.dirName() == ".hefw" && info.fileName() != "definitions") continue;
                    dirs << path;
                    continue;
                }
                if (dir.dirName() == ".hefw" || info.fileName().endsWith(".hefw")) continue;
                const auto ext = info.suffix().toLower();
                if (opened.contains(path) || ext == "xml" || ext == "txt" || ext == "dll" || ext == "json") {
                    QByteArray data;
                    if (readText(path,data)) {
                        snap.files[path] = hash(data);
                        continue;
                    }
                }
                snap.files[path] = QByteArray::number(info.size()) + "/" + QByteArray::number(info.lastModified().toMSecsSinceEpoch());
            }
        }
        return snap;
    }));
}

void ProjectGuard::accept(const Snapshot &snapshot)
{
    const auto &now = snapshot.files;
    // An atomic save or Git checkout may have invalidated this scan while the worker ran.
    if (changes.isActive()) return;
    const auto dirs = watch.directories();
    const auto registered = watch.files();
    QSet<QString> files;
    bool changed = false;
    QMap<QByteArray,QStringList> added, gone;
    for (auto [path,stamp] : now.asKeyValueRange()) {
        if (stamp.size() == 32) files.insert(path);
        if (!known.contains(path)) added[stamp] << path;
        if (!known.isEmpty() && known.value(path) != stamp && own.value(path) != stamp) changed = true;
    }
    for (auto [path,stamp] : known.asKeyValueRange())
        if (!now.contains(path)) { gone[stamp] << path; changed = true; }
    for (auto *page : tabs->m_files) {
        auto *text = qobject_cast<ScintillaEditor *>(page);
        if (!text) continue;
        auto path = pathOf(text);
        const auto stamp = hash(text->original());
        if (!QFileInfo::exists(path) && !relative(path).isEmpty() && added.value(stamp).size() == 1
            && gone.value(stamp).size() == 1 && gone.value(stamp).first() == path) {
            const auto next = added.value(stamp).first();
            if (!tabs->findEditor(relative(next))) {
                text->setProperty("filePath",next);
                auto *tab = qobject_cast<QToolButton *>(text->property("tabButton").value<QObject *>());
                if (tab) tab->setToolTip(QDir::toNativeSeparators(next));
                path = next;
                if (text->isModified()) { pending.insert(text); autosave.start(1800); }
                if (tabs->m_stack->currentWidget() == text) emit tabs->activeFileChanged(path);
                tabs->arrange();
            }
        }
        if (QFileInfo::exists(path)) files.insert(path);
        if (now.value(path) != stamp || page->property("externalChange").toBool()) inspect(text);
    }
    QSet<QString> oldDirs(dirs.begin(),dirs.end()), oldFiles(registered.begin(),registered.end());
    auto remove = (oldDirs-snapshot.directories) + (oldFiles-files);
    auto add = (snapshot.directories-oldDirs) + (files-oldFiles);
    if (!remove.isEmpty()) watch.removePaths(remove.values());
    if (!add.isEmpty()) watch.addPaths(add.values());
    known = now;
    for (auto it = own.begin(); it != own.end();) {
        if (relative(it.key()).isEmpty() || it.value() == now.value(it.key()) || !QFileInfo::exists(it.key())) it = own.erase(it);
        else ++it;
    }
    refresh();
    if (changed) emit tabs->diskChanged();
}

void ProjectGuard::inspect(ScintillaEditor *text)
{
    const auto path = pathOf(text);
    QByteArray bytes;
    const bool readable = readText(path,bytes);
    bool conflict = !readable || bytes != text->original();
    if (readable && conflict && !text->isModified() && !tabs->m_linked.contains(text)) {
        if (text->reload(bytes)) {
            tabs->resetHistory(text);
            conflict = false;
        }
    }
    text->setProperty("externalChange",conflict);
    text->setProperty("missing",!QFileInfo::exists(path));
    if (!conflict && !text->isModified() && !text->property("draft").toString().isEmpty()) discard(text);
    if (conflict && !readable && !QFileInfo::exists(path) && text->property("draft").toString().isEmpty()) {
        pending.insert(text);
        if (!autosave.isActive()) autosave.start(1800);
    }
}

void ProjectGuard::refresh()
{
    int count = 0;
    QString detail;
    for (auto *page : tabs->m_files) {
        if (!page->property("externalChange").toBool()) continue;
        ++count;
        detail = QFileInfo(pathOf(page)).fileName() + (page->property("missing").toBool() ?
            tr(" 已从磁盘移除，内存内容仍保留") : tr(" 已在外部更改，未覆盖本地内容"));
        if (page == tabs->m_stack->currentWidget()) break;
    }
    if (!count && !recovery.isEmpty()) detail = tr("发现 %1 份未处理的自动保存副本").arg(recovery.size());
    notice->setText(detail.isEmpty() ? problem : detail);
    action->setVisible(count || !recovery.isEmpty());
    action->setText(count ? tr("比较与处理…") : tr("恢复…"));
    bar->setVisible(!notice->text().isEmpty());
    tabs->arrange();
}

void ProjectGuard::checkpoint()
{
    autosave.stop();
    auto todo = pending;
    pending.clear();
    for (auto *text : todo) {
        if (!text->isModified() && !text->property("missing").toBool()) { discard(text); continue; }
        const auto rel = relative(pathOf(text));
        if (rel.isEmpty()) continue;
        const auto dir = folder(tabs->m_root);
        if (!QDir().mkpath(dir) ||
            (!QFileInfo::exists(dir+"/.gitignore") && !write(dir+"/.gitignore","*\n"))) {
            problem = tr("无法创建恢复目录，请手动保存");
            pending.insert(text);
            continue;
        }
        auto target = text->property("draft").toString();
        if (target.isEmpty() || QFileInfo(target).absolutePath() != dir)
            target = dir+"/"+session+"-"+QUuid::createUuid().toString(QUuid::WithoutBraces)+".draft";
        auto bytes = QJsonDocument(QJsonObject{{"version",1},{"path",rel},
            {"base",QString::fromLatin1(text->original().toBase64())},
            {"local",QString::fromLatin1(text->utf8().toBase64())}}).toJson(QJsonDocument::Compact);
        if (write(target,bytes)) text->setProperty("draft",target);
        else { pending.insert(text); problem = tr("恢复副本写入失败，请手动保存"); }
    }
    if (!pending.isEmpty()) autosave.start(5000);
    else if (!todo.isEmpty() && problem.contains(tr("请手动保存"))) problem.clear();
    refresh();
}


// Three-way merge. Keep original line endings in all untouched spans. For
// insertions/deletions use a conservative change interval, never guess on overlap.
QString ProjectGuard::merge(QString base, QString local, QString disk)
{
    if (local == disk || base == disk) return local;
    if (base == local) return disk;
    auto a = base.split('\n'), b = local.split('\n'), c = disk.split('\n');
    auto conflict = [](QString x, QString y) {
        return "<<<<<<< " + tr("本地") + "\n" + x + "\n=======\n" + y + "\n>>>>>>> " + tr("磁盘");
    };
    if (a.size() == b.size() && a.size() == c.size()) {
        for (int i=0; i<a.size(); ++i) {
            if (b[i] == c[i] || a[i] == c[i]) a[i] = b[i];
            else if (a[i] == b[i]) a[i] = c[i];
            else a[i] = conflict(b[i],c[i]);
        }
        return a.join('\n');
    }
    struct ChangeRange { int start,end; QStringList lines; };
    auto range = [&](const QStringList &v) {
        int i=0, last=a.size(), stop=v.size();
        while (i<last && i<stop && a.at(i)==v.at(i)) ++i;
        while (last>i && stop>i && a.at(last-1)==v.at(stop-1)) { --last; --stop; }
        return ChangeRange{i,last,v.mid(i,stop-i)};
    };
    auto x = range(b), y = range(c);
    if (x.start > y.start) std::swap(x,y);
    if (x.end > y.start || x.start == y.start) return conflict(local,disk);
    return (a.mid(0,x.start)+x.lines+a.mid(x.end,y.start-x.end)+y.lines+a.mid(y.end)).join('\n');
}

void ProjectGuard::review()
{
    auto *current = tabs->m_stack->currentWidget();
    if (current && current->property("externalChange").toBool()) return resolve(qobject_cast<ScintillaEditor *>(current));
    for (auto *page : tabs->m_files)
        if (page->property("externalChange").toBool()) return resolve(qobject_cast<ScintillaEditor *>(page));
    if (!recovery.isEmpty()) return recover(recovery.first());
    QMessageBox::information(tabs,tr("外部更改与恢复"),tr("当前没有待处理的外部更改或上次会话的恢复副本。"));
}

void ProjectGuard::rebase(ScintillaEditor *text, const QByteArray &bytes, const QByteArray &result)
{
    if (!text->reload(bytes)) {
        problem = tr("磁盘文件不是支持的文本格式，已保留本地版本");
        return;
    }
    const bool linked = tabs->m_linked.contains(text);
    tabs->resetHistory(text);
    if (linked) tabs->m_linked.insert(text);
    if (text->utf8() != result) text->replaceRange(0,text->send(SCI_GETLENGTH),result);
    text->setProperty("missing",false);
    text->setProperty("externalChange",false);
    if (!text->isModified()) discard(text);
    else checkpoint();
    emit tabs->diskChanged();
}

bool ProjectGuard::preflight(ScintillaEditor *text)
{
    if (!relative(pathOf(text)).isEmpty()) inspect(text);
    if (!text->property("externalChange").toBool()) return true;
    resolve(text);
    return false;
}

void ProjectGuard::resolve(ScintillaEditor *text)
{
    if (!text || comparing) return;
    tabs->activate(text);
    const auto path = pathOf(text);
    QByteArray bytes;
    comparing = true;
    auto finish = [&] {
        comparing = false;
        changes.start();
        refresh();
    };
    if (!QFileInfo::exists(path)) {
        const auto result = QMessageBox::question(tabs,tr("文件已移除"),
            tr("是否按当前编辑内容重新创建此文件？\n")+path,QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel);
        if (result == QMessageBox::Yes) {
            QFile f(path);
            auto original = text->original();
            auto enc = QStringConverter::encodingForData(original).value_or(QStringConverter::Utf8);
            QStringEncoder encoder(enc,QStringConverter::Flag::Stateless);
            QByteArray data = encoder.encode(QString::fromUtf8(text->utf8()));
            if (QStringConverter::encodingForData(original)) {
                int n = enc==QStringConverter::Utf8 ? 3 : enc==QStringConverter::Utf16LE || enc==QStringConverter::Utf16BE ? 2 : 4;
                data.prepend(original.left(n));
            }
            if (!encoder.hasError() && f.open(QIODevice::WriteOnly|QIODevice::NewOnly) &&
                f.write(data) == data.size() && f.flush()) {
                f.close();
                rebase(text,data,text->utf8());
            } else QMessageBox::warning(tabs,tr("未能重建文件"),f.errorString());
        }
        finish();
        return;
    }
    bool valid = false;
    if (readText(path,bytes)) decode(bytes,&valid);
    if (!valid || !QFileInfo(path).isWritable()) {
        QMessageBox::warning(tabs,tr("无法合并"),tr("磁盘文件只读、过大或无法解码。本地内容仍保留，可复制至其他文件。"));
        finish();
        return;
    }
    const auto local = QString::fromUtf8(text->utf8()), disk = decode(bytes);
    const auto proposed = merge(decode(text->original()),local,disk);
    QDialog dialog(tabs);
    dialog.setObjectName("conflictDialog");
    dialog.setWindowTitle(tr("比较外部更改 — ")+QFileInfo(path).fileName());
    dialog.resize(960,650);
    auto *layout = new QVBoxLayout(&dialog);
    auto *columns = new QHBoxLayout;
    layout->addLayout(columns,1);
    auto pane = [](QBoxLayout *container,QString label,QString value,bool editable) {
        auto *box = new QVBoxLayout;
        box->addWidget(new QLabel(label));
        auto *view = new QPlainTextEdit;
        view->setReadOnly(!editable);
        view->setLineWrapMode(QPlainTextEdit::NoWrap);
        view->setPlainText(value);
        box->addWidget(view);
        container->addLayout(box,1);
        return view;
    };
    auto *left = pane(columns,tr("本地修改"),local,false);
    auto *right = pane(columns,tr("磁盘版本"),disk,false);
    auto mark = [](QPlainTextEdit *view,QPlainTextEdit *other,QColor color) {
        QList<QTextEdit::ExtraSelection> highlights;
        auto a = view->document()->begin(), b = other->document()->begin();
        while (a.isValid() && highlights.size() < 3000) {
            if (!b.isValid() || a.text() != b.text()) {
                QTextEdit::ExtraSelection s;
                s.cursor = QTextCursor(a);
                s.format.setBackground(color);
                s.format.setProperty(QTextFormat::FullWidthSelection,true);
                highlights << s;
            }
            a = a.next();
            if (b.isValid()) b = b.next();
        }
        view->setExtraSelections(highlights);
    };
    mark(left,right,theme::kRemoved);
    mark(right,left,theme::kAdded);
    for (auto *side : {left,right})
        connect(side->verticalScrollBar(),&QScrollBar::valueChanged,
                (side == left ? right : left)->verticalScrollBar(),&QScrollBar::setValue);
    auto *result = pane(layout,tr("合并结果可编辑。请清除冲突标记，应用后按 Ctrl+S 保存。"),proposed,true);
    result->setObjectName("mergeResult");
    const auto initial = result->toPlainText();
    auto *buttons = new QHBoxLayout;
    layout->addLayout(buttons);
    auto button = [&](QString label,QString name,int id) {
        auto *btn = new QPushButton(label);
        btn->setObjectName(name);
        btn->setAutoDefault(false);
        buttons->addWidget(btn);
        connect(btn,&QPushButton::clicked,&dialog,[&dialog,id]{dialog.done(id);});
        return btn;
    };
    button(tr("使用磁盘版，放弃本地修改"),"useDisk",1);
    button(tr("保留本地版"),"keepLocal",2);
    buttons->addStretch();
    button(tr("稍后处理"),"later",0);
    auto *apply = button(tr("应用合并"),"applyMerge",3);
    auto check = [&] {
        auto value = result->toPlainText();
        apply->setEnabled(!value.contains("<<<<<<< " + tr("本地")) && !value.contains(">>>>>>> " + tr("磁盘")) &&
                          !value.contains("\n=======\n"));
    };
    connect(result,&QPlainTextEdit::textChanged,&dialog,check);
    check();
    const int choice = dialog.exec();
    if (choice) {
        QByteArray latest;
        if (!readText(path,latest) || latest != bytes || !QFileInfo(path).isWritable()) {
            QMessageBox::warning(tabs,tr("磁盘版本已变化"),tr("比较期间文件再次变化，未应用本次选择。请重新比较。"));
        } else {
            auto merged = result->toPlainText();
            if (merged == initial) merged = proposed;
            else if (disk.contains("\r\n")) merged.replace("\n","\r\n");
            rebase(text,bytes,(choice == 1 ? disk : choice == 2 ? local : merged).toUtf8());
        }
    }
    finish();
}

void ProjectGuard::recover(const QString &file)
{
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly) || f.size() > 128*1024*1024) {
        recovery.removeAll(file);
        problem = tr("无法读取恢复副本，已保留原件");
        refresh();
        return;
    }
    auto data = QJsonDocument::fromJson(f.readAll()).object();
    f.close();
    auto rel = data["path"].toString();
    auto path = QDir(tabs->m_root).absoluteFilePath(rel);
    auto base = QByteArray::fromBase64(data["base"].toString().toLatin1());
    auto local = QByteArray::fromBase64(data["local"].toString().toLatin1());
    auto parent = QFileInfo(path).absoluteDir().canonicalPath();
    auto root = QDir(tabs->m_root).canonicalPath();
    bool valid = false;
    decode(base,&valid);
    if (data["version"].toInt()!=1 || !valid || !local.isValidUtf8() || local.contains('\0') ||
        !data["local"].isString() || !data["base"].isString() ||
        rel.isEmpty() || QDir::cleanPath(rel)!=rel || rel.contains(':') || rel.contains('\\') ||
        rel.startsWith("../") || rel.startsWith(".git/") || QDir::isAbsolutePath(rel) ||
        root.isEmpty() || (parent!=root && !parent.startsWith(root+"/")) || QFileInfo(path).isSymLink()) {
        recovery.removeAll(file);
        problem = tr("恢复副本格式或路径无效，已保留原件");
        refresh();
        return;
    }
    const auto choice = QMessageBox::question(tabs,tr("恢复未保存的编辑"),
        tr("将自动保存副本恢复到编辑器？不会直接覆盖磁盘文件。\n")+rel+"\n"+f.fileName(),
        QMessageBox::Yes|QMessageBox::Discard|QMessageBox::Cancel,QMessageBox::Cancel);
    if (choice == QMessageBox::Cancel) return;
    if (choice == QMessageBox::Yes) {
        auto *text = tabs->findEditor(rel);
        if (!text && QFileInfo::exists(path)) {
            tabs->openFile(path);
            text = tabs->findEditor(rel);
        }
        if (!text && !QFileInfo::exists(path)) {
            tabs->openRecovered(path,base);
            text = tabs->findEditor(rel);
        }
        if (!text || text->isModified() || text->send(SCI_GETREADONLY)) {
            QMessageBox::warning(tabs,tr("恢复已暂停"),tr("文件不可编辑或已有未保存修改，恢复副本已保留。"));
            return;
        }
        tabs->activate(text);
        const auto disk = text->original();
        if (!text->reload(base)) return;
        tabs->resetHistory(text);
        if (text->utf8() != local && !text->replaceRange(0,text->send(SCI_GETLENGTH),local)) {
            text->reload(disk);
            return;
        }
        inspect(text);
        checkpoint();
        if (pending.contains(text)) return;
    }
    recovery.removeAll(file);
    if (!QFile::remove(file)) problem = tr("旧恢复副本未能清理");
    refresh();
}
}
