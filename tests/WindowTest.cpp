#include "ui/MainWindow.h"
#include "preview/PreviewPanel.h"
#include <QComboBox>
#include <QTextBrowser>
#include <QLineEdit>
#include "ui/ScintillaEditor.h"
#include <QStandardItemModel>
#include "ui/FileTabs.h"
#include "ui/GamePanel.h"
#include "ui/ProjectGuard.h"
#include <QPushButton>
#include <QLabel>
#include <QUuid>
#include <QSaveFile>
#include "ui/CallsPanel.h"
#include <QTableWidget>
#include <QSplitter>
#include "canvas/MapView.h"
#include <QGraphicsItem>
#include <QPlainTextEdit>
#include <QToolButton>
#include <QMenu>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSlider>
#include <QMimeData>
#include <QMessageBox>
#include <QTimer>
#include <QStackedWidget>
#include "project/Project.h"
#include "publishing/Publisher.h"
#include <QFileDialog>
#include <QElapsedTimer>
#include <QFileSystemModel>
#include <QTreeView>
#include <QTreeWidget>
#include <QDialog>
#include <QXmlStreamReader>

#include <QAction>
#include <QDockWidget>
#include <QGraphicsView>
#include <QTabWidget>
#include <QTabBar>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>
#include <QSignalSpy>

class WindowTest : public QObject
{
    Q_OBJECT

private slots:
    void publishExtension()
    {
        using namespace hefw;
        QTemporaryDir project, output;
        QVERIFY(project.isValid() && output.isValid());
        auto p = Project::create(project.path());
        QVERIFY(p.error.isEmpty());
        auto put = [&](QString name, QByteArray data) {
            QFile f(project.filePath(name));
            QVERIFY(QDir().mkpath(QFileInfo(f).absolutePath()));
            QVERIFY(f.open(QIODevice::WriteOnly));
            QCOMPARE(f.write(data),data.size());
        };
        const QByteArray entry = "\xEF\xBB\xBF<HacknetExtension>\r\n<Name>Test</Name>"
            "<StartingMission>missions/start.xml</StartingMission><StartingActions>NONE</StartingActions>"
            "<!-- preserve -->\r\n</HacknetExtension>";
        put("ExtensionInfo.xml",entry);
        put("Nodes/sub/host.xml","<Computer id='host'/>");
        put("Nodes/Hidden.XML","<Computer id='other'/>");
        put("Missions/unlinked.xml","<mission><nextMission>NONE</nextMission></mission>");
        put("插件/资源.foo",QByteArray("a\0b",3));
        put(".hefw/recovery/test.xml","draft");
        put(".git/config","private");
        put("Nodes/a.xml.bak","backup");
        put("dir/save.autosave","draft");
        QVERIFY(!Publication::prepare(project.path(),project.path(),false).error.isEmpty());
        QVERIFY(!Publication::prepare(project.path(),project.filePath("Nodes"),false).error.isEmpty());
        std::atomic_bool stop{true};
        QVERIFY(!Publication::prepare(project.path(),output.path(),false,&stop).error.isEmpty());
        QVERIFY(QDir(output.path()).isEmpty(QDir::AllEntries|QDir::NoDotAndDotDot|QDir::Hidden));
        auto copy = Publication::prepare(project.path(),output.path(),false);
        QVERIFY2(copy.error.isEmpty(),qPrintable(copy.error));
        QVERIFY(!QFileInfo::exists(copy.destination));
        QVERIFY(copy.warnings.join('\n').contains("Hidden.XML"));
        QVERIFY(copy.errors.isEmpty());
        QCOMPARE(copy.files.size(),6);
        QVERIFY(copy.commit().isEmpty());
        QDir dest(copy.destination);
        QVERIFY(dest.exists("Missions/unlinked.xml"));
        QVERIFY(!dest.exists(".hefw") && !dest.exists(".git") && !dest.exists(QFileInfo(p.file).fileName()));
        for (const auto &path : copy.files) {
            QFile a(project.filePath(path)),b(dest.filePath(path));
            QVERIFY(a.open(QIODevice::ReadOnly) && b.open(QIODevice::ReadOnly));
            QCOMPARE(a.readAll(),b.readAll());
        }
        auto index = VanillaAdapter::scan(dest.path(),{});
        QCOMPARE(index.computers.value("host"),"Nodes/sub/host.xml");
        QCOMPARE(index.files.value("ExtensionInfo.xml").elements.at(2).target,"Missions/Start.xml");
        QVERIFY(index.files.value("ExtensionInfo.xml").elements.at(3).reference.isEmpty());
        QVERIFY(!Publication::prepare(project.path(),output.path(),false).error.isEmpty());
        QTemporaryDir other;
        put("ExtensionInfo.xml","<HacknetExtension><StartingMission>Missing.xml</StartingMission></HacknetExtension>");
        put("Missions/unlinked.xml","<mission>");
        auto broken = Publication::prepare(project.path(),other.path(),false);
        QVERIFY(!broken.errors.isEmpty());
        QVERIFY(broken.warnings.join('\n').contains("Missing.xml"));
        QVERIFY(!broken.commit().isEmpty());
        QVERIFY(!QFileInfo::exists(broken.destination));
        put("ExtensionInfo.xml","<HacknetExtension>");
        QVERIFY(!Publication::prepare(project.path(),other.path(),false).error.isEmpty());
    }

    void vanillaCompatibility()
    {
        using namespace hefw;
        QTemporaryDir src, out;
        QVERIFY(Project::create(src.path()).error.isEmpty());
        auto put = [&](QString path,QByteArray bytes) {
            QFile f(src.filePath(path));
            QVERIFY(QDir().mkpath(QFileInfo(f).absolutePath()));
            QVERIFY(f.open(QIODevice::WriteOnly));
            QCOMPARE(f.write(bytes),bytes.size());
        };
        put("ExtensionInfo.xml","<HacknetExtension><Name>Demo</Name><StartingMission>NONE</StartingMission>"
            "<IntroStartupSong>Music/demo</IntroStartupSong><WorkshopPreviewImagePath>Logo.png</WorkshopPreviewImagePath>"
            "<StartingActions>Boot.xml</StartingActions></HacknetExtension>");
        put("Music/demo.ogg","music");
        put("Logo.png",QByteArray(1000000,'x'));
        put("People/Sub/Person.xml","<Person/>");
        put("Boot.xml","<ConditionalActions><Instantly><AddIRCMessage TargetComp='irc' Author='A' Delay='-15'>log</AddIRCMessage>"
            "</Instantly></ConditionalActions>");
        put("Nodes/irc.xml","<Computer id='irc'><IRCDaemon/></Computer>");
        put("Missions/Start.xml","<mission><goals><goal type='GetString' target='irc'/><goal type='hasflag' target='flag'/></goals></mission>");
        const auto index = VanillaAdapter::scan(src.path(),{});
        QVERIFY(index.files.value("Missions/Start.xml").elements.at(2).links.isEmpty());
        auto copy = Publication::prepare(src.path(),out.path(),false);
        QVERIFY2(copy.error.isEmpty(),qPrintable(copy.error));
        QVERIFY2(copy.errors.isEmpty(),qPrintable(copy.errors.join('\n')));
        auto messages = copy.warnings.join('\n');
        QVERIFY(messages.contains("People/Sub/Person.xml") && messages.contains("VerifyExtensionInfo"));
        QVERIFY(messages.contains("WorkshopPreviewImagePath") && !messages.contains("IntroStartupSong"));
        QVERIFY(!messages.contains("target = flag"));
        auto pf = Publication::prepare(src.path(),out.path(),true);
        QVERIFY(!pf.warnings.join('\n').contains("VerifyExtensionInfo"));
        put("Nodes/irc.xml","<Computer id='new'><IRCDaemon/></Computer>");
        auto fresh = VanillaAdapter::scan(src.path(),{},index.disk,false,true);
        QVERIFY(fresh.computers.contains("new") && !fresh.computers.contains("irc"));
        QCOMPARE(fresh.disk->reused,index.disk->parsed.size()-1);
    }

    void publishDialog()
    {
        using namespace hefw;
        QTemporaryDir src, out;
        auto project = Project::create(src.path());
        QVERIFY(project.error.isEmpty());
        QSettings settings(out.filePath("workspace.ini"),QSettings::IniFormat);
        settings.setValue("publishParent",out.path());
        MainWindow window(settings);
        auto *action = window.findChild<QAction *>("publishExtension");
        QVERIFY(action && !action->isEnabled());
        window.show();
        window.openProject(project.file);
        QVERIFY(action->isEnabled());
        bool reviewed = false;
        QTimer timer;
        const bool old = QApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
        QApplication::setAttribute(Qt::AA_DontUseNativeDialogs,true);
        connect(&timer,&QTimer::timeout,&window,[&] {
            auto *modal = QApplication::activeModalWidget();
            if (auto *picker = qobject_cast<QFileDialog *>(modal)) {
                picker->setDirectory(out.path());
                static_cast<QDialog *>(picker)->accept();
            } else if (auto *message = qobject_cast<QMessageBox *>(modal)) {
                message->accept();
            } else if (modal && modal->windowTitle() == tr("发布检查")) {
                reviewed = true;
                if (qEnvironmentVariableIsSet("HEFW_SCREENSHOT")) modal->grab().save("M9-publish.png");
                qobject_cast<QDialog *>(modal)->accept();
            }
        });
        timer.start(80);
        action->trigger();
        timer.stop();
        QApplication::setAttribute(Qt::AA_DontUseNativeDialogs,old);
        QVERIFY(reviewed);
        QVERIFY(QFileInfo::exists(out.filePath(QDir(src.path()).dirName()+"/ExtensionInfo.xml")));
    }

    void publishPathfinder()
    {
        using namespace hefw;
        QTemporaryDir src, out;
        QVERIFY(Project::create(src.path(),true).error.isEmpty());
        const auto dll = src.filePath("Plugins/mod.dll");
        QVERIFY(QFile::copy(QCoreApplication::applicationDirPath()+"/PfFixture.dll",dll));
        QFile config(src.filePath("Plugins/Configs/unknown.cfg"));
        QVERIFY(config.open(QIODevice::WriteOnly));
        config.write("custom");
        config.close();
        QFile boot(src.filePath("Boot.xml"));
        QVERIFY(boot.open(QIODevice::WriteOnly));
        boot.write("<ConditionalActions><WaitForSignal><SendSignal/></WaitForSignal></ConditionalActions>");
        boot.close();
        auto staged = Publication::prepare(src.path(),out.path(),true);
        QVERIFY2(staged.error.isEmpty(),qPrintable(staged.error));
        QCOMPARE(staged.plugins,1);
        QCOMPARE(staged.registrations,15);
        QVERIFY(staged.files.contains("Plugins/Configs/unknown.cfg"));
        QVERIFY(staged.commit().isEmpty());
        auto first = VanillaAdapter::scan(staged.destination,{},{},true);
        auto warm = VanillaAdapter::scan(staged.destination,{},first.disk,true,true);
        QCOMPARE(warm.disk->mods.reused,1);
        QCOMPARE(warm.disk->reused,first.disk->parsed.size());
        QVERIFY(!warm.files.value("Boot.xml").elements.last().plugin.isEmpty());
        QFile plugin(QDir(staged.destination).filePath("Plugins/mod.dll"));
        auto size = plugin.size();
        QVERIFY(plugin.open(QIODevice::WriteOnly));
        QCOMPARE(plugin.write(QByteArray(size,'x')),size);
        plugin.close();
        auto changed = VanillaAdapter::scan(staged.destination,{},warm.disk,true,true);
        QCOMPARE(changed.disk->mods.reused,0);
        QCOMPARE(changed.disk->reused,0);
        QVERIFY(changed.files.value("Boot.xml").elements.last().plugin.isEmpty());
    }

    void releaseSamples()
    {
        using namespace hefw;
        for (bool pf : {false,true}) {
            auto root = qEnvironmentVariable(pf ? "HEFW_RELEASE_PF" : "HEFW_RELEASE_VANILLA");
            if (root.isEmpty()) continue;
            QTemporaryDir output;
            auto staged = Publication::prepare(root,output.path(),pf);
            QVERIFY2(staged.error.isEmpty(),qPrintable(staged.error));
            QVERIFY(staged.commit(true).isEmpty());
            QElapsedTimer timer;
            timer.start();
            auto first = VanillaAdapter::scan(staged.destination,{},{},pf);
            auto cold = timer.restart();
            auto warm = VanillaAdapter::scan(staged.destination,{},first.disk,pf,true);
            auto elapsed = timer.elapsed();
            qInfo() << "M9 sample" << pf << staged.files.size() << staged.bytes << "issues"
                    << staged.errors.size() << staged.warnings.size() << "cold/warm ms" << cold << elapsed
                    << "reused docs/dll" << warm.disk->reused << warm.disk->mods.reused;
            if (qEnvironmentVariableIsSet("HEFW_SCREENSHOT")) {
                qInfo().noquote() << staged.errors.join("\n");
                qInfo().noquote() << staged.warnings.join("\n");
            }
            if (!pf) QVERIFY2(staged.errors.isEmpty(),qPrintable(staged.errors.join('\n')));
            QCOMPARE(first.callers,warm.callers);
            QCOMPARE(first.reports.size(),warm.reports.size());
            QCOMPARE(first.files.keys(),warm.files.keys());
            QVERIFY(warm.disk->reused > 0);
            if (pf) QVERIFY(warm.disk->mods.reused > 0 && staged.registrations > 0);
            else {
                QVERIFY(first.files.contains("Missions/Intro/IntroMission1.xml"));
                QVERIFY(first.files.contains("Actions/StartingActions.xml"));
                QVERIFY(FlowLayout::build(first).sections.size() > 1);
            }
        }
    }

    void editTransactions()
    {
        using namespace hefw;
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        auto project = Project::create(temp.path());
        QVERIFY(project.error.isEmpty());
        const QByteArray a = "<ConditionalActions>\r\n  <Instantly>\r\n    <!-- 注释😀 -->\r\n"
            "    <RunFunction FunctionName='old' Delay='3.00'/><SaveGame/>\r\n"
            "  </Instantly>\r\n</ConditionalActions>";
        const QByteArray b = "<ConditionalActions><Instantly/></ConditionalActions>";
        auto write = [&](QString name, QByteArray data) {
            QFile f(temp.filePath(name));
            QVERIFY(f.open(QIODevice::WriteOnly));
            QCOMPARE(f.write(data), data.size());
        };
        write("A.xml", a);
        write("B.xml", b);
        QSettings settings(temp.filePath("workspace.ini"), QSettings::IniFormat);
        hefw::MainWindow window(settings);
        window.show();
        window.openProject(project.file);
        auto *tabs = window.findChild<FileTabs *>();
        auto *calls = window.findChild<CallsPanel *>();
        QVERIFY(calls && tabs);
        EditService service(tabs->index());
        const ElementRef row{"A.xml", 2}, other{"B.xml", 1};
        QTRY_VERIFY(service.element(row));
        QVERIFY(service.element(other));
        auto connectItem = [&](ElementRef item, QString title) {
            QMenu menu;
            calls->menuFor(&menu, item);
            for (auto *command : menu.actions())
                if (command->text() == title) {
                    command->trigger();
                    return;
                }
            QFAIL("Missing connection command");
        };
        connectItem({"ExtensionInfo.xml", 0}, "新建连接");
        connectItem({"A.xml", 0}, "确认连接");
        QTRY_VERIFY(tabs->index().callers.contains("A.xml", "ExtensionInfo.xml"));
        auto expected = a;
        expected.replace("'old'", "'it&apos;s &amp; 中文'");
        QCOMPARE(service.field(row, "FunctionName", "it's & 中文").replacements["A.xml"].toUtf8(), expected);
        QVERIFY(!service.connectTo(row, "Missions/Start.xml").error.isEmpty());
        QVERIFY(service.connectTo(row, "B.xml").replacements["A.xml"].contains("loadConditionalActions:B.xml"));
        auto reordered = service.transfer({{"A.xml", 3}}, {"A.xml", 1}, 2, false);
        QVERIFY(reordered.error.isEmpty());
        QVERIFY(reordered.replacements["A.xml"].indexOf("<SaveGame") < reordered.replacements["A.xml"].indexOf("<!--"));
        const auto originalUuid = service.element(row)->uuid;
        QVERIFY(!QUuid(originalUuid).isNull());
        const auto transfer = service.transfer({row}, other, -1, false);
        QVERIFY(transfer.error.isEmpty());
        QCOMPARE(transfer.replacements.size(), 2);
        QVERIFY(transfer.replacements["B.xml"].contains("<!-- 注释😀 -->"));
        QVERIFY(!transfer.replacements["A.xml"].contains("RunFunction"));
        QVERIFY(tabs->applyChange(transfer).isEmpty());
        QVERIFY(!tabs->applyChange(transfer).isEmpty());
        QTRY_COMPARE(service.document("B.xml")->elements.size(), 3);
        QCOMPARE(service.document("B.xml")->elements.last().uuid,originalUuid);
        tabs->undo();
        QCOMPARE(tabs->buffers()["a.xml"], a);
        QCOMPARE(tabs->buffers()["b.xml"], b);
        tabs->redo();
        QCOMPARE(tabs->buffers()["b.xml"], transfer.replacements["B.xml"].toUtf8());
        QVERIFY(tabs->saveAll());
        QFile saved(temp.filePath("B.xml"));
        QVERIFY(saved.open(QIODevice::ReadOnly));
        QCOMPARE(saved.readAll(), transfer.replacements["B.xml"].toUtf8());
        saved.close();
        tabs->undo();
        QTRY_COMPARE(service.document("B.xml")->elements.size(), 2);
        QCOMPARE(service.element(row)->uuid,originalUuid);
        calls->selectElement(row, true);
        auto *grid = calls->properties();
        const auto fields = grid->findItems("Delay", Qt::MatchExactly);
        QCOMPARE(fields.size(), 1);
        grid->item(fields.first()->row(), 1)->setText("4.25");
        QTRY_COMPARE(service.element(row)->delay, 4.25);
        QCOMPARE(service.element(row)->uuid,originalUuid);
        QVERIFY(tabs->buffers()["a.xml"].contains("Delay='4.25'"));
        tabs->setSplit(true);
        tabs->locate(row);
        QCoreApplication::processEvents();
        QVERIFY(window.findChild<QSplitter *>()->isVisible());
        auto *view = tabs->findChild<QStackedWidget *>()->currentWidget();
        auto *editor = qobject_cast<ScintillaEditor *>(view);
        QVERIFY(editor);
        QCOMPARE(editor->send(SCI_GETSELECTIONSTART), a.indexOf("<RunFunction"));
        if (qEnvironmentVariableIsSet("HEFW_SCREENSHOT"))
            QVERIFY(window.grab().save("edit.png"));
        calls->selectElement(row, true);
        QTest::keyClick(calls, Qt::Key_C, Qt::ControlModifier);
        calls->selectElement(other, true);
        QTest::keyClick(calls, Qt::Key_V, Qt::ControlModifier);
        QTRY_COMPARE(service.document("B.xml")->elements.size(), 3);
        QCOMPARE(service.document("B.xml")->elements.at(2).delay, 4.25);
        QVERIFY(service.document("B.xml")->elements.at(2).uuid != originalUuid);
        QVERIFY(tabs->buffers()["a.xml"].contains("RunFunction"));
        tabs->undo();
        QTRY_COMPARE(service.document("B.xml")->elements.size(), 2);
        calls->selectElement(row, true);
        QTest::keyClick(calls, Qt::Key_X, Qt::ControlModifier);
        calls->selectElement(other, true);
        QTest::keyClick(calls, Qt::Key_V, Qt::ControlModifier);
        QTRY_COMPARE(service.document("B.xml")->elements.size(), 3);
        QVERIFY(!tabs->buffers()["a.xml"].contains("RunFunction"));
        tabs->undo();
        QVERIFY(tabs->buffers()["a.xml"].contains("RunFunction"));
        QCOMPARE(tabs->buffers()["b.xml"], b);
    }

    void initTestCase() { QApplication::setStyle("Fusion"); }

    void projectIdentity()
    {
        using namespace hefw;
        QTemporaryDir temp;
        const auto project = Project::create(temp.path());
        QVERIFY(project.error.isEmpty());
        QFile file(temp.filePath("Actions.xml"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        const QByteArray source = "<ConditionalActions><Instantly><ShowNode Target='A'/><HideNode TargetComp='B'/></Instantly></ConditionalActions>";
        file.write(source);
        file.close();
        IdentityBook book;
        book.open(temp.path());
        auto index = VanillaAdapter::scan(temp.path(),{});
        book.reconcile(index);
        QVERIFY(book.publish({}).isEmpty());
        auto doc = index.files.value("Actions.xml");
        const auto id = doc.elements.at(2).uuid;
        QVERIFY(!QUuid(id).isNull() && !QUuid(doc.uuid).isNull());
        auto original = FlowLayout::resource(index,"Actions.xml",{}).sections.first();
        const auto view = original.nodes.last().viewId;
        QVERIFY(!QUuid(view).isNull());
        auto copy = EditService(index).transfer({{"Actions.xml",2}},{"Actions.xml",1},2,true);
        QVERIFY(copy.error.isEmpty());
        book.prepare(copy,index);
        auto next = VanillaAdapter::scan(temp.path(),{{"actions.xml",copy.replacements.value("Actions.xml").toUtf8()}},index.disk);
        book.reconcile(next);
        auto changed = next.files.value("Actions.xml");
        QVERIFY(changed.elements.at(2).uuid != id);
        QCOMPARE(changed.elements.at(3).uuid,id);
        QCOMPARE(FlowLayout::resource(next,"Actions.xml",{}).sections.first().nodes.last().viewId,view);
        book.reconcile(index);
        QCOMPARE(index.files.value("Actions.xml").elements.at(2).uuid,id);
        book.reconcile(next);
        QCOMPARE(next.files.value("Actions.xml").elements.at(2).uuid,changed.elements.at(2).uuid);
        const auto removal = EditService(index).transfer({{"Actions.xml",2}},{},-1,false);
        auto after = VanillaAdapter::scan(temp.path(),{{"actions.xml",removal.replacements.value("Actions.xml").toUtf8()}},index.disk);
        book.reconcile(after);
        book.reconcile(index);
        QCOMPARE(index.files.value("Actions.xml").elements.at(2).uuid,id);
        QVERIFY(file.rename(temp.filePath("Moved.xml")));
        IdentityBook reloaded;
        reloaded.open(temp.path());
        auto renamed = VanillaAdapter::scan(temp.path(),{});
        reloaded.reconcile(renamed);
        QCOMPARE(renamed.files.value("Moved.xml").uuid,doc.uuid);
        QCOMPARE(reloaded.renamed.value("Actions.xml"),"Moved.xml");
        QCOMPARE(renamed.files.value("Moved.xml").elements.at(2).uuid,id);
        QVERIFY(reloaded.publish({}).isEmpty());
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(),source);
    }

    void externalEditing()
    {
        using namespace hefw;
        QTemporaryDir dir;
        QVERIFY(Project::create(dir.path()).error.isEmpty());
        QString path = dir.filePath("项目.txt");
        auto write = [&](QByteArray data) {
            QSaveFile f(path);
            QVERIFY(f.open(QIODevice::WriteOnly));
            QCOMPARE(f.write(data),data.size());
            QVERIFY(f.commit());
        };
        auto read = [&] { QFile f(path); if (!f.open(QIODevice::ReadOnly)) return QByteArray(); return f.readAll(); };
        auto drafts = [&] { return QDir(dir.filePath(".hefw/recovery")).entryList({"*.draft"},QDir::Files); };
        auto click = [](QString name) {
            QTimer::singleShot(0,[name] {
                auto *dlg = QApplication::activeModalWidget();
                if (!dlg) return;
                if (auto *b = dlg->findChild<QPushButton *>(name)) b->click();
                else dlg->close();
            });
        };
        write("before");
        {
            FileTabs tabs(new MapView,{});
            tabs.setProjectRoot(dir.path());
            tabs.show();
            tabs.openFile(path);
            auto *text = tabs.findChild<ScintillaEditor *>();
            QVERIFY(text);
            QTest::qWait(450);
            write("one\r\ntwo\r\nthree");
            QTRY_COMPARE(text->utf8(),"one\r\ntwo\r\nthree");
            QVERIFY(!text->isModified());
            const auto next = dir.filePath("改名.txt");
            QVERIFY(QFile::rename(path,next));
            path = next;
            QTRY_COMPARE(text->property("filePath").toString(),path);
            QVERIFY(text->replaceRange(0,3,"local"));
            QTRY_COMPARE(drafts().size(),1);
            QCOMPARE(read(),"one\r\ntwo\r\nthree");
            write("one\r\ntwo\r\ndisk");
            QTRY_VERIFY(text->property("externalChange").toBool());
            QCOMPARE(text->utf8(),"local\r\ntwo\r\nthree");
            click("applyMerge");
            tabs.reviewChanges();
            QCOMPARE(text->utf8(),"local\r\ntwo\r\ndisk");
            QCOMPARE(read(),"one\r\ntwo\r\ndisk");
            QVERIFY(tabs.saveCurrent());
            QCOMPARE(read(),"local\r\ntwo\r\ndisk");
            QVERIFY(drafts().isEmpty());
            QVERIFY(text->replaceRange(0,5,"mine"));
            write("theirs");
            QTRY_VERIFY(text->property("externalChange").toBool());
            click("keepLocal");
            tabs.reviewChanges();
            QCOMPARE(read(),"theirs");
            QVERIFY(text->isModified());
            QVERIFY(tabs.saveCurrent());
            QCOMPARE(read(),"mine\r\ntwo\r\ndisk");
            QVERIFY(text->replaceRange(0,4,"mine2"));
            write("latest");
            QTRY_VERIFY(text->property("externalChange").toBool());
            click("useDisk");
            tabs.reviewChanges();
            QCOMPARE(text->utf8(),"latest");
            QVERIFY(!text->isModified());
            QVERIFY(text->replaceRange(0,6,"draft"));
            QTRY_COMPARE(drafts().size(),1);
            // Destroy without a clean close, as in an interrupted session.
        }
        FileTabs restored(new MapView,{});
        restored.setProjectRoot(dir.path());
        restored.show();
        auto yes = [] { QTimer::singleShot(0,[] {
            if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
                box->button(QMessageBox::Yes)->click();
        }); };
        yes();
        restored.reviewChanges();
        auto *edit = restored.findChild<ScintillaEditor *>();
        QVERIFY(edit);
        QCOMPARE(edit->utf8(),"draft");
        QCOMPARE(read(),"latest");
        QVERIFY(edit->isModified());
        QVERIFY(restored.saveCurrent());
        QVERIFY(drafts().isEmpty());
        QVERIFY(QFile::remove(path));
        QTRY_VERIFY(edit->property("missing").toBool());
        QCOMPARE(edit->utf8(),"draft");
        yes();
        restored.reviewChanges();
        QCOMPARE(read(),"draft");
        QVERIFY(!edit->property("externalChange").toBool());
        QVERIFY(ProjectGuard::merge("a","b","c").contains("<<<<<<<"));
        QCOMPARE(ProjectGuard::merge("a\nb","x\na\nb","a\nb\ny"),"x\na\nb\ny");
    }

    void flowLayout()
    {
        using namespace hefw;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        auto write = [&](QString file, QByteArray data) {
            QFile out(dir.filePath(file));
            QVERIFY(out.open(QIODevice::WriteOnly));
            QCOMPARE(out.write(data), data.size());
        };
        write("ExtensionInfo.xml", "<ExtensionInfo><Name>Signal</Name><StartingMission>NONE</StartingMission>"
              "<StartingActions>Boot.xml</StartingActions></ExtensionInfo>");
        write("Boot.xml", R"(<ConditionalActions><Instantly>
            <AddConditionalActions Filepath="Relay.xml" Delay="0.5"/>
            <AddConditionalActions Filepath="Relay.xml" Delay="0.5"/>
            </Instantly></ConditionalActions>)");
        write("Relay.xml", R"(<ConditionalActions><HasFlags Flags="test">
            <AddConditionalActions Filepath="Boot.xml" Delay="0.5"/>
            </HasFlags></ConditionalActions>)");
        auto flow = FlowLayout::build(VanillaAdapter::scan(dir.path(), {}));
        QCOMPARE(flow.sections.size(), 1);
        auto entry = flow.sections.first();
        QCOMPARE(entry.nodes.first().kind, FlowKind::Start);
        int repeats = 0, loops = 0, triggers = 0;
        double x = -1;
        for (const auto &node : entry.nodes) {
            if (node.kind == FlowKind::File && node.path == "Relay.xml")
                ++repeats;
            if (node.kind == FlowKind::Trigger && node.seconds == 1.0)
                ++triggers;
            if (node.seconds == 0.5) {
                if (x < 0)
                    x = node.box.x();
                QCOMPARE(node.box.x(), x);
            }
        }
        for (const auto &edge : entry.edges)
            loops += edge.loop;
        QCOMPARE(repeats, 2);
        QCOMPARE(loops, 2);
        QCOMPARE(triggers, 2);
        write("ExtensionInfo.xml", "<ExtensionInfo><Name>Signal</Name><StartingMission>Intro.xml</StartingMission>"
              "<StartingActions>NONE</StartingActions></ExtensionInfo>");
        write("Intro.xml", "<mission><goals/><nextMission>End.xml</nextMission>"
              "<branchMissions><branch>Side.xml</branch></branchMissions></mission>");
        write("End.xml", "<mission><goals/><nextMission>NONE</nextMission></mission>");
        write("Side.xml", "<mission><goals/><nextMission>Intro.xml</nextMission></mission>");
        flow = FlowLayout::build(VanillaAdapter::scan(dir.path(), {}));
        QCOMPARE(flow.sections.size(), 4);
        QCOMPARE(flow.routes.size(), 4);
        QCOMPARE(flow.sections.last().nodes.first().kind, FlowKind::Branch);
        QVERIFY(flow.routes.last().loop);
        QVERIFY(flow.routes.at(2).branch);
    }

    void canvasInteraction()
    {
        using namespace hefw;
        FlowLayout layout;
        for (int i = 0; i < 3; ++i) {
            FlowSection s;
            s.path = QString::number(i);
            s.owner = "0";
            s.offset = QPointF(260,140*i);
            s.height = 96;
            s.nodes.append({i ? FlowKind::Floating : FlowKind::Start,"Test",{},s.path,1,0,QRectF(0,0,208,84)});
            layout.sections.append(s);
        }
        MapView map;
        map.resize(980,640);
        map.show();
        map.setFlow(layout);
        map.zoom(100);
        auto *v = map.viewport();
        auto first = map.mapFromScene(360,180);
        auto second = map.mapFromScene(360,320);
        QTest::mouseClick(v,Qt::LeftButton,{},first);
        QTest::mouseClick(v,Qt::LeftButton,Qt::ControlModifier,second);
        QCOMPARE(map.scene()->selectedItems().size(),2);
        map.setFlow(layout);
        QCOMPARE(map.scene()->selectedItems().size(),2);
        QSignalSpy moves(&map,&MapView::axesMoved);
        QTest::mousePress(v,Qt::LeftButton,{},first);
        auto cursor = first + QPoint(40,20);
        QTest::mouseMove(v,cursor);
        auto wheel = [&](Qt::KeyboardModifiers modifiers) {
            QWheelEvent e(cursor,v->mapToGlobal(cursor),{},QPoint(0,120),Qt::LeftButton,modifiers,Qt::NoScrollPhase,false);
            QApplication::sendEvent(v,&e);
        };
        const auto anchor = map.mapToScene(cursor);
        wheel(Qt::ControlModifier);
        QCOMPARE(map.level(),110);
        QVERIFY(QLineF(map.mapToScene(cursor),anchor).length()<1.5);
        wheel(Qt::AltModifier);
        QVERIFY(map.mapToScene(cursor).x() < anchor.x()-100);
        QTest::mouseRelease(v,Qt::LeftButton,{},cursor);
        QCOMPARE(moves.count(),1);
        QCOMPARE(moves.first().first().toStringList().size(),2);
        QVERIFY(QLineF(moves.first().last().toPointF(),map.mapToScene(cursor)-QPointF(360,180)).length()<2);
        QTest::keyClick(&map,Qt::Key_F);
        for (auto *item : map.scene()->selectedItems())
            QVERIFY(map.viewport()->rect().contains(map.mapFromScene(item->sceneBoundingRect()).boundingRect()));
        QTest::keyClick(&map,Qt::Key_Escape);
        QVERIFY(map.scene()->selectedItems().isEmpty());
    }

    void phaseWorkspace()
    {
        using namespace hefw;
        QTemporaryDir dir;
        auto project = Project::create(dir.path());
        QVERIFY(project.error.isEmpty());
        auto write = [&](QString path, QByteArray data) {
            QFile file(dir.filePath(path));
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write(data), data.size());
        };
        write("ExtensionInfo.xml", "<ExtensionInfo><Name>Signal</Name><StartingMission>Intro.xml</StartingMission>"
              "<StartingActions>NONE</StartingActions></ExtensionInfo>");
        write("Intro.xml", "<mission><missionStart>loadConditionalActions:Boot.xml</missionStart>"
              "<nextMission>End.xml</nextMission><branchMissions><branch>Side.xml</branch></branchMissions></mission>");
        write("End.xml", "<mission><goals/><nextMission>NONE</nextMission></mission>");
        write("Side.xml", "<mission><goals/><nextMission>End.xml</nextMission></mission>");
        QByteArray xml = R"(<ConditionalActions><Instantly><AddAsset/><AddAsset/><AddAsset/><RunCommand/></Instantly>
            <Instantly><RunCommand/></Instantly><Instantly><AddConditionalActions Filepath="Relay.xml" Delay="2"/></Instantly>
            </ConditionalActions>)";
        write("Boot.xml", xml);
        write("Relay.xml", R"(<ConditionalActions><Instantly><SaveGame Delay="3"/></Instantly></ConditionalActions>)");
        auto index = VanillaAdapter::scan(dir.path(), {});
        QJsonObject layout{{"version", 1}, {"phases", QJsonObject{{"p", QJsonObject{
            {"name", "Signal"}, {"members", QJsonArray{"Intro.xml", "End.xml", "Side.xml"}}}}}}};
        auto flow = FlowLayout::build(index, layout);
        QCOMPARE(flow.sections.size(), 4);
        QVERIFY(flow.routes.last().merge && !flow.routes.last().loop);
        auto main = flow.sections.at(1);
        QVERIFY(main.upward && !flow.sections.last().upward);
        QVERIFY(main.nodes.at(main.nodes.size() - 2).box.y() < 0);
        QCOMPARE(main.nodes.at(main.nodes.size() - 2).seconds, 5.);
        auto checkDiagram = [](const FlowLayout &flow) {
            MapView map;
            map.resize(1320,650);
            map.setFlow(flow);
            QList<QRectF> boxes;
            QList<QPainterPath> paths;
            for (auto *item : map.scene()->items()) {
                if (item->flags().testFlag(QGraphicsItem::ItemIsSelectable))
                    boxes.append(item->sceneBoundingRect().adjusted(2,2,-2,-2));
                if (auto *edge = dynamic_cast<QGraphicsPathItem *>(item))
                    paths.append(QPainterPathStroker().createStroke(edge->path()));
            }
            QVERIFY(!paths.isEmpty());
            for (int i=0; i<boxes.size(); ++i) {
                for (int j=0; j<i; ++j)
                    QVERIFY(!boxes.at(i).intersects(boxes.at(j)));
                for (const auto &path : paths)
                    QVERIFY2(!path.intersects(boxes.at(i)), qPrintable(QDebug::toString(boxes.at(i)) + QDebug::toString(path.boundingRect())));
            }
        };
        checkDiagram(flow);
        auto resource = FlowLayout::resource(index,"Boot.xml",{});
        checkDiagram(resource);
        const auto &conditions = resource.sections.first().nodes;
        QCOMPARE(conditions.at(2).kind,FlowKind::Condition);
        QCOMPARE(conditions.at(7).kind,FlowKind::Condition);
        QCOMPARE(conditions.at(2).box.top(),conditions.at(7).box.top());
        QVERIFY(conditions.at(2).box.right()<conditions.at(7).box.left());
        if (qEnvironmentVariableIsSet("HEFW_SCREENSHOT")) {
            MapView view;
            view.resize(1460,510);
            view.show();
            view.setFlow(resource);
            view.fit();
            for (auto *item : view.scene()->items())
                if (item->data(2).toInt()==1) item->setSelected(true);
            QVERIFY(view.grab().save("M83-conditions.png"));
        }
        auto mount = main.nodes.at(main.nodes.size() - 3);
        QCOMPARE(mount.kind, FlowKind::Mounted);
        layout["groups"] = QJsonObject{{mount.key, "Relay"}};
        layout["joins"] = QJsonObject{{"Side.xml", QJsonObject{{"section", "Intro.xml"}, {"node", mount.key}}}};
        flow = FlowLayout::build(index, layout);
        QCOMPARE(flow.sections.at(1).groups.size(), main.groups.size() + 1);
        QCOMPARE(flow.sections.at(1).nodes.at(main.nodes.size() - 2).seconds, 3.);
        QCOMPARE(flow.routes.last().targetNode, main.nodes.size() - 3);
        checkDiagram(flow);
        QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
        MainWindow window(settings);
        window.show();
        window.openProject(project.file);
        auto *tabs = window.findChild<FileTabs *>();
        auto *map = tabs->activeMap();
        QTRY_VERIFY(map->containsSection("Intro.xml"));
        if (qEnvironmentVariableIsSet("HEFW_SCREENSHOT")) {
            map->focusNode("Intro.xml", 6);
            QVERIFY(map->grab().save("branch-lines.png"));
        }
        QVERIFY(tabs->saveWorkspace(layout));
        QMenu menu;
        map->layoutMenu(&menu, "Side.xml", 0, {});
        auto trigger = [](QMenu &menu, QString title) {
            for (auto *action : menu.actions())
                if (action->text() == title) {
                    action->trigger();
                    return true;
                }
            return false;
        };
        QVERIFY(trigger(menu, tr("移出 Phase")));
        QCOMPARE(tabs->workspace().value("phases").toObject().value("p").toObject().value("members").toArray().size(), 2);
        tabs->undo();
        QCOMPARE(tabs->workspace(), layout);
        QMenu groupMenu;
        map->layoutMenu(&groupMenu, "Intro.xml", main.nodes.size() - 3, {});
        QVERIFY(trigger(groupMenu, tr("恢复默认分组")));
        QVERIFY(tabs->workspace().value("groups").toObject().isEmpty());
        tabs->undo();
        map->fit();
        QCoreApplication::processEvents();
        if (qEnvironmentVariableIsSet("HEFW_SCREENSHOT")) {
            QVERIFY(map->grab().save("m6.png"));
            map->zoom(100);
            map->focusNode("Intro.xml", 5);
            QVERIFY(map->grab().save("arrows.png"));
        }
        map->zoom(100);
        tabs->addAxis({"Boot.xml", index.files.value("Boot.xml").elements.last().ordinal}, "Intro.xml");
        auto axes = tabs->workspace().value("axes").toObject();
        QCOMPARE(axes.size(), 1);
        const auto axis = axes.keys().first();
        QVERIFY(map->containsSection(axis));
        auto floating = FlowLayout::build(index, tabs->workspace()).sections.last();
        QCOMPARE(floating.nodes.at(1).seconds, 0.);
        QCOMPARE(floating.nodes.last().seconds, 5.);
        const auto center = map->viewport()->rect().center();
        QTest::mousePress(map->viewport(), Qt::LeftButton, {}, center);
        QTest::mouseMove(map->viewport(), center + QPoint(30, 17));
        QTest::mouseRelease(map->viewport(), Qt::LeftButton, {}, center + QPoint(30, 17));
        const auto moved = tabs->workspace();
        QCOMPARE(moved.value("axes").toObject().value(axis).toObject().value("y").toInt(), 17);
        tabs->undo();
        QCOMPARE(tabs->workspace().value("axes").toObject(), axes);
        tabs->redo();
        QCOMPARE(tabs->workspace(), moved);
        tabs->openTimeline("Side.xml");
        QVERIFY(tabs->activeMap()->containsSection("Intro.xml"));
        QVERIFY(tabs->activeMap()->containsSection(axis));
        tabs->setProjectRoot(dir.path());
        QTRY_VERIFY(map->containsSection(axis));
        QCOMPARE(tabs->workspace(), moved);
        QFile src(dir.filePath("Boot.xml"));
        QVERIFY(src.open(QIODevice::ReadOnly));
        QCOMPARE(src.readAll(), xml);
    }

    void pathfinderRules()
    {
        using namespace hefw;
        QTemporaryDir src, out;
        QVERIFY(Project::create(src.path(),true).error.isEmpty());
        QVERIFY(QFile::copy(QCoreApplication::applicationDirPath()+"/PfFixture.dll",src.filePath("Plugins/Mod.dll")));
        auto put = [&](QString path,QByteArray data) {
            QFile file(src.filePath(path));
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write(data),data.size());
        };
        put("ExtensionInfo.xml","<HacknetExtension><Name>PF</Name><Language>demo-lang</Language><ModOptions/>"
            "<StartingMission>NONE</StartingMission><StartingActions>Boot.xml</StartingActions>"
            "<StartingVisibleNodes>hub / edge</StartingVisibleNodes></HacknetExtension>");
        put("Missions/Start.xml","<mission><Slot/><nextMission IsSilent='true'/></mission>");
        put("Boot.xml","<ConditionalActions><Instantly><AddAsset Delay='3'/>"
            "<RunFunction FunctionName='addFlags:boot'/><SendSignal Name='demo'>Hello</SendSignal>"
            "<AddAsset Delay='4' DelayHost='hub'/></Instantly></ConditionalActions>");
        put("Nodes/Hub.xml","<Computer id='hub'><PFPorts>web,signal:5555 ssh</PFPorts>"
            "<PFPorts><relay Number='5000'/><ssh Remove='true'/><web><Number>8080</Number></web>"
            "<local Number='123' Display='Demo'/></PFPorts><Inbox Enabled='maybe' Mode='Bad'/></Computer>");
        put("Nodes/Edge.xml","<Computer id='edge'><PFPorts>ssh</PFPorts><PFPorts replace='true'>smtp,ftp:21</PFPorts></Computer>");
        const auto index = VanillaAdapter::scan(src.path(),{},{},true);
        auto complete = [&](QString s){return XmlCursor::read(s,s.size()).candidates(index);};
        QVERIFY(complete("<Computer><PFPorts><").contains("relay"));
        QVERIFY(complete("<Computer><PFPorts><signal ").contains("Remove"));
        QVERIFY(complete("<Computer><PFPorts>web,si").contains("signal"));
        QVERIFY(complete("<HacknetExtension><Language>demo").contains("demo-lang"));
        QVERIFY(complete("<mission><missionStart ").contains("suppress"));
        QVERIFY(complete("<mission><").contains("Slot"));
        const QString list = "<HacknetExtension><StartingVisibleNodes>hub / edge,hub";
        const auto at = XmlCursor::read(list,list.indexOf("edge")+1);
        QCOMPARE(at.token,"edge");
        QCOMPARE(resolveValue(index,at.kind(index.disk->definitions),at.token),"Nodes/Edge.xml");
        const auto timed = VanillaAdapter::parse("Timed.xml","<ConditionalActions><Instantly>"
            "<TimedSignal Delay='5'/><TimedSignal Delay='5' DelayHost='hub'/></Instantly></ConditionalActions>",&index.disk->mods);
        QCOMPARE(timed.elements.at(2).delay,0.);
        QCOMPARE(timed.elements.at(3).delay,5.);
        const auto hub = index.files.value("Nodes/Hub.xml");
        QVERIFY(hub.elements.first().portSummary.contains("web:8080"));
        QVERIFY(hub.elements.first().portSummary.contains("relay:5000"));
        QVERIFY(!hub.elements.first().portSummary.contains("ssh"));
        QCOMPARE(index.files.value("Nodes/Edge.xml").elements.first().portSummary.size(),2);
        QVERIFY(!hub.elements.at(3).plugin.isEmpty());
        QCOMPARE(hub.issues.size(),2);
        const auto ext = index.files.value("ExtensionInfo.xml");
        QVERIFY(!ext.elements.at(3).plugin.isEmpty());
        QCOMPARE(ext.elements.last().links.value("edge"),"Nodes/Edge.xml");
        QVERIFY(!index.files.value("Missions/Start.xml").elements.at(1).plugin.isEmpty());
        const auto actions = index.files.value("Boot.xml");
        QCOMPARE(actions.elements.at(2).delay,0.);
        QCOMPARE(actions.elements.at(4).contentField,"Body");
        QCOMPARE(actions.elements.at(4).text,"Hello");
        QCOMPARE(actions.elements.last().delay,4.);
        Simulation sim;
        sim.reset(index);
        QVERIFY(sim.shown.contains("hub") && sim.shown.contains("edge"));
        QVERIFY(sim.flags.contains("boot"));
        QCOMPARE(sim.pending.size(),1);
        sim.reset(index,true);
        QVERIFY(!sim.flags.contains("boot") && sim.pending.isEmpty());
        const auto release = Publication::prepare(src.path(),out.path(),true);
        QVERIFY(release.error.isEmpty());
        QVERIFY(release.warnings.join('\n').contains("DelayHost"));
        QVERIFY(release.warnings.join('\n').contains("Enabled"));
        QVERIFY(!release.warnings.join('\n').contains("Language"));
        const auto base = VanillaAdapter::scan(src.path(),{},index.disk,false);
        QCOMPARE(base.files.value("Boot.xml").elements.at(2).delay,3.);
        QVERIFY(base.files.value("Nodes/Hub.xml").elements.first().portSummary.isEmpty());
        QVERIFY(!base.disk->definitions.tables.contains("Computer.PFPorts"));
    }

    void pathfinderCatalog()
    {
        using namespace hefw;
        QTemporaryDir temp;
        const auto project = Project::create(temp.path(), true);
        QVERIFY2(project.error.isEmpty(), qPrintable(project.error));
        QVERIFY(Project::open(project.file).pathfinder);
        QVERIFY(QDir(temp.path()).mkpath("Plugins/sub"));
        const auto dll = temp.filePath("Plugins/sub/测试.dll");
        QVERIFY(QFile::copy(QCoreApplication::applicationDirPath() + "/PfFixture.dll", dll));
        auto write = [&](QString path, QByteArray data) {
            QFile file(temp.filePath(path));
            QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
            QCOMPARE(file.write(data), data.size());
        };
        write("Plugins/broken.dll", "invalid");
        write("ExtensionInfo.xml", "<ExtensionInfo><Name>Test</Name><StartingMission>NONE</StartingMission>"
              "<StartingActions>Boot.xml</StartingActions></ExtensionInfo>");
        write("Boot.xml", "<ConditionalActions><WaitForSignal><SendSignal Delay='2'/></WaitForSignal></ConditionalActions>");
        write("Nodes/A.xml", "<Computer><Inbox/><SignalPort/></Computer>");
        write("Missions/Start.xml", "<mission><goals><goal type='checksignal'/></goals><nextMission/></mission>");
        auto index = VanillaAdapter::scan(temp.path(), {}, {}, true);
        auto &pf = index.disk->mods;
        QCOMPARE(pf.plugins.size(), 1);
        QCOMPARE(pf.warnings.size(), 1);
        QCOMPARE(pf.entries.size(), 15);
        QStringList commands;
        for (const auto &entry : pf.entries)
            if (entry.kind == "Command")
                commands << entry.name;
        commands.sort();
        QCOMPARE(commands, QStringList({"direct", "forwarded", "second"}));
        QVERIFY(pf.choices("actions").contains("SignalAlias Name=\"\""));
        QVERIFY(pf.choices("actions").contains("SendSignal Name=\"\""));
        QCOMPARE(pf.choices("ConditionalActions"), QStringList{"WaitForSignal"});
        QVERIFY(pf.choices("Computer").contains("Inbox Enabled=\"\" Mode=\"\""));
        QVERIFY(pf.choices("Computer").contains("SignalPort"));
        QCOMPARE(pf.choices("goals"), QStringList{"goal type=\"CheckSignal\""});
        QVERIFY(index.files.value("Boot.xml").issues.isEmpty());
        QVERIFY(index.files.value("Missions/Start.xml").issues.isEmpty());
        QVERIFY(!index.files.value("Missions/Start.xml").elements.at(2).plugin.isEmpty());
        QVERIFY(!index.files.value("Nodes/A.xml").elements.at(1).plugin.isEmpty());
        QCOMPARE(EditService(index).tableType({"Nodes/A.xml",0}), "Computer");
        auto flow = FlowLayout::build(index);
        QCOMPARE(flow.sections.first().nodes.last().seconds, 2.);
        QVERIFY(flow.sections.first().nodes.last().tooltip.contains("测试.dll"));
        auto vanilla = VanillaAdapter::scan(temp.path(), {}, index.disk);
        QVERIFY(vanilla.disk->mods.entries.isEmpty());
        QCOMPARE(vanilla.files.value("Boot.xml").issues.size(), 2);
        QCOMPARE(vanilla.files.value("Nodes/A.xml").kind, ResourceKind::Computer);
        QVERIFY(vanilla.files.value("Nodes/A.xml").elements.at(1).plugin.isEmpty());
        QSettings settings(temp.filePath("settings.ini"), QSettings::IniFormat);
        MainWindow window(settings);
        window.show();
        window.openProject(project.file);
        auto *tabs = window.findChild<FileTabs *>();
        auto *calls = window.findChild<CallsPanel *>();
        QTRY_VERIFY(tabs->index().disk && tabs->index().disk->mods.entries.size() == 15);
        calls->selectElement({"Boot.xml",2}, true);
        auto *grid = calls->properties();
        auto fields = grid->findItems("Name", Qt::MatchExactly);
        QVERIFY(!fields.isEmpty());
        grid->item(fields.first()->row(),1)->setText("alpha");
        QTRY_COMPARE(tabs->index().files.value("Boot.xml").elements.at(2).attributes.value("Name"), "alpha");
        QVERIFY(tabs->saveAll());
        QMenu menu;
        calls->menuFor(&menu, {"Boot.xml", 1});
        bool inserted = false;
        for (auto *action : menu.actions()) {
            if (!action->menu() || action->text() != tr("按 Mod 新建"))
                continue;
            for (auto *group : action->menu()->actions())
                for (auto *item : group->menu()->actions())
                    if (item->text() == "SignalAlias") {
                        item->trigger();
                        inserted = true;
                    }
        }
        QVERIFY(inserted);
        QTRY_COMPARE(tabs->index().files.value("Boot.xml").elements.size(), 4);
        QVERIFY(!tabs->index().files.value("Boot.xml").elements.last().plugin.isEmpty());
        tabs->undo();
        QTRY_COMPARE(tabs->index().files.value("Boot.xml").elements.size(), 3);
        QVERIFY(tabs->saveAll());
        if (qEnvironmentVariableIsSet("HEFW_SCREENSHOT")) {
            tabs->showMap();
            calls->selectElement({"Boot.xml", 2}, true);
            QCoreApplication::processEvents();
            QVERIFY(window.grab().save("pathfinder.png"));
        }
        auto *toggle = window.findChild<QAction *>("switchTarget");
        QVERIFY(toggle);
        toggle->trigger();
        QTRY_VERIFY(tabs->index().disk && !tabs->index().disk->pathfinder);
        QVERIFY(!Project::open(project.file).pathfinder);
        toggle->trigger();
        QTRY_VERIFY(tabs->index().disk && tabs->index().disk->mods.entries.size() == 15);
        QVERIFY(Project::open(project.file).pathfinder);
        QVERIFY(QFile::remove(dll));
        emit tabs->diskChanged();
        QTRY_VERIFY(tabs->index().disk->mods.entries.isEmpty());
        QCOMPARE(tabs->index().files.value("Boot.xml").issues.size(), 2);
        const auto sample = qEnvironmentVariable("HEFW_PF_SAMPLE");
        if (!sample.isEmpty()) {
            auto real = VanillaAdapter::scan(sample, {}, {}, true);
            const auto &mods = real.disk->mods;
            qInfo() << "PF sample" << mods.plugins.size() << mods.entries.size() << mods.warnings
                    << mods.choices("actions").size() << mods.choices("ConditionalActions").size()
                    << mods.choices("Computer").size() << real.files.size();
            const auto &defs = real.disk->definitions;
            int recognized = 0;
            for (const auto &entry : mods.entries) {
                if (entry.table != "actions" && entry.table != "ConditionalActions") continue;
                QVERIFY(defs.tables.value(entry.table).contains(entry.tag));
                ++recognized;
            }
            qInfo() << "M8.1 sample registered actions and conditions" << recognized;
            int computers=0, scripts=0, factions=0, linked=0, custom=0;
            for (const auto &doc : std::as_const(real.files)) {
                computers += doc.kind == ResourceKind::Computer;
                scripts += doc.kind == ResourceKind::HackScript;
                factions += doc.kind == ResourceKind::Faction;
                for (const auto &e : doc.elements) {
                    linked += e.expected == ResourceKind::HackScript && !e.target.isEmpty();
                    custom += !e.plugin.isEmpty();
                }
            }
            Simulation actual;
            actual.reset(real);
            for (int i=0; i<6 && !actual.pending.isEmpty() && !actual.stopped; ++i)
                actual.advance();
            qInfo() << "M8 sample" << actual.now << actual.history.size() << actual.waiting.size() << actual.stopped;
            qInfo() << "M7 sample" << computers << scripts << factions << linked << custom << FlowLayout::build(real).sections.size();
            QVERIFY(!mods.choices("actions").isEmpty());
            QVERIFY(!mods.choices("Computer").isEmpty());
            if (mods.find("actions","ChangeActiveFontGroup") && mods.find("Computer","CodeRedemptionDaemon")) {
                auto probe = VanillaAdapter::parse("test.xml", "<CustomFaction id='probe'><Action ValueRequired='2'>"
                    "<ChangeActiveFontGroup Name='probe'/></Action></CustomFaction>", &mods);
                QVERIFY(probe.issues.isEmpty());
                QVERIFY(probe.elements.last().plugin.contains("HacknetFontReplace"));
                QVERIFY(probe.elements.last().customFields.contains("Name"));
                auto node = VanillaAdapter::parse("test.xml","<Computer id='probe'><CodeRedemptionDaemon/></Computer>",&mods);
                QVERIFY(node.elements.last().plugin.contains("StuxnetHN"));
                QVERIFY(node.elements.last().customFields.contains("CodePrefix"));
                qInfo() << "Verified real plugin XML metadata for faction and computer";
            }
        }
    }

    void xmlAssistance()
    {
        using namespace hefw;
        QTemporaryDir dir;
        QVERIFY(Project::create(dir.path(),true).error.isEmpty());
        QVERIFY(QDir(dir.path()).mkpath("Plugins"));
        QVERIFY(QDir(dir.path()).mkpath(".hefw/definitions"));
        QVERIFY(QFile::copy(QCoreApplication::applicationDirPath()+"/PfFixture.dll",dir.filePath("Plugins/Fixture.dll")));
        auto write = [&](QString path,QByteArray data) {
            QFile f(dir.filePath(path));
            QVERIFY(f.open(QIODevice::WriteOnly));
            QCOMPARE(f.write(data),data.size());
        };
        write(".hefw/definitions/custom.json",R"({"table":"actions","entries":[{"tag":"SendSignal","attributes":{"Dest":"computer","Mode":"enum:fast|slow"},"required":["Dest"]}]})");
        write(".hefw/definitions/extra.xml",R"(<definitions table="actions"><entry tag="CustomNotify"><attribute name="Enabled" type="bool"/></entry></definitions>)");
        write("Nodes/主机.xml","<Computer id='MainPC'/>");
        write("Boot.xml","<ConditionalActions><!-- 中文😀 --><WaitForSignal><SendSignal Dest='MainPC'/><ShowNode TargetComp='MainPC'/></WaitForSignal></ConditionalActions>");
        write("Edit.xml","<ConditionalActions><!-- 中文😀 --><Instantly><SendS/></Instantly></ConditionalActions>");
        const auto index = VanillaAdapter::scan(dir.path(),{},{},true);
        const auto &defs = index.disk->definitions;
        QVERIFY2(defs.warnings.isEmpty(),qPrintable(defs.warnings.join('\n')));
        auto choices = [&](QString text){return XmlCursor::read(text,text.size()).candidates(index);};
        QVERIFY(choices("<ConditionalActions><Instantly><CustomNotify Enabled='").contains("true"));
        QVERIFY(choices("<ConditionalActions><Instantly><ShowNode ").contains("TargetComp"));
        QVERIFY(choices("<ConditionalActions><Instantly><LoadMission ").contains("Delay"));
        QVERIFY(choices("<ConditionalActions><").contains("WaitForSignal"));
        QVERIFY(choices("<ConditionalActions><").contains("DoesNotHaveFlags"));
        QVERIFY(!choices("<ConditionalActions><").contains("SendSignal"));
        QVERIFY(choices("<ConditionalActions><WaitForSignal><Se").contains("SendSignal"));
        QVERIFY(choices("<ConditionalActions><Instantly><SendSignal ").contains("Name"));
        QVERIFY(!choices("<ConditionalActions><Instantly><SendSignal Name='a>b' ").contains("Name"));
        QCOMPARE(choices("<ConditionalActions><Instantly><SendSignal Mode='s"),QStringList{"slow"});
        QCOMPARE(choices("<ConditionalActions><Instantly><SendSignal Dest='Ma"),QStringList{"MainPC"});
        QVERIFY(choices("<Computer><").contains("Inbox"));
        QCOMPARE(choices("<Computer><Inbox Enabled='f"),QStringList{"false"});
        QCOMPARE(choices("<Computer><Inbox Mode='Q"),QStringList{"Quiet"});
        QVERIFY(choices("<Computer><").contains("PFPorts"));
        QVERIFY(choices("<Computer><Si").contains("SignalPort"));
        QVERIFY(choices("<mission><goals><goal type='").contains("CheckSignal"));
        QVERIFY(choices("<ExtensionInfo><StartingActions>Bo").contains("Boot.xml"));
        QVERIFY(choices("<mission><missionEnd>loadConditionalActions:Bo").contains("loadConditionalActions:Boot.xml"));
        QVERIFY(choices("<mission activeCheck='").contains("true"));
        QVERIFY(choices("<Computer><!-- <").isEmpty());
        QVERIFY(choices("<Computer><![CDATA[<").isEmpty());
        QCOMPARE(choices("<mission><goals></"),QStringList{"goals"});
        auto vanilla = VanillaAdapter::scan(dir.path(),{});
        QVERIFY(!vanilla.disk->definitions.tables.value("Computer").contains("PFPorts"));
        QVERIFY(!vanilla.disk->definitions.get("actions","ShowNode").attributes.contains("TargetComp"));
        QVERIFY(vanilla.disk->definitions.get("actions","ShowNode").attributes.contains("Target"));
        QVERIFY(!vanilla.disk->definitions.get("actions","LoadMission").attributes.contains("Delay"));
        QVERIFY(!vanilla.disk->definitions.tables.value("actions").contains("SignalAlias"));
        QVERIFY(defs.tables.value("Mod · Command").contains("direct"));
        QVERIFY(!defs.tables.value("actions").contains("direct"));

        FileTabs tabs(new MapView,{});
        tabs.resize(900,460);
        tabs.setProjectRoot(dir.path(),true);
        tabs.show();
        tabs.openFile(dir.filePath("Boot.xml"));
        tabs.setGameIndex(index);
        auto *edit = tabs.findChild<ScintillaEditor *>();
        QVERIFY(edit);
        auto at = edit->utf8().indexOf("MainPC")+2;
        edit->selectRange(at,at);
        QTest::keyClick(edit,Qt::Key_F12);
        auto *stack = tabs.findChild<QStackedWidget *>();
        QVERIFY(stack->currentWidget()->property("filePath").toString().endsWith("主机.xml"));
        auto *node = qobject_cast<ScintillaEditor *>(stack->currentWidget());
        QVERIFY(node);
        node->selectRange(16,16);
        QTest::keyClick(node,Qt::Key_F12,Qt::ShiftModifier);
        auto *refs = tabs.findChild<QDialog *>("xmlReferences");
        QVERIFY(refs);
        auto *list = refs->findChild<QTreeWidget *>();
        QCOMPARE(list->topLevelItemCount(),2);
        emit list->itemActivated(list->topLevelItem(0),0);
        QCOMPARE(stack->currentWidget(),edit);
        edit->selectRange(edit->utf8().indexOf("SendSignal")+1,edit->utf8().indexOf("SendSignal")+1);
        QTest::keyClick(edit,Qt::Key_F12);
        auto *lib = tabs.findChild<QDialog *>("definitionLibrary");
        QVERIFY(lib);
        QCOMPARE(lib->findChild<QTreeWidget *>()->currentItem()->text(0),"SendSignal");
        lib->close();

        tabs.openFile(dir.filePath("Edit.xml"));
        auto *input = qobject_cast<ScintillaEditor *>(stack->currentWidget());
        QVERIFY(input);
        QCoreApplication::processEvents();
        int caret = input->utf8().indexOf("/>");
        input->selectRange(caret,caret);
        QTest::keyClick(input,Qt::Key_Space,Qt::ControlModifier);
        QVERIFY(input->send(SCI_AUTOCACTIVE));
        input->send(SCI_AUTOCCOMPLETE);
        QVERIFY2(input->utf8().contains("<SendSignal/>"),input->utf8().constData());
        QTest::keyClick(input,Qt::Key_Space);
        QVERIFY(input->send(SCI_AUTOCACTIVE));
        input->sends(SCI_AUTOCSELECT,0,"Dest");
        QTest::keyClick(input,Qt::Key_Return);
        QVERIFY2(input->utf8().contains("Dest=\"\""),input->utf8().constData());
        QTRY_VERIFY_WITH_TIMEOUT(input->send(SCI_AUTOCACTIVE),500);
        input->send(SCI_AUTOCCOMPLETE);
        QVERIFY2(input->utf8().contains("<SendSignal Dest=\"MainPC\"/>"),input->utf8().constData());
    }

    void previewSimulation()
    {
        using namespace hefw;
        QTemporaryDir dir;
        auto project = Project::create(dir.path(),true);
        QVERIFY(project.error.isEmpty());
        QVERIFY(QFile::copy(QCoreApplication::applicationDirPath()+"/PfFixture.dll",dir.filePath("Plugins/Fixture.dll")));
        auto write = [&](QString name,QByteArray text) {
            QFile out(dir.filePath(name));
            QVERIFY(out.open(QIODevice::WriteOnly|QIODevice::Truncate));
            QCOMPARE(out.write(text),text.size());
        };
        write("ExtensionInfo.xml","<ExtensionInfo><Name>Test</Name><StartingActions>boot.xml</StartingActions>"
            "<StartingMission>Missions/Start.xml</StartingMission><Faction>team.xml</Faction></ExtensionInfo>");
        write("Missions/Start.xml","<mission><missionStart>setFaction:red</missionStart>"
            "<missionEnd val='2'>addRank</missionEnd><nextMission>NONE</nextMission></mission>");
        write("team.xml","<CustomFaction id='red' playerVal='0'><Action ValueRequired='2' Flags='ready'>"
            "<AddMissionToHubServer TargetComp='hub' MissionFilepath='Missions/Start.xml'/></Action></CustomFaction>");
        write("boot.xml",R"(<ConditionalActions>
<Instantly>
    <RunFunction FunctionName="addFlags:ready"/>
    <AddIRCMessage TargetComp="hub" Author="Test" Delay="2">signal received</AddIRCMessage>
    <RunFunction FunctionName="playCustomSong:music/demo.ogg"/>
</Instantly>
<DoesNotHaveFlags Flags="blocked"><ShowNode TargetComp="hub"/></DoesNotHaveFlags>
<WaitForSignal><SendSignal name="sample"/></WaitForSignal>
<HasFlags requiredFlags="test"><HideNode TargetComp="hub"/></HasFlags>
</ConditionalActions>)");
        write("Nodes/Hub.xml","<Computer id='hub'><IRCDaemon name='Operations'><user name='Operator'/>"
            "<post user='Operator'>channel open</post></IRCDaemon><DHSDaemon groupName='Contracts'/>"
            "<Inbox/><link target='relay'/></Computer>");
        write("Nodes/Relay.xml","<Computer id='relay'/>");
        write("timer.xml","<ConditionalActions><Instantly><StartScreenBleedEffect TotalDurationSeconds='3' CompleteAction='finish.xml'>wait</StartScreenBleedEffect><CancelScreenBleedEffect/></Instantly></ConditionalActions>");
        write("finish.xml","<ConditionalActions><Instantly><RunFunction FunctionName='addFlags:expired'/></Instantly></ConditionalActions>");
        write("demo.xml","<CustomTheme><backgroundColor>10, 25, 55</backgroundColor></CustomTheme>");
        write("bad.xml","<ConditionalActions><Instantly>\n<AddConditionalActions Filepath='bad.xml'/>\n"
            "<ShowNode TargetComp='missing' Delay='-1'/></Instantly></ConditionalActions>");
        auto index = VanillaAdapter::scan(dir.path(),{}, {}, true);
        auto hasIssue = [&](QString query){
            for (const auto &issue : index.reports)
                if (issue.message.contains(query)) return true;
            return false;
        };
        QVERIFY(hasIssue("即时动作循环"));
        QVERIFY(hasIssue("DLL"));
        QVERIFY(hasIssue("负数"));
        QVERIFY(hasIssue("missing"));
        Simulation sim;
        sim.reset(index);
        QCOMPARE(sim.faction,"team.xml");
        QVERIFY(sim.flags.contains("ready"));
        QCOMPARE(sim.music,"music/demo.ogg");
        QVERIFY(sim.shown.contains("hub"));
        QCOMPARE(sim.pending.size(),1);
        QCOMPARE(sim.waiting.size(),2);
        QVERIFY(sim.chat.isEmpty());
        sim.advance();
        QCOMPARE(sim.now,2.);
        QCOMPARE(sim.chat.value("hub").size(),1);
        sim.complete();
        QCOMPARE(sim.ranks.value("team.xml"),2);
        QCOMPARE(sim.contracts.value("hub").size(),1);
        sim.changeFlags("test",true);
        QCOMPARE(sim.contracts.value("hub").size(),1);
        QVERIFY(sim.hidden.contains("hub"));
        sim.fire(0);
        QVERIFY(sim.history.last().message.contains("SendSignal"));
        QVERIFY(sim.waiting.isEmpty());
        sim.simulate({"timer.xml",0});
        QVERIFY(sim.pending.isEmpty());
        sim.simulate({"timer.xml",2});
        sim.advance();
        QVERIFY(sim.flags.contains("expired"));
        sim.simulate({"bad.xml",0});
        QVERIFY(sim.stopped);
        sim.reset(index);
        QVERIFY(!sim.stopped && sim.now == 0 && sim.chat.isEmpty());

        QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
        MainWindow window(settings);
        window.show();
        window.openProject(project.file);
        auto *tabs = window.findChild<FileTabs *>();
        QTRY_VERIFY(tabs->index().disk);
        auto *viewer = window.findChild<PreviewPanel *>();
        auto *host = qobject_cast<QTabWidget *>(viewer->parentWidget()->parentWidget());
        QVERIFY(host);
        auto *dock = window.findChild<QDockWidget *>("inspector");
        auto *strip = dock->titleBarWidget()->findChild<QTabBar *>();
        QCOMPARE(strip->count(),3);
        strip->setCurrentIndex(2);
        QCOMPARE(host->currentWidget(),viewer);
        auto *mode = viewer->findChild<QComboBox *>("previewMode");
        auto *text = viewer->findChild<QTextBrowser *>("resourceDetail");
        mode->setCurrentIndex(1);
        QVERIFY(text->toPlainText().contains("channel open"));
        window.findChild<QToolButton *>("simulationNext")->click();
        QVERIFY(text->toPlainText().contains("signal received"));
        window.findChild<QToolButton *>("simulationComplete")->click();
        QVERIFY(text->toPlainText().contains("Start.xml"));
        if (qEnvironmentVariableIsSet("HEFW_SCREENSHOT")) {
            tabs->activeMap()->zoom(70);
            QCoreApplication::processEvents();
            QVERIFY(window.grab().save("m8.png"));
        }
        mode->setCurrentIndex(2);
        QVERIFY(viewer->findChild<QGraphicsView *>()->scene()->items().size() >= 5);
        mode->setCurrentIndex(3);
        QVERIFY(text->toPlainText().contains("#0a1937"));
        mode->setCurrentIndex(5);
        QVERIFY(text->toPlainText().contains("SendSignal"));
        auto *filter = window.findChild<QLineEdit *>("diagnosticSearch");
        filter->setText("负数");
        auto *table = qobject_cast<QTableView *>(filter->parentWidget()->findChild<QTableView *>());
        QVERIFY(table);
        QCOMPARE(table->model()->rowCount(),1);
        emit table->activated(table->model()->index(0,0));
        auto *editor = window.findChild<ScintillaEditor *>();
        QVERIFY(editor && editor->utf8().contains("missing"));
        QCOMPARE(editor->send(SCI_LINEFROMPOSITION,editor->send(SCI_GETSELECTIONSTART)),2);
    }

    void contentEditing()
    {
        using namespace hefw;
        QTemporaryDir dir;
        auto project = Project::create(dir.path(), true);
        QVERIFY(project.error.isEmpty());
        auto write = [&](QString name, QByteArray bytes) {
            QFile file(dir.filePath(name));
            QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
            QCOMPARE(file.write(bytes), bytes.size());
        };
        QVERIFY(QFile::copy(QCoreApplication::applicationDirPath()+"/PfFixture.dll",dir.filePath("Plugins/Fixture.dll")));
        write("ExtensionInfo.xml","<ExtensionInfo><Name>Demo</Name><Faction>Intro.xml</Faction><StartingMission>Missions/Start.xml</StartingMission></ExtensionInfo>");
        write("Missions/Start.xml","<mission><missionStart>setFaction:Intro</missionStart><missionEnd val='2'>addRank</missionEnd><nextMission>NONE</nextMission></mission>");
        write("Intro.xml","<CustomFaction id='Intro' name='Intro' playerVal='0'><Action ValueRequired='1' Flags='ready'>"
            "<SendSignal Name='demo'/><LaunchHackScript Filepath='Intro.txt' Delay='2' TargetComp='relay'/></Action></CustomFaction>");
        write("Nodes/Relay.xml","<Computer id='relay'><file path='home' name='test'/><IRCDaemon><user name='Test'/><post user='Test'>Hello</post></IRCDaemon><Inbox/><missionHubServer missionFolderPath='Missions'/></Computer>");
        write("Nodes/B.xml","<Computer id='B'><link target='relay'/></Computer>");
        write("Intro.txt","config relay [SOURCE_COMP] 0.2 $#%#$\r\ndelay 2 $#%#$\r\nwritel A & B $#%#$\r\n");
        auto index = VanillaAdapter::scan(dir.path(), {}, {}, true);
        EditService svc(index);
        QCOMPARE(index.computers.value("relay"), "Nodes/Relay.xml");
        QCOMPARE(index.factions.value("intro"), "Intro.xml");
        QCOMPARE(svc.element({"Missions/Start.xml",1})->target,"Intro.xml");
        QCOMPARE(svc.tableType({"Intro.xml",1}),"actions");
        QVERIFY(!svc.element({"Intro.xml",2})->plugin.isEmpty());
        QCOMPARE(svc.element({"Intro.xml",3})->target,"Intro.txt");
        QCOMPARE(svc.element({"Intro.xml",3})->links.value("TargetComp"),"Nodes/Relay.xml");
        QCOMPARE(svc.tableType({"Nodes/Relay.xml",2}),"Computer.IRCDaemon");
        QVERIFY(!svc.element({"Nodes/Relay.xml",5})->plugin.isEmpty());
        QVERIFY(svc.element({"Nodes/Relay.xml",6})->links.values().contains("Missions/Start.xml"));
        QVERIFY(svc.document("Nodes/Relay.xml")->issues.isEmpty());
        QCOMPARE(svc.element({"Nodes/B.xml",1})->links.value("target"),"Nodes/Relay.xml");
        QCOMPARE(svc.element({"Intro.txt",3})->line,3);
        QVERIFY(svc.connectTo({"Intro.xml",3},"Nodes/B.xml").replacements.value("Intro.xml").contains("TargetComp='B'"));
        auto moved = svc.transfer({{"Intro.txt",3}},{"Intro.txt",0},2,false);
        QVERIFY(moved.error.isEmpty());
        QVERIFY(moved.replacements.value("Intro.txt").contains("writel A & B $#%#$\r\ndelay 2"));
        auto flow = FlowLayout::build(index);
        QCOMPARE(flow.sections.first().nodes.last().title,"writel");
        QCOMPARE(flow.sections.first().nodes.last().seconds,4.4);
        QCOMPARE(FlowLayout::resource(index,"Nodes/Relay.xml",{}).sections.first().nodes.size(),7);
        for (const auto &kind : Content::templates()) {
            if (kind == "HackScript" || kind == "空白文件") continue;
            auto parsed = VanillaAdapter::parse("sample.xml",Content::templateText(kind,"A&B"));
            QVERIFY2(parsed.editable,qPrintable(kind));
        }
        QSettings settings(dir.filePath("settings.ini"),QSettings::IniFormat);
        MainWindow window(settings);
        window.show();
        window.openProject(project.file);
        auto *tabs = window.findChild<FileTabs *>();
        QTRY_VERIFY(tabs->index().files.contains("Intro.txt"));
        tabs->openTimeline("Intro.xml");
        auto *calls = window.findChild<CallsPanel *>();
        calls->selectElement({"Intro.xml",2},true);
        QVERIFY(tabs->activeMap()->containsSection("Intro.xml"));
        tabs->activeMap()->zoom(75);
        if (qEnvironmentVariableIsSet("HEFW_SCREENSHOT")) {
            QCoreApplication::processEvents();
            QVERIFY(window.grab().save("m7.png"));
        }
        auto patch = EditService(tabs->index()).field({"Intro.txt",2},{},"delay 4");
        QVERIFY(tabs->applyChange(patch).isEmpty());
        QTRY_COMPARE(tabs->index().files.value("Intro.txt").elements.at(2).text,"4");
        tabs->undo();
        QTRY_COMPARE(tabs->index().files.value("Intro.txt").elements.at(2).text,"2");
    }

    void vanillaIndex()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const auto project = hefw::Project::create(temp.path());
        QVERIFY(project.error.isEmpty());
        auto write = [&](QString name, QByteArray content) {
            QFile file(temp.filePath(name));
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write(content), content.size());
        };
        write("ExtensionInfo.xml", "<ExtensionInfo><Name>Demo</Name><StartingMission>Missions/Start.xml</StartingMission>"
              "<StartingActions>events.xml</StartingActions></ExtensionInfo>");
        write("events.xml", R"(<ConditionalActions>
    <Instantly>
        <LoadMission MissionName="Missions/Start.xml"/>
        <AddConditionalActions Filepath="events.xml" Delay="3.00" DelayHost="relay"/>
    </Instantly>
</ConditionalActions>)");
        const auto result = hefw::VanillaAdapter::scan(temp.path(), {});
        QCOMPARE(result.files.size(), 3);
        QCOMPARE(result.callers.count("Missions/Start.xml"), 2);
        QCOMPARE(result.callers.count("events.xml"), 2);
        const auto events = result.files.value("events.xml");
        QCOMPARE(events.kind, hefw::ResourceKind::Actions);
        QVERIFY(events.issues.isEmpty());
        QCOMPARE(events.elements.last().parent, 1);
        QCOMPARE(events.elements.last().role, hefw::Role::Action);
        QCOMPARE(events.elements.last().delay, 3.);
        QCOMPARE(events.elements.last().attributes.value("Delay"), "3.00");
        QCOMPARE(events.elements.last().target, "events.xml");
        const auto changed = hefw::VanillaAdapter::scan(temp.path(), {{"missions/start.xml",
            "<mission><goals></goals><missionStart>loadConditionalActions:events.xml</missionStart>"
            "<nextMission>NONE</nextMission><branchMissions><branch>Missing.xml</branch></branchMissions>"
            "<email><sender>A</sender><subject>B</subject><body>C</body><attachments/></email></mission>"}});
        QCOMPARE(changed.callers.count("events.xml"), 3);
        QCOMPARE(changed.files.value("Missions/Start.xml").issues.size(), 1);
        QVERIFY(changed.files.value("Missions/Start.xml").issues.first().message.contains("Missing.xml"));
        QSettings settings(temp.filePath("settings.ini"), QSettings::IniFormat);
        hefw::MainWindow window(settings);
        window.show();
        window.openProject(project.file);
        auto *panel = window.findChild<hefw::GamePanel *>();
        QTRY_COMPARE(panel->topLevelItemCount(), 3);
        auto *mapTabs = window.findChild<hefw::FileTabs *>();
        auto *map = mapTabs->activeMap();
        QVERIFY(map && !map->scene()->items().isEmpty());
        QCOMPARE(window.findChild<QTreeWidget *>("delayedActions")->topLevelItemCount(), 1);
        const auto beforeFold = map->scene()->items().size();
        const auto toggle = map->mapFromScene(QPointF(190, 14));
        QTest::mouseClick(map->viewport(), Qt::LeftButton, {}, toggle);
        QVERIFY(map->scene()->items().size() < beforeFold);
        QTest::mouseClick(map->viewport(), Qt::LeftButton, {}, map->mapFromScene(QPointF(190, 14)));
        QCOMPARE(map->scene()->items().size(), beforeFold);
        map->zoom(70);
        map->fit();
        QCoreApplication::processEvents();
        if (qEnvironmentVariableIsSet("HEFW_SCREENSHOT"))
            QVERIFY(window.grab().save("map.png"));
        auto originalZoom = map->level();
        mapTabs->openTimeline("Missions/Start.xml");
        auto *isolated = mapTabs->activeMap();
        QVERIFY(isolated && isolated != map);
        isolated->zoom(120);
        QCOMPARE(map->level(), originalZoom);
        mapTabs->closeCurrent();
        mapTabs->showMap();
        QCOMPARE(mapTabs->activeMap(), map);
        for (auto *item : map->scene()->items()) {
            if (item->data(0).toString() == "events.xml" && item->data(1).toInt() == int(hefw::FlowKind::Mounted)) {
                const auto point = map->mapFromScene(item->sceneBoundingRect().center());
                QTest::mouseDClick(map->viewport(), Qt::LeftButton, {}, point);
                break;
            }
        }
        QVERIFY(!mapTabs->activeMap());
        window.openFile(temp.filePath("events.xml"));
        auto *edit = window.findChild<hefw::ScintillaEditor *>();
        QVERIFY(edit);
        const int start = edit->utf8().indexOf("events.xml");
        QVERIFY(edit->replaceRange(start, start + 10, "broken.xml"));
        auto *tabs = window.findChild<hefw::FileTabs *>();
        QTRY_COMPARE(tabs->errors()->rowCount(), 1);
        QVERIFY(tabs->errors()->item(0, 1)->text().contains("broken.xml"));
        tabs->showError(0);
        QCOMPARE(edit->send(SCI_LINEFROMPOSITION, edit->send(SCI_GETSELECTIONSTART)), 3);
        tabs->undo();
        QTRY_COMPARE(tabs->errors()->rowCount(), 0);
        QVERIFY(edit->replaceRange(0, edit->utf8().size(), "<"));
        QTRY_VERIFY(map->property("stale").toBool());
        QCOMPARE(window.findChild<QTreeWidget *>("delayedActions")->topLevelItemCount(), 1);
        tabs->undo();
        QTRY_VERIFY(!map->property("stale").toBool());
    }

    void tabCommands()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QSettings settings(temp.filePath("settings.ini"), QSettings::IniFormat);
        hefw::MainWindow window(settings);
        window.show();
        auto *tabs = window.findChild<hefw::FileTabs *>();
        auto *stack = tabs->findChild<QStackedWidget *>();
        for (auto name : {"one.txt", "two.txt", "three.txt"}) {
            QFile file(temp.filePath(name));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.close();
            tabs->openFile(file.fileName());
        }
        QCoreApplication::processEvents();
        auto buttons = tabs->findChildren<QToolButton *>("documentTab");
        auto invoke = [&](int index, QString label) {
            bool triggered = false;
            QTimer::singleShot(0, [&] {
                auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
                if (!menu)
                    return;
                if (qEnvironmentVariableIsSet("HEFW_SCREENSHOT") && label == "关闭右侧标签页")
                    menu->grab().save("tab-menu.png");
                menu->close();
                for (auto *action : menu->actions())
                    if (action->text() == label && action->isEnabled()) {
                        triggered = true;
                        action->trigger();
                        break;
                    }
            });
            buttons[index]->customContextMenuRequested(QPoint(1, 1));
            QVERIFY(triggered);
        };
        invoke(1, "关闭右侧标签页");
        QCOMPARE(stack->count(), 3);
        QCOMPARE(stack->widget(1)->property("filePath").toString(), temp.filePath("two.txt"));
        invoke(2, "固定");
        invoke(1, "全部关闭");
        QCOMPARE(stack->count(), 2);
        tabs->openFile(temp.filePath("one.txt"), true);
        tabs->openFile(temp.filePath("two.txt"), true);
        QCOMPARE(stack->count(), 3);
        QTest::keyClick(stack->currentWidget(), Qt::Key_K, Qt::ControlModifier);
        QTest::keyClick(stack->currentWidget(), Qt::Key_Return);
        tabs->openFile(temp.filePath("one.txt"), true);
        QCOMPARE(stack->count(), 4);
    }

    void xmlIncremental()
    {
        using hefw::XmlDocument;
        const QByteArray first = "<r a='1'>\r\n<!--注释--><![CDATA[<raw>]]>中文😀&amp;\r\n</r>";
        const auto doc = XmlDocument::parse(first, {});
        QVERIFY(doc.tree && !doc.incremental);
        QVERIFY(doc.error.message.isEmpty());
        QCOMPARE(doc.styles[first.indexOf("注释")], char(XmlDocument::Comment));
        QCOMPARE(doc.styles[first.indexOf("<raw>")], char(XmlDocument::CData));
        const auto offset = first.indexOf("&amp;");
        QCOMPARE(XmlDocument::byteOffset(first, XmlDocument::utf16Offset(first, offset)), offset);
        auto edited = first;
        edited.replace("中文😀", "中英😁");
        const auto next = XmlDocument::parse(edited, doc);
        QVERIFY(next.tree && next.incremental);
        QCOMPARE(next.styles, XmlDocument::parse(edited, {}).styles);
        QCOMPARE(doc.source, first);
        const auto invalid = XmlDocument::parse(edited.chopped(4) + "</wrong>", next);
        QVERIFY(!invalid.error.message.isEmpty());
        QCOMPARE(invalid.error.line, 3);
        const auto repaired = XmlDocument::parse(edited, invalid);
        QVERIFY(repaired.incremental && repaired.error.message.isEmpty());
    }

    void diagnosticsAndHistory()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QSettings settings(temp.filePath("settings.ini"), QSettings::IniFormat);
        hefw::MainWindow window(settings);
        window.show();
        auto *tabs = window.findChild<hefw::FileTabs *>();
        const QByteArray original("<root>中文😀\r\n</root>");
        for (auto name : {"one.xml", "two.xml"}) {
            QFile file(temp.filePath(name));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(original);
        }
        window.openFile(temp.filePath("one.xml"));
        auto *stack = tabs->findChild<QStackedWidget *>();
        auto *first = qobject_cast<hefw::ScintillaEditor *>(stack->currentWidget());
        QVERIFY(first);
        const int offset = original.lastIndexOf("root");
        QVERIFY(first->replaceRange(offset, offset + 4, "oops"));
        QTRY_COMPARE(tabs->errors()->rowCount(), 1);
        QCOMPARE(first->diagnostic().line, 2);
        QCOMPARE(first->diagnostic().offset, offset);
        QCOMPARE(first->diagnostic().length, 4);
        QVERIFY(tabs->saveCurrent());
        window.openFile(temp.filePath("two.xml"));
        auto *second = qobject_cast<hefw::ScintillaEditor *>(stack->currentWidget());
        QVERIFY(second && second != first);
        second->selectRange(6, 6);
        QInputMethodEvent preedit("pin", {});
        QApplication::sendEvent(second, &preedit);
        QInputMethodEvent commit;
        commit.setCommitString("拼音😀");
        QApplication::sendEvent(second, &commit);
        QVERIFY(second->utf8().contains("拼音😀"));
        tabs->showError(0);
        QCOMPARE(stack->currentWidget(), first);
        QCOMPARE(first->send(SCI_GETSELECTIONSTART), first->diagnostic().offset);
        if (qEnvironmentVariableIsSet("HEFW_SCREENSHOT")) {
            QCoreApplication::processEvents();
            QVERIFY(window.grab().save("diagnostic.png"));
        }
        QTest::keyClick(first, Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(stack->currentWidget(), second);
        QCOMPARE(second->utf8(), original);
        tabs->undo();
        QCOMPARE(stack->currentWidget(), first);
        QCOMPARE(first->utf8(), original);
        QTest::keyClick(first, Qt::Key_Y, Qt::ControlModifier);
        QVERIFY(first->utf8().contains("oops"));
        tabs->redo();
        QVERIFY(second->utf8().contains("拼音😀"));
        tabs->undo();
        tabs->undo();
        QTRY_VERIFY(first->send(SCI_GETFOLDLEVEL, 0) & SC_FOLDLEVELHEADERFLAG);
        QCOMPARE(tabs->errors()->rowCount(), 0);
        QVERIFY(tabs->saveCurrent());
        QFile saved(temp.filePath("one.xml"));
        QVERIFY(saved.open(QIODevice::ReadOnly));
        QCOMPARE(saved.readAll(), original);
    }

    void textAndBinary()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QSettings settings(temp.filePath("settings.ini"), QSettings::IniFormat);
        hefw::MainWindow window(settings);
        window.show();
        auto *tabs = window.findChild<hefw::FileTabs *>();
        QFile file(temp.filePath("mixed.txt"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("a\r\nb\nc");
        file.close();
        window.openFile(file.fileName());
        auto *edit = tabs->findChild<hefw::ScintillaEditor *>();
        QVERIFY(edit);
        edit->send(SCI_DOCUMENTEND);
        edit->sends(SCI_REPLACESEL, 0, "d");
        QVERIFY(tabs->saveCurrent());
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), QByteArray("a\r\nb\ncd"));
        file.close();
        edit->sends(SCI_REPLACESEL, 0, "e");
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("external");
        file.close();
        QTimer::singleShot(0, [] {
            if (auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
                dialog->accept();
        });
        QVERIFY(!tabs->saveCurrent());
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), QByteArray("external"));
        QFile binary(temp.filePath("data.bin"));
        QVERIFY(binary.open(QIODevice::WriteOnly));
        binary.write(QByteArray::fromHex("00ff0180"));
        binary.close();
        window.openFile(binary.fileName());
        auto *hex = tabs->findChild<QStackedWidget *>()->currentWidget()->findChild<QPlainTextEdit *>();
        QVERIFY(hex && hex->isReadOnly());
        QVERIFY(hex->toPlainText().contains("00 ff 01 80"));
    }

    void fileTabs()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QSettings settings(temp.filePath("settings.ini"), QSettings::IniFormat);
        hefw::MainWindow window(settings);
        window.show();
        auto *tabs = window.findChild<hefw::FileTabs *>();
        QVERIFY(tabs);
        const auto path = temp.filePath("入口.xml");
        QFile file(path);
        const QByteArray source = QByteArray::fromHex("efbbbf") + "<test>中文</test>\r\n";
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(source), source.size());
        file.close();
        window.openFile(path);
        window.openFile(path);
        auto *edit = tabs->findChild<hefw::ScintillaEditor *>();
        QVERIFY(edit);
        QCOMPARE(tabs->findChildren<hefw::ScintillaEditor *>().size(), 1);
        edit->send(SCI_DOCUMENTEND);
        edit->sends(SCI_REPLACESEL, 0, "<!-- edited -->");
        QVERIFY(tabs->saveCurrent());
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), source + "<!-- edited -->");
        file.close();
        edit->sends(SCI_REPLACESEL, 0, "x");
        QTimer::singleShot(0, [] {
            if (auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
                dialog->done(QMessageBox::Cancel);
        });
        QVERIFY(!window.close());
        tabs->undo();
        QVERIFY(!edit->isModified());
        QImage image(120, 60, QImage::Format_RGB32);
        image.fill(Qt::blue);
        const auto picture = temp.filePath("image.jpg");
        QVERIFY(image.save(picture));
        QMimeData mime;
        mime.setUrls({QUrl::fromLocalFile(picture)});
        QDragEnterEvent enter(QPointF(2, 2), Qt::CopyAction, &mime, Qt::LeftButton, {});
        QApplication::sendEvent(&window, &enter);
        QVERIFY(enter.isAccepted());
        QDropEvent drop(QPointF(2, 2), Qt::CopyAction, &mime, Qt::LeftButton, {});
        QApplication::sendEvent(&window, &drop);
        QVERIFY(drop.isAccepted());
        auto *stack = tabs->findChild<QStackedWidget *>();
        QCOMPARE(stack->count(), 3);
        QVERIFY(!stack->currentWidget()->findChild<QPlainTextEdit *>());
        QCoreApplication::processEvents();
        auto buttons = tabs->findChildren<QToolButton *>("documentTab");
        QCOMPARE(buttons.size(), 2);
        QVERIFY(buttons[0]->x() > buttons[1]->x());
        for (int i = 0; i < 14; ++i) {
            QFile other(temp.filePath(QString("test%1.txt").arg(i)));
            QVERIFY(other.open(QIODevice::WriteOnly));
            other.close();
            window.openFile(other.fileName());
        }
        QCoreApplication::processEvents();
        auto *more = tabs->findChild<QToolButton *>("allFiles");
        QVERIFY(more && more->isVisible());
        more->menu()->aboutToShow();
        QCOMPARE(more->menu()->actions().size(), 16);
        more->menu()->actions().first()->trigger();
        QCOMPARE(stack->currentWidget(), edit);
        QVERIFY(buttons.first()->isVisible());
        tabs->closeCurrent();
        QCOMPARE(stack->count(), 16);
    }

    void videoPreview()
    {
        const auto path = qEnvironmentVariable("HEFW_TEST_VIDEO");
        if (path.isEmpty())
            QSKIP("Set HEFW_TEST_VIDEO to a local MP4");
        QTemporaryDir temp;
        QSettings settings(temp.filePath("settings.ini"), QSettings::IniFormat);
        hefw::MainWindow window(settings);
        window.show();
        window.openFile(path);
        auto *slider = window.findChild<hefw::FileTabs *>()->findChild<QSlider *>();
        QVERIFY(slider);
        QTRY_VERIFY_WITH_TIMEOUT(slider->maximum() > 0, 4000);
        auto *play = slider->parentWidget()->findChild<QToolButton *>();
        QVERIFY(play);
        play->click();
        QTRY_VERIFY_WITH_TIMEOUT(slider->value() > 0, 4000);
    }

    void projectRoundTrip()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QDir root(temp.path());
        QString name = "信号 & Signal";
        QVERIFY(root.mkdir(name));
        QVERIFY(root.cd(name));
        const auto project = hefw::Project::create(root.path());
        QVERIFY2(project.error.isEmpty(), qPrintable(project.error));
        QCOMPARE(project.file, root.filePath(name + ".hefw"));
        QVERIFY(root.exists("Nodes"));
        for (const auto *path : {"ExtensionInfo.xml", "Missions/Start.xml"}) {
            QFile file(root.filePath(path));
            QVERIFY(file.open(QIODevice::ReadOnly));
            QXmlStreamReader xml(&file);
            QString value;
            while (!xml.atEnd()) {
                xml.readNext();
                if (xml.isStartElement() && xml.name() == u"Name")
                    value = xml.readElementText();
                if (xml.isStartElement() && xml.name() == u"StartingMission")
                    QVERIFY(root.exists(xml.readElementText()));
            }
            QVERIFY(!xml.hasError());
            if (QString(path) == "ExtensionInfo.xml")
                QCOMPARE(value, name);
        }
        QVERIFY(!hefw::Project::create(root.path()).error.isEmpty());
        QCOMPARE(hefw::Project::open(project.file).file, project.file);
        QSettings settings(temp.filePath("settings.ini"), QSettings::IniFormat);
        hefw::MainWindow window(settings);
        window.show();
        window.openProject(project.file);
        auto *tree = window.findChild<QTreeView *>("projectTree");
        QVERIFY(tree);
        QTRY_VERIFY(QFileInfo::exists(root.filePath(".hefw/identities.json")));
        QTRY_COMPARE(tree->model()->rowCount(tree->rootIndex()), 5);
        auto *model = qobject_cast<QFileSystemModel *>(tree->model());
        QVERIFY(model && model->isReadOnly());
        QCOMPARE(model->filePath(tree->rootIndex()), root.path());
        auto missions = model->index(root.filePath("Missions"));
        tree->expand(missions);
        QTRY_COMPARE(model->rowCount(missions), 1);
        const auto start = model->index(0, 0, missions);
        tree->scrollTo(start);
        QTRY_VERIFY(!tree->visualRect(start).isEmpty());
        const auto point = tree->visualRect(start).center();
        QTest::mouseClick(tree->viewport(), Qt::LeftButton, {}, point);
        QTest::mouseDClick(tree->viewport(), Qt::LeftButton, {}, point);
        auto *opened = window.findChild<hefw::ScintillaEditor *>();
        QVERIFY(opened && opened->isVisible());
        QVERIFY(opened->utf8().contains("<mission"));
        window.findChild<hefw::FileTabs *>()->closeCurrent();
        if (qEnvironmentVariableIsSet("HEFW_SCREENSHOT")) {
            QCoreApplication::processEvents();
            QVERIFY(window.grab().save("project.png"));
            window.openFile(root.filePath("ExtensionInfo.xml"));
            window.openFile(root.filePath("Missions/Start.xml"));
            QCoreApplication::processEvents();
            QVERIFY(window.grab().save("files.png"));
        }
        const auto secondDir = temp.filePath("Second");
        QVERIFY(QDir().mkdir(secondDir));
        const auto second = hefw::Project::create(secondDir);
        QVERIFY(second.error.isEmpty());
        window.openProject(second.file);
        auto *secondModel = qobject_cast<QFileSystemModel *>(tree->model());
        QVERIFY(secondModel && secondModel != model);
        QCOMPARE(secondModel->filePath(tree->rootIndex()), secondDir);
        QTRY_VERIFY(QFileInfo::exists(secondDir + "/.hefw/identities.json"));
        QTRY_COMPARE(secondModel->rowCount(tree->rootIndex()), 5);
        auto *close = window.findChild<QAction *>("closeProject");
        QVERIFY(close);
        close->trigger();
        QVERIFY(!tree->model());
    }

    void nonDestructiveImport()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QVERIFY(!hefw::Project::importExtension(temp.path()).error.isEmpty());
        QFile entry(temp.filePath("ExtensionInfo.xml"));
        const QByteArray source("<!-- original -->\r\n<unfinished>");
        QVERIFY(entry.open(QIODevice::WriteOnly));
        QCOMPARE(entry.write(source), source.size());
        entry.close();
        QVERIFY(!hefw::Project::create(temp.path()).error.isEmpty());
        const auto imported = hefw::Project::importExtension(temp.path());
        QVERIFY2(imported.error.isEmpty(), qPrintable(imported.error));
        QVERIFY(!hefw::Project::importExtension(temp.path()).error.isEmpty());
        QCOMPARE(hefw::Project::open(imported.file).file, imported.file);
        QVERIFY(entry.open(QIODevice::ReadOnly));
        QCOMPARE(entry.readAll(), source);
        QCOMPARE(QDir(temp.path()).entryList(QDir::Files).size(), 2);
        QFile config(imported.file);
        for (const QByteArray data : {"{", R"({"version":1})",
                                      R"({"version":1,"target":"unknown"})",
                                      R"({"version":2,"target":"vanilla"})"}) {
            QVERIFY(config.open(QIODevice::WriteOnly | QIODevice::Truncate));
            QCOMPARE(config.write(data), data.size());
            config.close();
            QVERIFY(!hefw::Project::open(imported.file).error.isEmpty());
        }
    }

    void workspaceSizing()
    {
        using namespace hefw;
        QTemporaryDir dir;
        QSettings settings(dir.filePath("layout.ini"),QSettings::IniFormat);
        MainWindow window(settings);
        window.show();
        auto *tabs = window.findChild<FileTabs *>();
        auto *project = window.findChild<QDockWidget *>("project");
        auto *details = window.findChild<QDockWidget *>("inspector");
        auto *state = window.findChild<QDockWidget *>("state");
        auto *output = window.findChild<QDockWidget *>("output");
        auto *start = window.findChild<QPushButton *>("startOpen");
        QTRY_VERIFY(start && start->isVisible());
        start->setFocus();
        QTest::keyClick(start,Qt::Key_Tab);
        QCOMPARE(window.focusWidget(),window.findChild<QPushButton *>("startCreate"));
        const auto path = dir.filePath(QString(76,'L') + "测试长文件名_StartupActions.xml");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("<ConditionalActions><Instantly/></ConditionalActions>");
        file.close();
        window.openFile(path);
        auto *editor = tabs->findChild<ScintillaEditor *>();
        QVERIFY(editor && !start->isVisible());
        QVERIFY(editor->replaceRange(0,0,"<!-- test -->\n"));
        editor->selectRange(5,9);
        auto *location = window.findChild<QLabel *>("location");
        QVERIFY(location->toolTip().contains("StartupActions.xml"));
        for (int w : {1200,980,979,780,779,640,1440}) {
            window.resize(w,w==640 ? 440 : 760);
            QTest::qWait(45);
            QCOMPARE(window.width(),w);
            QCOMPARE(project->isVisible(),w>=980);
            QCOMPARE(details->isVisible(),w>=780);
            QCOMPARE(state->isVisible(),w>=780);
            QCOMPARE(output->isVisible(),w!=640);
            QVERIFY(tabs->width()>=400);
            QCOMPARE(editor->send(SCI_GETSELECTIONSTART),5);
            QCOMPARE(editor->send(SCI_GETSELECTIONEND),9);
            QVERIFY(editor->isModified() && editor->isVisible());
            if (qEnvironmentVariableIsSet("HEFW_SCREENSHOT") && (w==640 || w==980 || w==1440))
                QVERIFY(window.grab().save(QString("layout-%1.png").arg(w)));
        }
        output->hide();
        window.resize(720,480);
        QTRY_VERIFY(!details->isVisible());
        details->toggleViewAction()->trigger();
        QTRY_VERIFY(details->isVisible());
        window.resize(1280,800);
        QTRY_VERIFY(project->isVisible());
        QVERIFY(!output->isVisible());
        window.findChild<QAction *>("resetLayout")->trigger();
        QTRY_VERIFY(output->isVisible());
        tabs->setSplit(true);
        auto *split = tabs->findChild<QSplitter *>();
        split->setSizes({210,420});
        QCoreApplication::processEvents();
        QVERIFY(split->sizes().at(0)>0 && split->sizes().at(1)>split->sizes().at(0));
        QCOMPARE(editor->send(SCI_GETSELECTIONEND),9);
    }

    void controls()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QSettings settings(dir.filePath("workspace.ini"), QSettings::IniFormat);
        hefw::MainWindow window(settings);
        window.show();
        QCoreApplication::processEvents();
        if (qEnvironmentVariableIsSet("HEFW_SCREENSHOT"))
            QVERIFY(window.grab().save("window.png"));
        auto *output = window.findChild<QDockWidget *>("output");
        QVERIFY(output);
        QVERIFY(output->isHidden());
        output->toggleViewAction()->trigger();
        QTRY_VERIFY(output->isVisible());
        auto *strip = output->titleBarWidget()->findChild<QTabBar *>();
        auto *tabs = qobject_cast<QTabWidget *>(output->widget());
        QVERIFY(strip && tabs);
        QTest::mouseClick(strip, Qt::LeftButton, {}, strip->tabRect(1).center());
        QCOMPARE(tabs->currentIndex(), 1);
        auto *view = window.findChild<hefw::FileTabs *>()->activeMap();
        QVERIFY(view);
        auto *zoom = window.findChild<QAction *>("zoomIn");
        QVERIFY(zoom);
        zoom->trigger();
        QCOMPARE(view->transform().m11(), 1.1);
    }

    void layoutRoundTrip()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("workspace.ini");
        const auto projectRoot = dir.filePath("Project");
        QVERIFY(QDir().mkpath(projectRoot));
        const auto source = hefw::Project::create(projectRoot);
        QVERIFY(source.error.isEmpty());
        {
            QSettings settings(path, QSettings::IniFormat);
            hefw::MainWindow window(settings);
            window.show();
            window.openProject(source.file);
            QCOMPARE(window.findChildren<QDockWidget *>().size(), 4);
            auto *project = window.findChild<QDockWidget *>("project");
            auto *output = window.findChild<QDockWidget *>("output");
            QVERIFY(project && output);
            QCOMPARE(window.dockWidgetArea(project), Qt::LeftDockWidgetArea);
            QVERIFY(output->isVisible());
            output->hide();
            project->setFloating(true);
            QVERIFY(window.close());
            QCOMPARE(settings.status(), QSettings::NoError);
        }
        QSettings settings(path, QSettings::IniFormat);
        hefw::MainWindow window(settings);
        window.show();
        auto *project = window.findChild<QDockWidget *>("project");
        auto *output = window.findChild<QDockWidget *>("output");
        QVERIFY(project && output);
        window.openProject(source.file);
        QVERIFY(project->isFloating());
        QVERIFY(output->isHidden());
        auto *reset = window.findChild<QAction *>("resetLayout");
        QVERIFY(reset);
        reset->trigger();
        QVERIFY(!project->isFloating());
        QCOMPARE(window.dockWidgetArea(project), Qt::LeftDockWidgetArea);
        QVERIFY(output->isVisible());
    }
};

QTEST_MAIN(WindowTest)
#include "WindowTest.moc"
