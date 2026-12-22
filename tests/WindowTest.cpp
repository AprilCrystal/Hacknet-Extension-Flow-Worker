#include "ui/MainWindow.h"
#include "preview/PreviewPanel.h"
#include <QCheckBox>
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
#include <QListWidget>
#include <QAbstractButton>
#include "ui/EntryDialog.h"
#include "ui/ProjectDialog.h"
#include "ui/FlowEditor.h"
#include "ui/ManagerPage.h"
#include <QRandomGenerator>
#include "layout/FlowLayout.h"
#include "preview/GamePage.h"
#include "preview/NetLayout.h"
#include "preview/NetMapView.h"
#include "preview/SimulationHost.h"
#include "ui/FieldEdit.h"
#include "canvas/GroupStage.h"
#include <QInputDialog>
#include <QScrollBar>
#include "terminal/Screen.h"
#include "ui/TerminalPanel.h"
#include "ui/DeleteDialog.h"
#include "gametest/GameTest.h"
#include "ui/GameTestDialog.h"
#include "ui/GameTestPanel.h"
#include <QClipboard>
#include "xml/XmlFormat.h"
#include "ui/Language.h"
#include <QDirIterator>
#include <QRegularExpression>
#include <QScopeGuard>
#include "ui/Theme.h"
#include <QTabBar>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>
#include <QSignalSpy>
#include <QThread>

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

    void diagnosticParity()
    {
        using namespace hefw;
        QTemporaryDir src;
        QVERIFY(Project::create(src.path()).error.isEmpty());
        auto put = [&](QString path,QByteArray bytes) {
            QFile f(src.filePath(path));
            QVERIFY(QDir().mkpath(QFileInfo(f).absolutePath()));
            QVERIFY(f.open(QIODevice::WriteOnly));
            QCOMPARE(f.write(bytes),bytes.size());
        };
        const QByteArray boot = "<ConditionalActions><Instantly>%1</Instantly></ConditionalActions>";
        auto actions = [&](QByteArray body) { return QByteArray(boot).replace("%1",body); };
        put("ExtensionInfo.xml","<HacknetExtension><Name>Demo</Name><StartingMission>NONE</StartingMission>"
            "<StartingActions>Boot.xml</StartingActions></HacknetExtension>");
        put("Nodes/a.xml","<Computer id='a' ip='1.1.1.1' name='A' security='1'/>");
        put("Missions/m.xml","<mission><goals/><nextMission>NONE</nextMission><email><sender/><subject/><body/><attachments/></email></mission>");
        // 只在源项目中声明的 Mod 动作。
        put(".hefw/definitions/mod.json",R"({"table":"actions","version":"1","entries":[)"
            R"({"tag":"ModAction","template":"ModAction","attributes":{"Power":"number"},"required":["Power"]}]})");
        struct Case { QByteArray body; QString code; bool error; };
        const QList<Case> cases{
            {"<SaveGame/>",{},false},
            {"<SaveGame Delay='soon'/>","delay.invalid",true},
            {"<AddConditionalActions Filepath='../out.xml'/>","reference.outside",true},
            {"<AddConditionalActions Filepath='Nodes/a.xml'/>","reference.type",true},
            {"<AddConditionalActions Filepath='gone.xml'/>","reference.missing",false},
            {"<Unknown/>","action.unknown",false},
            {"<ModAction/>","attribute.missing",false},
            {"<SaveGame>","xml.syntax",true}};
        for (const auto &c : cases) {
            QTemporaryDir out;
            put("Boot.xml",actions(c.body));
            const auto edited = VanillaAdapter::scan(src.path(),{}).findings();
            const auto staged = Publication::prepare(src.path(),out.path(),false);
            QVERIFY2(staged.error.isEmpty(),qPrintable(staged.error));
            QCOMPARE(staged.findings.size(),edited.size());
            for (int i=0;i<edited.size();++i) QVERIFY(staged.findings.at(i) == edited.at(i));
            bool found = c.code.isEmpty();
            for (const auto &r : edited)
                if (r.path == "Boot.xml" && r.code == c.code) {
                    found = true;
                    QCOMPARE(r.error(),c.error);
                }
            QVERIFY2(found,qPrintable(c.code));
            QCOMPARE(!staged.errors.isEmpty(),c.error);
            for (const auto &entry : staged.manifest) QVERIFY(!entry.path.startsWith(".hefw"));
        }
        // 清单区分已检查、仅复制和未能检查。
        put("Boot.xml",actions("<AddConditionalActions Filepath='big.xml'/>"));
        put("big.xml",QByteArray(16*1024*1024+1,' '));
        put("bad.xml","<ConditionalActions>\xff\xfe\xfa</ConditionalActions>");
        put("odd.xml","<Whatever/>");
        put("art.png","png");
        QTemporaryDir out;
        const auto staged = Publication::prepare(src.path(),out.path(),false);
        QMap<QString,Publication::Entry> manifest;
        for (const auto &entry : staged.manifest) manifest.insert(entry.path,entry);
        QCOMPARE(manifest.size(),staged.files.size());
        using E = Publication::Entry;
        QCOMPARE(manifest["Boot.xml"].state,E::Checked);
        QCOMPARE(manifest["big.xml"].state,E::Unread);
        QVERIFY(!manifest["big.xml"].note.isEmpty());
        QCOMPARE(manifest["bad.xml"].state,E::Unread);
        QCOMPARE(manifest["odd.xml"].state,E::Copied);
        QVERIFY(!manifest["odd.xml"].note.isEmpty());
        QCOMPARE(manifest["art.png"].state,E::Copied);
        QVERIFY(staged.errors.isEmpty());
        QVERIFY(std::any_of(staged.findings.begin(),staged.findings.end(),[](const auto &r) {
            return r.path == "Boot.xml" && r.code == "reference.unchecked"; }));
    }

    void commentOwnership()
    {
        using namespace hefw;
        QTemporaryDir dir;
        auto check = [&](QByteArray source,int item,QByteArray expected) {
            QFile f(dir.filePath("A.xml"));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(source);
            f.close();
            const auto index = VanillaAdapter::scan(dir.path(),{});
            const auto change = EditService(index).transfer({{"A.xml",item}},{},-1,false);
            QVERIFY2(change.error.isEmpty(),qPrintable(change.error));
            QCOMPARE(change.replacements["A.xml"].toUtf8(),expected);
        };
        const QByteArray head = "<ConditionalActions>\r\n<Instantly>\r\n", tail = "</Instantly>\r\n</ConditionalActions>";
        // 紧贴的连续注释随条目移除。
        check(head + "<!-- 一 -->\r\n<!-- 二 -->\r\n<SaveGame/>\r\n" + tail,2,head + tail);
        // 隔空行的整组说明留下。
        check(head + "<!-- 整组 -->\r\n\r\n<!-- 一 -->\r\n<SaveGame/>\r\n" + tail,2,head + "<!-- 整组 -->\r\n\r\n" + tail);
        // 上一条目同行末尾的注释不跟下一条目走。
        check(head + "<SaveGame/> <!-- 上一条 -->\r\n<HideAllNodes/>\r\n" + tail,3,head + "<SaveGame/> <!-- 上一条 -->\r\n" + tail);
        check(head + "<SaveGame/><!-- 同行 --><HideAllNodes/>\r\n" + tail,3,head + "<SaveGame/>\r\n" + tail);
    }

    void sourceLocation()
    {
        using namespace hefw;
        QTemporaryDir dir;
        auto put = [&](QString path,QByteArray bytes) {
            QFile f(dir.filePath(path));
            QVERIFY(QDir().mkpath(QFileInfo(f).absolutePath()));
            QVERIFY(f.open(QIODevice::WriteOnly));
            QCOMPARE(f.write(bytes),bytes.size());
        };
        // One.xml 与 Two.xml 都调用 Shared.xml，末尾任务的结束命令带延迟动作。
        put("ExtensionInfo.xml","<HacknetExtension><Name>Demo</Name><StartingMission>Missions/A.xml</StartingMission>"
            "<StartingActions>NONE</StartingActions></HacknetExtension>");
        auto mission = [](QByteArray start,QByteArray end,QByteArray next) {
            return "<mission><goals/><missionStart>loadConditionalActions:" + start + "</missionStart><missionEnd>loadConditionalActions:"
                + end + "</missionEnd><nextMission>" + next + "</nextMission><email><sender/><subject/><body/><attachments/></email></mission>";
        };
        put("Missions/A.xml",mission("One.xml","One.xml","Missions/B.xml"));
        put("Missions/B.xml",mission("Two.xml","End.xml","NONE"));
        put("One.xml","<ConditionalActions><Instantly><AddConditionalActions Filepath='Shared.xml'/></Instantly></ConditionalActions>");
        put("Two.xml","<ConditionalActions><Instantly><AddConditionalActions Filepath='Shared.xml'/></Instantly></ConditionalActions>");
        put("Shared.xml","<ConditionalActions><Instantly><SaveGame/><HideAllNodes/></Instantly><OnConnect target='x'><SaveGame/></OnConnect></ConditionalActions>");
        put("End.xml","<ConditionalActions><Instantly><SaveGame Delay='2'/><HideAllNodes Delay='5'/><SaveGame/></Instantly></ConditionalActions>");
        QSettings settings(dir.filePath("ui.ini"),QSettings::IniFormat);
        MainWindow window(settings);
        window.resize(1200,800);
        window.show();
        const auto project = Project::importExtension(dir.path());
        QVERIFY2(project.error.isEmpty(), qPrintable(project.error));
        window.openProject(project.file);
        auto *tabs = window.findChild<FileTabs *>();
        auto *map = tabs->activeMap();
        QTRY_COMPARE(map->model().sections.size(),3);
        const auto &sections = map->model().sections;

        // 顺序号按条件各自编号，单个动作不标。
        const ElementRef save{"Shared.xml",2}, hide{"Shared.xml",3}, only{"Shared.xml",5};
        auto places = map->places(save);
        QCOMPARE(places.size(),3);
        auto nodeAt = [&](const MapView::Place &p) {
            for (const auto &s : sections) if (s.path == p.section) return s.nodes.at(p.node);
            return FlowNode{};
        };
        QCOMPARE(nodeAt(places.first()).order,1);
        QCOMPARE(nodeAt(map->places(hide).first()).order,2);
        QCOMPARE(nodeAt(map->places(only).first()).order,0);

        // 终点为结束命令触发的最后一个延迟动作，只标末尾任务。
        QStringList finish;
        for (const auto &s : sections)
            for (const auto &n : s.nodes)
                if (n.finish) finish << s.path + "|" + n.title + "|" + QString::number(n.seconds) + "|" + QString::number(n.order);
        QCOMPARE(finish,QStringList{"Missions/B.xml|HideAllNodes|5|2"});
        Simulation sim;
        sim.reset(tabs->index());
        sim.complete();
        QCOMPARE(sim.mission,"Missions/B.xml");
        QCOMPARE(sim.finished,-1.);
        sim.complete();
        QCOMPARE(sim.finished,-1.);
        sim.advance();
        QCOMPARE(sim.finished,-1.);
        sim.advance();
        QCOMPARE(sim.finished,5.);

        // 没有当前调用链时无法判断，全部标出。
        QCOMPARE(map->preferred(places),-1);
        QCOMPARE(map->highlight(save),3);
        // 当前调用链在任务 B 时，只取 B 中的一处。
        map->focusNode("Missions/B.xml",1);
        places = map->places(save);
        const int chosen = map->preferred(places);
        QVERIFY(chosen >= 0);
        QCOMPARE(places.at(chosen).section,"Missions/B.xml");
        QCOMPARE(map->highlight(save),0);
        QCOMPARE(map->scene()->selectedItems().size(),1);
        // 同一任务内两处调用，仍由用户选择。
        map->setAnchor({"Missions/A.xml",{}});
        QCOMPARE(map->preferred(places),-1);

        // 收起目标后从源码定位会展开，多处展示时弹出选择。
        tabs->locate(save);
        QVERIFY(tabs->currentEditor());
        QCOMPARE(tabs->elementAt(tabs->currentEditor()).id,2);
        map->setAnchor({});
        bool listed = false;
        QTimer::singleShot(50,this,[&] {
            auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
            QVERIFY(menu);
            QCOMPARE(menu->actions().size(),3);
            QVERIFY(menu->actions().last()->text().contains("Two.xml"));
            listed = true;
            menu->setActiveAction(menu->actions().last());
            QTest::keyClick(menu,Qt::Key_Return);
        });
        window.findChild<QAction *>("locateInFlow")->trigger();
        QVERIFY(listed);
        QVERIFY(tabs->activeMap() == map);
        QCOMPARE(map->anchor().first,"Missions/B.xml");
        // 子字段没有节点时取所属条目，且沿用刚选中的调用链。
        tabs->locate(save);
        window.findChild<QAction *>("locateInFlow")->trigger();
        QVERIFY(tabs->activeMap() == map);
    }

    void layoutIdentity()
    {
        using namespace hefw;
        QTemporaryDir dir;
        const auto project = Project::create(dir.path());
        auto put = [&](QString path,QByteArray bytes) {
            QFile f(dir.filePath(path));
            QVERIFY(QDir().mkpath(QFileInfo(f).absolutePath()));
            QVERIFY(f.open(QIODevice::WriteOnly));
            QCOMPARE(f.write(bytes),bytes.size());
        };
        put("ExtensionInfo.xml","<HacknetExtension><Name>Demo</Name><StartingMission>Missions/A.xml</StartingMission></HacknetExtension>");
        put("Missions/A.xml","<mission><goals/><missionStart>loadConditionalActions:Main.xml</missionStart><nextMission>NONE</nextMission></mission>");
        const QByteArray head = "<ConditionalActions>\n<Instantly>\n", tail = "</Instantly>\n</ConditionalActions>";
        const QByteArray a = "<AddConditionalActions Filepath='Shared.xml'/>\n", b = "<AddConditionalActions Delay='2' Filepath='Shared.xml'/>\n";
        put("Main.xml",head + a + b + tail);
        put("Other.xml",head + tail);
        put("Shared.xml",head + "<SaveGame/>\n<HideAllNodes/>\n" + tail);
        QSettings settings(dir.filePath("ui.ini"),QSettings::IniFormat);
        auto window = std::make_unique<MainWindow>(settings);
        window->show();
        window->openProject(project.file);
        auto *tabs = window->findChild<FileTabs *>();
        auto *map = tabs->activeMap();
        auto hides = [&](const FlowLayout &flow) {
            QList<FlowNode> result;
            for (const auto &s : flow.sections)
                for (const auto &n : s.nodes)
                    if (n.title == "HideAllNodes") result << n;
            return result;
        };
        QTRY_COMPARE(hides(map->model()).size(),2);
        auto nodes = hides(map->model());
        QVERIFY(nodes[0].viewId != nodes[1].viewId);
        // 只给第二次调用命名，另存一个旧版编号的分组，验证升级。
        const auto second = nodes[1].viewId;
        auto next = tabs->workspace();
        next["groups"] = QJsonObject{{nodes[1].priorId,"第二次"}};
        QVERIFY(tabs->saveWorkspace(next));
        QCOMPARE(tabs->workspace()["groups"].toObject().keys(),QStringList{second});
        QVERIFY(tabs->workspace()["anchors"].toObject().contains(second));
        auto named = [&] {
            QStringList found;
            const auto &flow = tabs->findChild<QStackedWidget *>()->widget(0);
            for (const auto &s : qobject_cast<MapView *>(flow)->model().sections)
                for (int i=0;i<s.nodes.size();++i)
                    if (s.nodes.at(i).group >= 0 && s.groupNames.at(s.nodes.at(i).group) == "第二次")
                        found << s.nodes.at(i).title + "@" + QString::number(s.chain(i).size());
            return found;
        };
        QCOMPARE(named().size(),1);
        EditService service(tabs->index());
        // 前面插入第三次调用，再交换两次调用的顺序，命名仍跟随原来那次。
        auto follows = [&] {
            const auto &flow = qobject_cast<MapView *>(tabs->findChild<QStackedWidget *>()->widget(0))->model();
            for (const auto &s : flow.sections)
                for (int i=0;i<s.nodes.size();++i)
                    if (s.nodes.at(i).key == second)
                        for (int at=i;at>0;at=s.parents().at(at))
                            if (s.nodes.at(at).kind == FlowKind::Trigger) return s.nodes.at(at).seconds >= 0 && s.nodes.at(at).title == "AddConditionalActions";
            return false;
        };
        QVERIFY(follows());
        QVERIFY(tabs->applyChange(service.transfer({},{"Main.xml",1},2,true,"<AddConditionalActions Filepath=\"Shared.xml\"/>")).isEmpty());
        QTRY_COMPARE(hides(map->model()).size(),3);
        QVERIFY(follows());
        QCOMPARE(tabs->workspace()["groups"].toObject().keys(),QStringList{second});
        QVERIFY(tabs->applyChange(service.transfer({{"Main.xml",4}},{"Main.xml",1},2,false)).isEmpty());
        QTRY_COMPARE(service.element({"Main.xml",2})->delay,2.);
        QVERIFY(follows());

        // 移到另一个文件后调用链整体改变，布局跟随，撤销后回到原处。
        QVERIFY(tabs->applyChange(service.connectTo({"Missions/A.xml",2},"Main.xml")).isEmpty());
        QVERIFY(tabs->saveAll());
        QTRY_VERIFY(service.element({"Main.xml",2}));
        QVERIFY(tabs->applyChange(service.transfer({},{"Main.xml",1},-1,true,"<AddConditionalActions Filepath=\"Other.xml\"/>")).isEmpty());
        QTRY_VERIFY(service.element({"Main.xml",5}));
        QTRY_COMPARE(service.element({"Main.xml",5})->target,"Other.xml");
        QVERIFY(tabs->saveAll());
        QFile layout(dir.filePath(".hefw/layout.json"));
        auto onDisk = [&] {
            if (!layout.open(QIODevice::ReadOnly)) return QStringList{};
            const auto keys = QJsonDocument::fromJson(layout.readAll()).object()["groups"].toObject().keys();
            layout.close();
            return keys;
        };
        QTRY_COMPARE(onDisk(),QStringList{second});
        QVERIFY(tabs->applyChange(service.transfer({{"Main.xml",2}},{"Other.xml",1},-1,false)).isEmpty());
        QTRY_VERIFY(service.element({"Other.xml",2}));
        QTRY_VERIFY(tabs->workspace()["groups"].toObject().keys() != QStringList{second});
        QCOMPARE(named().size(),1);
        // 源码未保存时，磁盘上的布局仍与磁盘上的源码一致。
        QCOMPARE(onDisk(),QStringList{second});
        const auto moved = tabs->workspace()["groups"].toObject().keys();
        QVERIFY(tabs->saveAll());
        QTRY_COMPARE(onDisk(),moved);

        // 关闭相关标签后仍能撤销，源码与布局一起恢复。
        while (!tabs->activeMap()) tabs->closeCurrent();
        tabs->navigate(dir.filePath("Main.xml"),1);
        tabs->closeCurrent();
        tabs->navigate(dir.filePath("Other.xml"),1);
        tabs->closeCurrent();
        tabs->undo();
        QTRY_COMPARE(service.element({"Main.xml",2})->delay,2.);
        QTRY_COMPARE(tabs->workspace()["groups"].toObject().keys(),QStringList{second});
        QVERIFY(follows());
        QVERIFY(tabs->saveAll());
        QTRY_COMPARE(onDisk(),QStringList{second});
        // 重新打开后仍然一致。
        window.reset();
        window = std::make_unique<MainWindow>(settings);
        window->show();
        window->openProject(project.file);
        tabs = window->findChild<FileTabs *>();
        QTRY_COMPARE(named().size(),1);
        QVERIFY(follows());
    }

    void parkedHistoryConflict()
    {
        using namespace hefw;
        QTemporaryDir dir;
        const auto project = Project::create(dir.path());
        const QByteArray body = "<ConditionalActions><Instantly><SaveGame/></Instantly></ConditionalActions>";
        auto put = [&](QString path,QByteArray bytes) {
            QFile f(dir.filePath(path));
            QVERIFY(f.open(QIODevice::WriteOnly));
            QCOMPARE(f.write(bytes),bytes.size());
        };
        put("A.xml",body);
        put("B.xml",body);
        QSettings settings(dir.filePath("ui.ini"),QSettings::IniFormat);
        MainWindow window(settings);
        window.show();
        window.openProject(project.file);
        auto *tabs = window.findChild<FileTabs *>();
        EditService service(tabs->index());
        QTRY_VERIFY(service.element({"B.xml",2}));
        QVERIFY(tabs->applyChange(service.transfer({{"A.xml",2}},{"B.xml",1},-1,false)).isEmpty());
        QVERIFY(tabs->saveAll());
        tabs->navigate(dir.filePath("A.xml"),1);
        tabs->closeCurrent();
        // 关闭期间被外部修改，撤销必须拒绝，两份文件都不能动。
        const QByteArray outside = "<ConditionalActions><!-- 外部 --></ConditionalActions>";
        put("A.xml",outside);
        const auto before = tabs->buffers()["b.xml"];
        bool warned = false;
        QTimer::singleShot(50,this,[&] {
            if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) { warned = true; box->accept(); }
        });
        tabs->undo();
        QVERIFY(warned);
        QCOMPARE(tabs->buffers()["b.xml"],before);
        QFile f(dir.filePath("A.xml"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(),outside);
    }

    void connectionFields()
    {
        using namespace hefw;
        QTemporaryDir dir;
        auto put = [&](QString path,QByteArray bytes) {
            QFile f(dir.filePath(path));
            QVERIFY(QDir().mkpath(QFileInfo(f).absolutePath()));
            QVERIFY(f.open(QIODevice::WriteOnly));
            QCOMPARE(f.write(bytes),bytes.size());
        };
        put("ExtensionInfo.xml","<HacknetExtension><Name>T</Name><StartingMission>NONE</StartingMission><StartingActions>NONE</StartingActions>"
            "<ActionsToRunOnSequencerStart>Actions/Seq.xml</ActionsToRunOnSequencerStart><SequencerFlagRequiredForStart>ready</SequencerFlagRequiredForStart></HacknetExtension>");
        put("Actions/Seq.xml","<ConditionalActions><Instantly><CopyAsset SourceComp='a' DestComp='a'/><SaveGame Delay='2'/><SwitchToTheme ThemePathOrName='Themes\\T.xml'/></Instantly></ConditionalActions>");
        put("Nodes/A.xml","<Computer id='a'/>");
        put("Nodes/B.xml","<Computer id='b&amp;c'/>");
        put("Themes/T.xml","<CustomTheme/>");
        const auto index = VanillaAdapter::scan(dir.path(),{});
        EditService service(index);
        const ElementRef copy{"Actions/Seq.xml",2}, theme{"Actions/Seq.xml",4};
        QCOMPARE(service.connectFields(copy,"Nodes/B.xml"),(QStringList{"DestComp","SourceComp"}));
        QCOMPARE(service.connectFields({"Actions/Seq.xml",3},"Nodes/B.xml"),QStringList{"DelayHost"});
        const auto source = service.connectTo(copy,"Nodes/B.xml","SourceComp");
        QVERIFY2(source.error.isEmpty(),qPrintable(source.error));
        QVERIFY(source.replacements.value("Actions/Seq.xml").contains("SourceComp='b&amp;c' DestComp='a'"));
        QVERIFY(!service.connectTo(copy,"Nodes/B.xml","TargetComp").error.isEmpty());
        QVERIFY(!service.connectTo(copy,"Themes/T.xml","DestComp").error.isEmpty());
        QVERIFY(service.connectTo(theme,"Themes/T.xml","ThemePathOrName").replacements.value("Actions/Seq.xml").contains("'Themes/T.xml'"));

        // 改写引用时保留反斜杠写法。
        const auto found = service.mentions("Themes/T.xml","Skins/T.xml");
        QCOMPARE(found.size(),1);
        QCOMPARE(found.first().after,"Skins\\T.xml");

        // Sequencer 入口单独成组，条件写在节点上，组内时间从启动时算起。
        const auto flow = FlowLayout::build(index);
        const auto &nodes = flow.sections.first().nodes;
        const auto at = std::find_if(nodes.cbegin(),nodes.cend(),[](const auto &n) { return n.title == "Sequencer 启动"; });
        QVERIFY(at != nodes.cend());
        QVERIFY(at->detail.contains("ready"));
        const auto save = std::find_if(nodes.cbegin(),nodes.cend(),[](const auto &n) { return n.title == "SaveGame" && n.kind == FlowKind::Trigger; });
        QVERIFY(save != nodes.cend());
        QCOMPARE(save->group,at->group);
        QCOMPARE(save->seconds,2.);
    }

    void publishGenerated()
    {
        using namespace hefw;
        QTemporaryDir dir, out;
        const auto project = Project::create(dir.path());
        for (const auto &path : {"report.txt","warnings.txt","Web/Cache/HN_OS_WebCache.html","Docs/report.txt"}) {
            QVERIFY(QDir(dir.path()).mkpath(QFileInfo(path).path()));
            QFile f(dir.filePath(path));
            QVERIFY(f.open(QIODevice::WriteOnly) && f.write("log") == 3);
        }
        auto copy = Publication::prepare(dir.path(),out.path(),false);
        QVERIFY2(copy.error.isEmpty(),qPrintable(copy.error));
        QStringList logs;
        for (const auto &e : copy.manifest) if (e.state == Publication::Entry::Generated) logs << e.path;
        logs.sort();
        QCOMPARE(logs,(QStringList{"Web/Cache/HN_OS_WebCache.html","report.txt","warnings.txt"}));
        QVERIFY(!copy.commit(true,{"ExtensionInfo.xml"}).isEmpty());
        QVERIFY(copy.commit(true,{"report.txt","Web/Cache/HN_OS_WebCache.html"}).isEmpty());
        const QDir dest(copy.destination);
        QVERIFY(!dest.exists("report.txt") && !dest.exists("Web/Cache/HN_OS_WebCache.html"));
        QVERIFY(dest.exists("warnings.txt") && dest.exists("Docs/report.txt") && dest.exists("ExtensionInfo.xml"));
        QVERIFY(QFileInfo::exists(dir.filePath("report.txt")));
    }

    static void watchUnexpectedDialogs(QTimer &timer)
    {
        QObject::connect(&timer, &QTimer::timeout, [] {
            auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            if (!box) return;
            const auto message = box->windowTitle() + ": " + box->text();
            box->reject();
            QFAIL(qPrintable(message));
        });
        timer.start(250);
    }

    void deleteResources()
    {
        QTimer watchdog;
        watchUnexpectedDialogs(watchdog);
        using namespace hefw;
        QTemporaryDir dir;
        // 使用 XDG 的平台把回收站放在同一个临时目录中。
        const auto old = qgetenv("XDG_DATA_HOME");
        qputenv("XDG_DATA_HOME",QFile::encodeName(dir.filePath("trash")));
        const auto restore = qScopeGuard([&] { old.isEmpty() ? qunsetenv("XDG_DATA_HOME") : qputenv("XDG_DATA_HOME",old); });
        QVERIFY(QDir(dir.path()).mkpath("trash") && QDir(dir.path()).mkpath("game"));
        const auto project = Project::create(dir.filePath("game"));
        auto put = [&](QString path,QByteArray bytes) {
            QFile f(dir.filePath("game/" + path));
            QVERIFY(QDir().mkpath(QFileInfo(f).absolutePath()));
            QVERIFY(f.open(QIODevice::WriteOnly));
            QCOMPARE(f.write(bytes),bytes.size());
        };
        auto read = [&](QString path) {
            QFile f(dir.filePath("game/" + path));
            return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray("missing");
        };
        const QByteArray mission = "<mission><goals/><nextMission>Missions/Two.xml</nextMission>"
            "<branchMissions><branch>Missions/Two.xml</branch></branchMissions>"
            "<email><sender>K</sender><subject>S</subject><body/><attachments/></email></mission>";
        const QByteArray calls = "<ConditionalActions>\r\n  <Instantly>\r\n    <SaveGame/>\r\n    <!-- next -->\r\n"
            "    <LoadMission MissionName=\"Missions/Two.xml\"/>\r\n  </Instantly>\r\n</ConditionalActions>";
        const QByteArray two = "<mission><goals/><nextMission>NONE</nextMission><email><sender>K</sender><subject>Two</subject><body/><attachments/></email></mission>";
        put("Missions/One.xml",mission);
        put("Missions/Two.xml",two);
        put("Actions/Calls.xml",calls);
        QSettings settings(dir.filePath("ui.ini"),QSettings::IniFormat);
        MainWindow window(settings);
        window.show();
        window.openProject(project.file);
        auto *tabs = window.findChild<FileTabs *>();
        QTRY_VERIFY(tabs->index().files.contains("Actions/Calls.xml") && !tabs->index().files["Actions/Calls.xml"].uuid.isEmpty());
        auto refTo = [&](const QString &path, const QString &tag) {
            for (const auto &e : tabs->index().files.value(path).elements) if (e.tag == tag) return ElementRef{path,e.ordinal};
            return ElementRef{};
        };
        auto drive = [&](const char *button, int rows) {
            QTimer::singleShot(0,this,[&window,button,rows] {
                auto *dialog = window.findChild<QDialog *>("deleteDialog");
                QVERIFY(dialog);
                const auto close = qScopeGuard([dialog] { dialog->reject(); });
                QCOMPARE(dialog->findChild<QTreeWidget *>("deleteReferences")->topLevelItemCount(),rows);
                if (qEnvironmentVariableIsSet("HEFW_SCREENSHOT")) QVERIFY(dialog->grab().save("delete.png"));
                if (*button) dialog->findChild<QPushButton *>(button)->click();
            });
        };
        // 取消不改变任何内容。
        drive("",3);
        QCOMPARE(DeleteDialog(tabs,"Missions/Two.xml",refTo("Actions/Calls.xml","LoadMission"),&window).choose(),DeleteDialog::Cancelled);
        QCOMPARE(read("Missions/Two.xml"),two);
        drive("deleteDetach",3);
        QCOMPARE(DeleteDialog(tabs,"Missions/Two.xml",refTo("Actions/Calls.xml","LoadMission"),&window).choose(),DeleteDialog::Detach);
        QVERIFY(tabs->dirtyPaths().isEmpty());

        // 只解除一处，其他引用和文件保留。
        for (const auto &item : EditService(tabs->index()).removals("Missions/Two.xml"))
            if (item.ref == refTo("Missions/One.xml","nextMission"))
                QVERIFY(tabs->applyChange(EditService(tabs->index()).detach({item})).isEmpty());
        QTRY_COMPARE(tabs->index().files["Missions/One.xml"].elements.at(refTo("Missions/One.xml","nextMission").id).text,"NONE");
        QVERIFY(tabs->index().files["Missions/One.xml"].source.contains("<branch>Missions/Two.xml</branch>"));
        tabs->undo();
        QTRY_VERIFY(tabs->index().files["Missions/One.xml"].source.contains("<nextMission>Missions/Two.xml"));
        QVERIFY(tabs->saveAll());
        QCOMPARE(read("Missions/One.xml"),mission);

        // 连同全部引用删除，条目的注释一起移走。
        drive("deleteApply",3);
        window.deleteResource(dir.filePath("game/Missions/Two.xml"));
        QVERIFY(!QFileInfo::exists(dir.filePath("game/Missions/Two.xml")));
        QVERIFY(read("Missions/One.xml").contains("<nextMission>NONE</nextMission>"));
        QVERIFY(!read("Missions/One.xml").contains("Two.xml"));
        QVERIFY(read("Actions/Calls.xml").contains("<SaveGame/>"));
        QVERIFY(!read("Actions/Calls.xml").contains("next") && !read("Actions/Calls.xml").contains("LoadMission"));
        QTRY_VERIFY(!tabs->index().files.contains("Missions/Two.xml"));
        for (const auto &r : tabs->index().findings()) QVERIFY2(!r.code.startsWith("reference."),qPrintable(r.message));
        tabs->undo();
        QCOMPARE(read("Missions/Two.xml"),two);
        QCOMPARE(read("Missions/One.xml"),mission);
        QCOMPARE(read("Actions/Calls.xml"),calls);
        QTRY_VERIFY(tabs->index().files.contains("Missions/Two.xml"));
        tabs->redo();
        QVERIFY(!QFileInfo::exists(dir.filePath("game/Missions/Two.xml")));
        QVERIFY(!read("Missions/One.xml").contains("Two.xml"));
        tabs->undo();
        QCOMPARE(read("Missions/Two.xml"),two);
        QTRY_VERIFY(tabs->index().files.contains("Missions/Two.xml"));

        // 入口文件和项目数据不能删除。文件夹整体删除，可以还原。
        for (const auto &bad : {"ExtensionInfo.xml",".hefw/identities.json","../ui.ini","Missions/../ExtensionInfo.xml",".hefw/trash",""})
            QVERIFY(!tabs->deleteResource(bad,{}).isEmpty());
        QVERIFY(tabs->deleteResource("Missions",EditService(tabs->index()).removals("Missions")).isEmpty());
        QVERIFY(!QFileInfo::exists(dir.filePath("game/Missions")));
        tabs->undo();
        QCOMPARE(read("Missions/One.xml"),mission);
        QCOMPARE(read("Actions/Calls.xml"),calls);
    }

    void terminalScreen()
    {
        using hefw::Screen;
        Screen s({10,4});
        auto line = [&](int i) { return s.line(s.history() + i).text(); };
        s.feed("ab\r\ncd\x1b[1;1HX");
        QCOMPARE(line(0),"Xb");
        QCOMPARE(line(1),"cd");
        // 长行折行，复制时仍是同一行。
        s.feed("\x1b[2J\x1b[H0123456789AB");
        QCOMPARE(line(0),"0123456789");
        QVERIFY(s.line(s.history()).wrapped);
        QCOMPARE(line(1),"AB");
        // 分多次到达的 UTF-8 和宽字符。
        const QByteArray wide = "\xE4\xB8\xAD\xF0\x9F\x98\x80";
        s.feed("\x1b[2J\x1b[H");
        for (char c : wide) s.feed(QByteArray(1,c));
        QCOMPARE(line(0),QString::fromUtf8(wide));
        QCOMPARE(s.cursor(),QPoint(4,0));
        // 颜色与重置。
        s.feed("\r\x1b[31;1mr\x1b[38;2;1;2;3mg\x1b[38;5;200mb\x1b[0mn");
        const auto &cells = s.line(s.history()).cells;
        QCOMPARE(cells.at(0).style.fore,Screen::kIndexed + 1);
        QVERIFY(cells.at(0).style.flags & Screen::Bold);
        QCOMPARE(cells.at(1).style.fore,Screen::kRgb + 0x010203);
        QCOMPARE(cells.at(2).style.fore,Screen::kIndexed + 200);
        QVERIFY(cells.at(3).style == Screen::Style());
        // 滚动进入历史，滚动区域内的不进入。
        s.reset();
        s.feed("1\r\n2\r\n3\r\n4\r\n5");
        QCOMPARE(s.history(),1);
        QCOMPARE(s.line(0).text(),"1");
        s.feed("\x1b[2;3r\x1b[3;1H\nz");
        QCOMPARE(s.history(),1);
        QCOMPARE(line(0),"2");
        QCOMPARE(line(1),"4");
        QCOMPARE(line(2),"z");
        QCOMPARE(line(3),"5");
        // 备用屏幕退出后恢复原内容。
        s.feed("\x1b[r\x1b[?1049h\x1b[Hvim");
        QVERIFY(s.alternate());
        QCOMPARE(line(0),"vim");
        s.feed("\x1b[?1049l");
        QVERIFY(!s.alternate());
        QCOMPARE(line(0),"2");
        s.feed("\x1b]0;title\x07\x1b[?2004h\x1b[?1h\x1b[6n");
        QCOMPARE(s.title(),"title");
        QVERIFY(s.bracketedPaste() && s.applicationKeys());
        QVERIFY(s.takeReply().startsWith("\x1b["));
        QVERIFY(s.takeReply().isEmpty());
        // 任意字节和尺寸变化都不越界。
        quint32 seed = 7;
        for (int round = 0; round < 400; ++round) {
            QByteArray noise;
            for (int i = 0; i < 60; ++i) {
                seed = seed * 1664525 + 1013904223;
                static const QByteArray hot = "\x1b[]0123456789;?HJKmhlrLMPX@ABCD\r\n\t\b\x07";
                noise += seed & 0x10000 ? hot.at((seed >> 20) % hot.size()) : char(seed >> 24);
            }
            s.feed(noise);
            if (round % 7 == 0) s.resize({1 + int(seed >> 8) % 30, 1 + int(seed >> 16) % 12});
            QVERIFY(QRect(QPoint(),s.size()).contains(s.cursor()));
            for (int i = 0; i < s.lines(); i += 50) s.line(i).text();
        }
    }

    void terminalPanel()
    {
        using namespace hefw;
#ifdef Q_OS_WIN
        QSKIP("交互内容按 POSIX shell 编写");
#endif
        QTemporaryDir dir;
        const auto project = Project::create(dir.path());
        QSettings settings(dir.filePath("ui.ini"),QSettings::IniFormat);
        MainWindow window(settings);
        window.show();
        window.openProject(project.file);
        auto *panel = window.findChild<TerminalPanel *>("terminalPanel");
        QVERIFY(panel && !panel->running());
        window.findChild<QAction *>("showTerminal")->trigger();
        QTRY_VERIFY(panel->running() && panel->isVisible());
        auto *view = panel->view();
        auto text = [&] {
            QStringList all;
            for (int i = 0; i < view->screen().lines(); ++i) all << view->screen().line(i).text();
            return all.join('\n');
        };
        QTest::keyClicks(view,"echo $((20+22))-ok; pwd");
        QTest::keyClick(view,Qt::Key_Return);
        QTRY_VERIFY2(text().contains("42-ok"),qPrintable(text()));
        QTRY_VERIFY2(text().remove('\n').contains(QFileInfo(dir.path()).canonicalFilePath()),qPrintable(text()));
        // 尺寸通知到进程。
        QTest::keyClicks(view,"stty size");
        QTest::keyClick(view,Qt::Key_Return);
        QTRY_VERIFY2(text().contains(QString("%1 %2").arg(view->cells().height()).arg(view->cells().width())),qPrintable(text()));
        // 粘贴单行不带多余控制符。
        QApplication::clipboard()->setText("echo pa\x1b""ste-$((1+1))");
        view->paste();
        QTest::keyClick(view,Qt::Key_Return);
        QTRY_VERIFY2(text().contains("paste-2"),qPrintable(text()));
        view->selectAll();
        QVERIFY(view->selectedText().contains("42-ok"));
        if (qEnvironmentVariableIsSet("HEFW_SCREENSHOT")) QVERIFY(window.grab().save("terminal.png"));
        QTest::keyClicks(view,"exit");
        QTest::keyClick(view,Qt::Key_Return);
        QTRY_VERIFY(!panel->running());
        panel->begin();
        QTRY_VERIFY(panel->running());
        panel->stop();
        QTRY_VERIFY(!panel->running());
    }

    void moveResources()
    {
        using namespace hefw;
        QTemporaryDir dir;
        const auto project = Project::create(dir.path());
        auto put = [&](QString path,QByteArray bytes) {
            QFile f(dir.filePath(path));
            QVERIFY(QDir().mkpath(QFileInfo(f).absolutePath()));
            QVERIFY(f.open(QIODevice::WriteOnly));
            QCOMPARE(f.write(bytes),bytes.size());
        };
        auto read = [&](QString path) {
            QFile f(dir.filePath(path));
            return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray("missing");
        };
        const QByteArray mission = "\xEF\xBB\xBF<mission>\r\n<!-- 中😀 --><goals/>\r\n<missionStart>loadConditionalActions:Actions/Old.xml</missionStart>\r\n"
            "<missionEnd>playCustomSong:Music/End</missionEnd><nextMission>NONE</nextMission>"
            "<email><sender>K</sender><subject>S</subject><body>Actions/Old.xml</body><attachments/></email></mission>";
        const QByteArray calls = "<ConditionalActions><Instantly><AddConditionalActions Filepath=\"actions/old.xml\"/>"
            "<SwitchToTheme ThemePathOrName='Themes/T.xml'/></Instantly></ConditionalActions>";
        const QByteArray old = "<ConditionalActions><Instantly><SaveGame/><AddConditionalActions Filepath='Actions/Old.xml' Delay='1'/></Instantly></ConditionalActions>";
        put("Missions/Start.xml",mission);
        put("Actions/Calls.xml",calls);
        put("Actions/Old.xml",old);
        put("Actions/Twin.xml",old);
        put("Themes/T.xml","<CustomTheme/>");
        put("Music/End.ogg","OggS");
        QSettings settings(dir.filePath("ui.ini"),QSettings::IniFormat);
        MainWindow window(settings);
        window.show();
        window.openProject(project.file);
        auto *tabs = window.findChild<FileTabs *>();
        QTRY_VERIFY(tabs->index().files.contains("Actions/Old.xml"));
        QTRY_VERIFY(!tabs->index().files["Actions/Old.xml"].uuid.isEmpty());
        QVERIFY(tabs->saveWorkspace({{"version",1},{"phases",QJsonObject{{"p",QJsonObject{{"name","P"},{"members",QJsonArray{"Missions/Start.xml"}}}}}}}));
        const auto uuid = tabs->index().files["Actions/Old.xml"].uuid, twin = tabs->index().files["Actions/Twin.xml"].uuid;

        // 能确认的引用和仅文字相同的位置分开。
        {
            const auto found = EditService(tabs->index()).mentions("Actions/Old.xml","Actions/New & 1.xml");
            int certain = 0;
            for (const auto &m : found) certain += m.certain;
            QStringList places;
            for (const auto &m : found) places << m.ref.path + " " + m.before;
            QVERIFY2(found.size() == 5,qPrintable(places.join('\n')));
            QCOMPARE(certain,4);
            QVERIFY(EditService(tabs->index()).mentions("Actions/Ol","Actions/X").isEmpty());
        }
        tabs->openFile(dir.filePath("Actions/Old.xml"));
        QTimer::singleShot(0,this,[&] {
            auto *dialog = window.findChild<QDialog *>("renameDialog");
            QVERIFY(dialog);
            dialog->findChild<QLineEdit *>("renamePath")->setText("Scenes/New & 1.xml");
            QTRY_VERIFY(dialog->findChild<QPushButton *>("renameApply")->isEnabled());
            auto *list = dialog->findChild<QTreeWidget *>("renameReferences");
            QCOMPARE(list->topLevelItemCount(),5);
            if (qEnvironmentVariableIsSet("HEFW_SCREENSHOT")) QVERIFY(dialog->grab().save("rename.png"));
            dialog->findChild<QPushButton *>("renameApply")->click();
        });
        window.renameResource(dir.filePath("Actions/Old.xml"));
        const auto newMission = QByteArray(mission).replace("Actions:Actions/Old.xml","Actions:Scenes/New &amp; 1.xml");
        const auto newCalls = QByteArray(calls).replace("actions/old.xml","Scenes/New &amp; 1.xml");
        const auto newOld = QByteArray(old).replace("Actions/Old.xml","Scenes/New &amp; 1.xml");
        QCOMPARE(read("Missions/Start.xml"),newMission);
        QCOMPARE(read("Actions/Calls.xml"),newCalls);
        QCOMPARE(read("Scenes/New & 1.xml"),newOld);
        QCOMPARE(read("Actions/Twin.xml"),QByteArray(old).replace("Actions/Old.xml","Scenes/New &amp; 1.xml"));
        QVERIFY(!QFileInfo::exists(dir.filePath("Actions/Old.xml")));
        QVERIFY(tabs->dirtyPaths().isEmpty());
        // 已打开的标签跟随，内容相同的文件不会混淆身份。
        QCOMPARE(tabs->currentEditor()->property("filePath").toString(),QFileInfo(dir.filePath("Scenes/New & 1.xml")).canonicalFilePath());
        QTRY_COMPARE(tabs->index().files.value("Scenes/New & 1.xml").uuid,uuid);
        QCOMPARE(tabs->index().files.value("Actions/Twin.xml").uuid,twin);
        auto broken = [&] {
            int n = 0;
            for (const auto &r : tabs->index().findings()) n += r.code.startsWith("reference.");
            return n;
        };
        QCOMPARE(broken(),0);

        // 目标已存在或在项目外时拒绝，磁盘不变。
        for (const auto &bad : {"Actions/Twin.xml","../x.xml",".hefw/x.xml","Actions/a?.xml",""})
            QVERIFY(!tabs->moveResource("Actions/Calls.xml",bad,{}).isEmpty());
        QCOMPARE(read("Actions/Calls.xml"),newCalls);

        // 任务移动后阶段分组跟随。撤销和重做一并移动文件、引用与分组。
        auto members = [&] { return tabs->workspace()["phases"].toObject()["p"].toObject()["members"].toArray().first().toString(); };
        const auto info = read("ExtensionInfo.xml");
        QVERIFY(tabs->moveResource("Missions","Story",EditService(tabs->index()).mentions("Missions","Story")).isEmpty());
        QCOMPARE(members(),"Story/Start.xml");
        QCOMPARE(read("ExtensionInfo.xml"),QByteArray(info).replace("Missions/","Story/"));
        QTRY_VERIFY(tabs->index().files.contains("Story/Start.xml"));
        QCOMPARE(members(),"Story/Start.xml");
        tabs->undo();
        QCOMPARE(read("ExtensionInfo.xml"),info);
        QCOMPARE(read("Missions/Start.xml"),newMission);
        QCOMPARE(members(),"Missions/Start.xml");
        QTRY_VERIFY(tabs->index().files.contains("Missions/Start.xml"));
        tabs->undo();
        QCOMPARE(read("Missions/Start.xml"),mission);
        QCOMPARE(read("Actions/Calls.xml"),calls);
        QCOMPARE(read("Actions/Old.xml"),old);
        QCOMPARE(read("Actions/Twin.xml"),old);
        QTRY_COMPARE(tabs->index().files.value("Actions/Old.xml").uuid,uuid);
        QCOMPARE(tabs->index().files.value("Actions/Twin.xml").uuid,twin);
        tabs->redo();
        QCOMPARE(read("Scenes/New & 1.xml"),newOld);
        QCOMPARE(read("Missions/Start.xml"),newMission);
        QTRY_COMPARE(tabs->index().files.value("Scenes/New & 1.xml").uuid,uuid);

        // 省略 .ogg 的音乐引用保持写法。
        QVERIFY(tabs->moveResource("Music/End.ogg","Music/Last.ogg",EditService(tabs->index()).mentions("Music/End.ogg","Music/Last.ogg")).isEmpty());
        QVERIFY(read("Missions/Start.xml").contains("playCustomSong:Music/Last<"));
        QVERIFY(read("Music/Last.ogg") == "OggS");
    }

    void canvasNotes()
    {
        using namespace hefw;
        QTemporaryDir dir;
        const auto project = Project::create(dir.path());
        const QByteArray actions = "<ConditionalActions>\r\n  <!-- 整组说明 -->\r\n\r\n  <Instantly>\r\n    <!-- 存档 -->\r\n    <!-- 😀 第二行 -->\r\n    <SaveGame Delay='1'/>\r\n"
            "    <HideAllNodes/>\r\n    <!-- 收尾 -->\r\n\r\n  </Instantly>\r\n</ConditionalActions>";
        auto put = [&](QString path,QByteArray bytes) {
            QFile f(dir.filePath(path));
            QVERIFY(QDir().mkpath(QFileInfo(f).absolutePath()));
            QVERIFY(f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size());
        };
        put("Actions/A.xml",actions);
        put("ExtensionInfo.xml","<!-- 入口 -->\n<HacknetExtension><Name>T</Name><StartingMission>NONE</StartingMission><StartingActions>Actions/A.xml</StartingActions></HacknetExtension>");
        QSettings settings(dir.filePath("ui.ini"),QSettings::IniFormat);
        MainWindow window(settings);
        window.show();
        window.openProject(project.file);
        auto *tabs = window.findChild<FileTabs *>();
        QTRY_VERIFY(tabs->index().files.contains("Actions/A.xml"));
        QTRY_VERIFY(!tabs->activeMap()->model().sections.isEmpty());
        auto notes = [&] {
            QStringList out;
            for (const auto &n : tabs->activeMap()->model().sections.first().nodes) if (!n.note.isEmpty()) out << n.title + "|" + n.note;
            return out;
        };
        QCOMPARE(notes(),(QStringList{"Extension Start|入口","A.xml|整组说明","Instantly|收尾","SaveGame|存档\n😀 第二行"}));
        const auto shown = tabs->activeMap()->scene()->items().size();
        auto *toggle = window.findChild<QAction *>("showNotes");
        QVERIFY(toggle->isChecked());
        if (qEnvironmentVariableIsSet("HEFW_SCREENSHOT")) QVERIFY(window.grab().save("notes.png"));
        toggle->trigger();
        QCOMPARE(shown - tabs->activeMap()->scene()->items().size(),4);
        QVERIFY(!settings.value("showNotes").toBool());
        toggle->trigger();

        // 编辑、添加和清除注释只改注释本身。
        EditService service(tabs->index());
        const ElementRef save{"Actions/A.xml",2}, hide{"Actions/A.xml",3};
        const auto source = QString::fromUtf8(actions);
        QCOMPARE(service.comment(save,"新").replacements.value("Actions/A.xml"),
                 QString(source).replace("<!-- 存档 -->\r\n    <!-- 😀 第二行 -->","<!-- 新 -->"));
        QCOMPARE(service.comment(save,"").replacements.value("Actions/A.xml"),
                 QString(source).remove("<!-- 存档 -->\r\n    <!-- 😀 第二行 -->\r\n    "));
        QCOMPARE(service.comment(hide,"隐藏").replacements.value("Actions/A.xml"),
                 QString(source).replace("<HideAllNodes/>","<!-- 隐藏 -->\r\n    <HideAllNodes/>"));
        QVERIFY(!service.comment(hide,"a--b").error.isEmpty());
        QVERIFY(tabs->applyChange(service.comment(hide,"隐藏")).isEmpty());
        QTRY_VERIFY(notes().contains("HideAllNodes|隐藏"));
        tabs->undo();
        QTRY_VERIFY(!notes().contains("HideAllNodes|隐藏"));
    }

    void dragNodes()
    {
        using namespace hefw;
        QTemporaryDir dir;
        auto put = [&](QString path,QByteArray bytes) {
            QFile f(dir.filePath(path));
            QVERIFY(f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size());
        };
        put("ExtensionInfo.xml","<HacknetExtension><Name>T</Name><StartingMission>A.xml</StartingMission><StartingActions>NONE</StartingActions></HacknetExtension>");
        put("A.xml","<mission><missionStart>loadConditionalActions:S.xml</missionStart><nextMission>B.xml</nextMission></mission>");
        put("B.xml","<mission><goals/><nextMission>NONE</nextMission></mission>");
        put("S.xml","<ConditionalActions><Instantly><!-- hint --><SaveGame/><HideAllNodes Delay='2'/></Instantly></ConditionalActions>");
        const auto files = [&] { QFile f(dir.filePath("S.xml")); f.open(QIODevice::ReadOnly); return f.readAll(); };
        const auto xml = files();
        QSettings settings(dir.filePath("ui.ini"),QSettings::IniFormat);
        MainWindow window(settings);
        window.resize(1500,900);
        window.show();
        const auto project = Project::importExtension(dir.path());
        QVERIFY2(project.error.isEmpty(), qPrintable(project.error));
        window.openProject(project.file);
        auto *tabs = window.findChild<FileTabs *>();
        auto *map = tabs->activeMap();
        QTRY_COMPARE(map->model().sections.size(),3);
        auto section = [&](QString path) { for (const auto &s : map->model().sections) if (s.path == path) return s; return FlowSection{}; };
        auto item = [&](QString title,FlowKind kind) -> QGraphicsItem * {
            for (const auto &s : map->model().sections) for (int i=0;i<s.nodes.size();++i)
                if (s.nodes.at(i).title == title && s.nodes.at(i).kind == kind)
                    for (auto *it : map->scene()->items())
                        if (it->flags().testFlag(QGraphicsItem::ItemIsSelectable) && it->data(0).toString() == s.nodes.at(i).path &&
                            it->data(1).toInt() == int(kind) && it->data(2).toInt() == i) return it;
            return nullptr;
        };
        auto drag = [&](QGraphicsItem *from,QPoint by,bool finish = true) {
            auto *v = map->viewport();
            const auto start = map->mapFromScene(from->sceneBoundingRect().topLeft()+QPointF(60,30));
            QTest::mousePress(v,Qt::LeftButton,{},start);
            QTest::mouseMove(v,start+by/2);
            QTest::mouseMove(v,start+by);
            if (finish) QTest::mouseRelease(v,Qt::LeftButton,{},start+by);
        };
        auto *map0 = map;
        map->zoom(100);
        map->focusNode("A.xml",3);
        QVERIFY(item("SaveGame",FlowKind::Action) && item("HideAllNodes",FlowKind::Mounted));
        auto *other = item("B.xml",FlowKind::Mission);
        const auto otherPos = other->pos();
        const auto before = section("A.xml");
        // 单个节点只在竖直方向移动。XML 与时刻不变，触发点随挂载点移动。
        drag(item("HideAllNodes",FlowKind::Mounted),{90,95});
        auto after = section("A.xml");
        int mount = 0;
        for (int i=0;i<before.nodes.size();++i) if (before.nodes.at(i).kind == FlowKind::Mounted) mount = i;
        QCOMPARE(after.nodes.at(mount).kind,FlowKind::Mounted);
        QCOMPARE(after.nodes.at(mount).shift,95.);
        QCOMPARE(after.nodes.at(mount).box.left(),before.nodes.at(mount).box.left());
        QCOMPARE(after.nodes.at(mount+1).box.top(),after.nodes.at(mount).box.top());
        QVERIFY(after.groups.at(after.nodes.at(mount).group).bottom() >= after.nodes.at(mount).box.bottom()+16);
        QCOMPARE(files(),xml);
        QCOMPARE(tabs->workspace()["shifts"].toObject().size(),1);
        QTRY_VERIFY(item("B.xml",FlowKind::Mission)->y() > otherPos.y());
        // 未变化的时间轴沿用原有图元。
        QCOMPARE(item("B.xml",FlowKind::Mission),other);
        if (qEnvironmentVariableIsSet("HEFW_SCREENSHOT")) QVERIFY(map->grab().save("drag.png"));
        // 不能越过首行，多选一起移动，一次撤销。
        auto pickBoth = [&] {
            map->scene()->clearSelection();
            item("SaveGame",FlowKind::Action)->setSelected(true);
            item("HideAllNodes",FlowKind::Mounted)->setSelected(true);
        };
        pickBoth();
        drag(item("SaveGame",FlowKind::Action),{0,57});
        QCOMPARE(section("A.xml").nodes.at(mount).shift,152.);
        QCOMPARE(section("A.xml").nodes.at(mount-1).shift,57.);
        QCOMPARE(map->scene()->selectedItems().size(),2);
        tabs->undo();
        QTRY_COMPARE(section("A.xml").nodes.at(mount).shift,95.);
        QCOMPARE(section("A.xml").nodes.at(mount-1).shift,0.);
        map->focusNode("A.xml",mount);
        drag(item("HideAllNodes",FlowKind::Mounted),{0,-600});
        QCOMPARE(section("A.xml").nodes.at(mount).box.top(),32.);
        tabs->undo();
        // Esc 取消。
        const auto held = section("A.xml").nodes.at(mount).box;
        auto *node = item("HideAllNodes",FlowKind::Mounted);
        const auto at = node->pos();
        drag(node,{0,76},false);
        QCOMPARE(node->pos(),at+QPointF(0,76));
        QTest::keyClick(map,Qt::Key_Escape);
        QCOMPARE(item("HideAllNodes",FlowKind::Mounted)->pos(),at);
        QTest::mouseRelease(map->viewport(),Qt::LeftButton,{},QPoint(5,5));
        QCOMPARE(section("A.xml").nodes.at(mount).box,held);
        // 任务标题带动整条时间轴，重新打开后保持。
        map->focusNode("B.xml",0);
        const auto mission = item("B.xml",FlowKind::Mission)->pos();
        drag(item("B.xml",FlowKind::Mission),{140,60});
        QTRY_COMPARE(item("B.xml",FlowKind::Mission)->pos(),mission+QPointF(140,60));
        QCOMPARE(tabs->workspace()["spots"].toObject().size(),1);
        const auto stored = FlowLayout::build(tabs->index(),tabs->workspace());
        QCOMPARE(stored.sections.last().offset,QPointF(140,60));
        // 恢复自动布局。
        QMenu menu;
        emit map->layoutMenu(&menu,"A.xml",0,{});
        QAction *reset = nullptr;
        for (auto *a : menu.actions()) if (a->text() == "恢复时间轴自动布局") reset = a;
        QVERIFY(reset);
        reset->trigger();
        QTRY_COMPARE(section("A.xml").nodes.at(mount).shift,0.);
        QCOMPARE(map0,map);
    }

    void jumpTargets()
    {
        using namespace hefw;
        QTemporaryDir dir;
        auto put = [&](QString path,QByteArray bytes) {
            QFile f(dir.filePath(path));
            QVERIFY(f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size());
        };
        put("ExtensionInfo.xml","<HacknetExtension><Name>T</Name><StartingMission>A.xml</StartingMission><StartingActions>NONE</StartingActions></HacknetExtension>");
        put("A.xml","<mission><missionStart>loadConditionalActions:S.xml</missionStart><nextMission>B.xml</nextMission></mission>");
        put("B.xml","<mission><missionStart>loadConditionalActions:T.xml</missionStart><nextMission>NONE</nextMission></mission>");
        put("S.xml","<ConditionalActions><Instantly><SaveGame/></Instantly><HasFlags requiredFlags='x'><HideAllNodes/></HasFlags></ConditionalActions>");
        put("T.xml","<ConditionalActions><Instantly><ShowNode Target='x'/></Instantly></ConditionalActions>");
        QSettings settings(dir.filePath("ui.ini"),QSettings::IniFormat);
        MainWindow window(settings);
        window.resize(1300,800);
        window.show();
        const auto project = Project::importExtension(dir.path());
        QVERIFY2(project.error.isEmpty(), qPrintable(project.error));
        window.openProject(project.file);
        auto *tabs = window.findChild<FileTabs *>();
        auto *map = tabs->activeMap();
        QTRY_COMPARE(map->model().sections.size(),3);
        auto find = [&](QString path,QString title) {
            for (const auto &s : map->model().sections) if (s.path == path)
                for (int i=0;i<s.nodes.size();++i) if (s.nodes.at(i).title == title) return i;
            return -1;
        };
        auto layout = tabs->workspace();
        const int save = find("A.xml","SaveGame"), show = find("B.xml","ShowNode"), file = find("A.xml","S.xml");
        QVERIFY(save > 0 && show > 0 && file > 0);
        // 分叉节点列出全部去向，跨任务触发排在最前。
        QCOMPARE(map->targets("A.xml",file).size(),2);
        QVERIFY(map->hint("A.xml",file).contains("关联 2 处"));
        auto flow = map->model();
        flow.links.append({"l",1,save,2,show});
        map->setFlow(flow);
        QCOMPARE(map->targets("A.xml",save).size(),1);
        QCOMPARE(map->targets("A.xml",save).first().section,"B.xml");
        QCOMPARE(map->targets("A.xml",0).first().section,"B.xml");
        // 独立视图中没有目标，提示仍附带画面，跳转回到主图。
        MapView single;
        single.resize(600,400);
        single.setFlow(flow,"A.xml");
        QVERIFY(!single.containsSection("B.xml"));
        QVERIFY(single.hint("A.xml",save).contains("data:image/png"));
        single.show();
        single.zoom(100);
        single.focusNode("A.xml",save);
        QSignalSpy leave(&single,&MapView::placeRequested);
        const auto box = single.scene()->selectedItems().first()->sceneBoundingRect();
        QTest::mouseClick(single.viewport(),Qt::LeftButton,{},single.mapFromScene(box.topRight()+QPointF(-17,14)));
        QCOMPARE(leave.count(),1);
        QCOMPARE(leave.first().first().toString(),"B.xml");
        // 收起的目标也能预览，跳转时展开。
        tabs->openTimeline("A.xml");
        QVERIFY(tabs->activeMap() != map);
        emit tabs->activeMap()->placeRequested("B.xml",show);
        QCOMPARE(tabs->activeMap(),map);
        QCOMPARE(map->scene()->selectedItems().size(),1);
        QCOMPARE(map->scene()->selectedItems().first()->data(2).toInt(),show);
        // 多个去向时由用户选择。
        map->zoom(100);
        map->focusNode("A.xml",file);
        const auto fork = map->scene()->selectedItems().first()->sceneBoundingRect();
        QString picked;
        QTimer::singleShot(50,this,[&] {
            auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
            QVERIFY(menu && menu->objectName() == "jumpMenu");
            QCOMPARE(menu->actions().size(),2);
            picked = menu->actions().last()->text();
            menu->setActiveAction(menu->actions().last());
            QTest::keyClick(menu,Qt::Key_Return);
        });
        QTest::mouseClick(map->viewport(),Qt::LeftButton,{},map->mapFromScene(fork.topRight()+QPointF(-17,14)));
        QCOMPARE(picked,"HasFlags");
        QCOMPARE(map->scene()->selectedItems().first()->data(2).toInt(),find("A.xml","HasFlags"));
    }

    void largeMap()
    {
        using namespace hefw;
        FlowLayout flow;
        for (int i=0;i<60;++i) {
            FlowSection s;
            s.path = QString("M%1.xml").arg(i);
            s.nodes.append({i ? FlowKind::Mission : FlowKind::Start,s.path,"→ next",s.path,1,0,QRectF(0,0,208,84)});
            for (int j=1;j<=60;++j) {
                FlowNode n{FlowKind::Action,"SaveGame",QString("+%1 s").arg(j),s.path,j,double(j),QRectF(304+(j-1)/6*288,32+(j-1)%6*76,174,52)};
                n.ordinal = j;
                n.group = 0;
                n.key = s.path+QString::number(j);
                s.nodes.append(n);
                s.edges.append({j-1,j});
            }
            s.groups.append(QRectF(246,0,3000,480));
            s.groupNames << "G";
            s.groupKeys << "g";
            s.height = 480;
            if (i) flow.routes.append({i-1,i});
            flow.sections.append(s);
        }
        MapView map;
        map.resize(1400,900);
        map.show();
        QElapsedTimer clock;
        clock.start();
        map.setFlow(flow);
        QTest::qWait(1);
        emit map.scene()->changed({});
        // 初次打开会收起超出规模的部分，全部展开后测量。
        for (const auto &s : flow.sections) map.focusNode(s.path,1);
        const auto full = clock.restart();
        auto itemsOf = [&](QString path) {
            QList<QGraphicsItem *> out;
            for (auto *i : map.scene()->items(Qt::AscendingOrder))
                if (i->flags().testFlag(QGraphicsItem::ItemIsSelectable) && i->data(0).toString() == path) out << i;
            return out;
        };
        QCOMPARE(itemsOf("M5.xml").size(),61);
        const auto kept = itemsOf("M9.xml");
        const auto changed = itemsOf("M5.xml");
        clock.restart();
        flow.sections[5].nodes[3].title = "CrashComputer";
        flow.sections[9].nodes[3].line = 99;
        map.setFlow(flow);
        const auto partial = clock.restart();
        QCOMPARE(itemsOf("M9.xml"),kept);
        QVERIFY(itemsOf("M5.xml") != changed);
        clock.restart();
        map.grab();
        const auto near = clock.restart();
        map.fit();
        QVERIFY(map.level() < MapView::kFar);
        clock.restart();
        const auto shot = map.grab();
        const auto far = clock.elapsed();
        qInfo("60×60 nodes: open %lld ms, update %lld ms, paint %lld ms, overview %lld ms",full,partial,near,far);
        QVERIFY(partial < 1000);
        // 远景点击选中整条时间轴，双击回到可读比例。
        map.zoom(15);
        map.centerOn(1500,600);
        QTest::mouseClick(map.viewport(),Qt::LeftButton,{},map.viewport()->rect().center());
        QCOMPARE(map.scene()->selectedItems().size(),1);
        QCOMPARE(map.scene()->selectedItems().first()->data(2).toInt(),0);
        if (qEnvironmentVariableIsSet("HEFW_SCREENSHOT")) QVERIFY(map.grab().save("far.png"));
        QTest::mouseDClick(map.viewport(),Qt::LeftButton,{},map.viewport()->rect().center());
        QCOMPARE(map.level(),70);
    }

    void appearance()
    {
        using namespace hefw;
        QTemporaryDir dir;
        const auto project = Project::create(dir.path());
        auto put = [&](QString path,QByteArray bytes) {
            QFile f(dir.filePath(path));
            QVERIFY(QDir().mkpath(QFileInfo(f).absolutePath()));
            QVERIFY(f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size());
        };
        put("Themes/T.xml","<CustomTheme><defaultHighlightColor>0,60,140</defaultHighlightColor><backgroundColor>10,40,20</backgroundColor>"
            "<terminalTextColor>60,90,60</terminalTextColor><subtleTextColor>20,20,20,99</subtleTextColor></CustomTheme>");
        put("Themes/Bad.xml","<CustomTheme><themeLayout>blue</themeLayout></CustomTheme>");
        QSettings settings(dir.filePath("ui.ini"),QSettings::IniFormat);
        const auto initial = theme::colors();
        auto readable = [] {
            for (const auto &back : {theme::kCanvas,theme::kPanel,theme::kRaised,theme::kSelection})
                if (theme::contrast(theme::kText,back) < 4.5) return false;
            return theme::contrast(theme::kMuted,theme::kRaised) >= 4.5 && theme::contrast(theme::kAccent,theme::kPanel) >= 4.5;
        };
        QVERIFY(readable());
        {
            MainWindow window(settings);
            window.resize(1300,800);
            window.show();
            window.openProject(project.file);
            auto *tabs = window.findChild<FileTabs *>();
            QTRY_VERIFY(tabs->index().files.contains("Themes/T.xml"));
            window.openFile(dir.filePath("Themes/T.xml"));
            auto *text = tabs->currentEditor();
            QVERIFY(text);
            const auto icon = theme::icon(theme::Icon::Dot,theme::kAccent), fixed = theme::icon(theme::Icon::Dot,QColor(1,2,3));
            const auto before = icon.pixmap(16).toImage(), still = fixed.pixmap(16).toImage();
            QVERIFY(window.applyGameTheme(dir.filePath("Themes/T.xml"),"Themes/T.xml"));
            QVERIFY(readable());
            QVERIFY(theme::kCanvas != initial.value("canvas") && theme::kAccent.blue() > theme::kAccent.red());
            // 主窗口、画布、源码和图标一起更新。
            QVERIFY(window.styleSheet().contains(theme::kAccent.name()));
            QVERIFY(tabs->styleSheet().contains(theme::kCanvas.name()));
            QCOMPARE(text->send(SCI_STYLEGETBACK,STYLE_DEFAULT),theme::bgr(theme::kCanvas));
            QCOMPARE(text->send(SCI_STYLEGETFORE,XmlDocument::Tag),theme::bgr(theme::kBlue));
            QVERIFY(icon.pixmap(16).toImage() != before);
            QCOMPARE(fixed.pixmap(16).toImage(),still);
            tabs->showMap();
            QCOMPARE(tabs->activeMap()->backgroundBrush().color(),theme::kCanvas);
            if (qEnvironmentVariableIsSet("HEFW_SCREENSHOT")) { QTest::qWait(100); QVERIFY(window.grab().save("theme.png")); }
            QTimer::singleShot(50,this,[] { if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) box->accept(); });
            const auto kept = theme::colors();
            QVERIFY(!window.applyGameTheme(dir.filePath("Themes/Bad.xml"),"Bad"));
            QCOMPARE(theme::colors(),kept);
        }
        const auto chosen = theme::colors();
        // 源文件删除后重启仍可恢复，并能退回默认。
        QVERIFY(QFile::remove(dir.filePath("Themes/T.xml")));
        theme::apply({});
        QCOMPARE(theme::colors(),initial);
        MainWindow again(settings);
        QCOMPARE(theme::colors(),chosen);
        again.setAppearance({},{});
        QCOMPARE(theme::colors(),initial);
        MainWindow last(settings);
        QCOMPARE(theme::colors(),initial);
        QString error;
        QVERIFY(theme::fromGame("<mission/>",&error).isEmpty() && !error.isEmpty());
    }

    void language()
    {
        using namespace hefw;
        QFile file(":/hefw/en.json");
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto entries = QJsonDocument::fromJson(file.readAll()).object();
        static const QRegularExpression han("[\\x{4e00}-\\x{9fff}]"), place("%\\d"),
            literal(R"(\"((?:[^\"\\\n]|\\.)*)\")"),
            call(R"((?:\b(?:tr|failure)|QT_TRANSLATE_NOOP|translate)\(\s*(?:\"[\w:]*\",\s*)?((?:\"(?:[^\"\\\n]|\\.)*\"\s*)+))");
        auto places = [](const QString &text) {
            QStringList out;
            for (const auto &m : place.globalMatch(text)) out << m.captured();
            out.sort();
            return out;
        };
        for (auto it = entries.begin(); it != entries.end(); ++it) {
            QVERIFY2(!it.value().toString().isEmpty() && !it.value().toString().contains(han),qPrintable(it.key()));
            QCOMPARE(places(it.value().toString()),places(it.key()));
        }
        // 源码中的每条界面文字都有译文。
        QStringList missing;
        int found = 0;
        QDirIterator files(HEFW_SOURCE "/src",{"*.cpp","*.h"},QDir::Files,QDirIterator::Subdirectories);
        while (files.hasNext()) {
            QFile source(files.next());
            QVERIFY(source.open(QIODevice::ReadOnly | QIODevice::Text));
            const auto text = QString::fromUtf8(source.readAll());
            for (const auto &m : call.globalMatch(text)) {
                QString key;
                for (const auto &part : literal.globalMatch(m.captured(1))) key += part.captured(1);
                key.replace("\\n","\n").replace("\\t","\t").replace("\\\"","\"");
                if (!key.contains(han)) continue;
                ++found;
                if (!entries.contains(key)) missing << key;
            }
        }
        QVERIFY(found > 600);
        QVERIFY2(missing.isEmpty(),qPrintable(missing.join(" | ")));
        // 英文界面可以完成同样的流程。
        QTemporaryDir dir;
        const auto restore = qScopeGuard([] { useLanguage("zh"); });
        QVERIFY(useLanguage("en"));
        const auto project = Project::create(dir.path());
        QVERIFY(project.error.isEmpty());
        QSettings settings(dir.filePath("ui.ini"),QSettings::IniFormat);
        MainWindow window(settings);
        window.resize(1440,900);
        window.show();
        window.openProject(project.file);
        auto *tabs = window.findChild<FileTabs *>();
        QTRY_COMPARE(tabs->activeMap()->model().sections.size(),2);
        // 不应再出现中文。语言菜单的名称除外。
        QStringList left;
        auto check = [&](const QString &text) { if (text.contains(han) && !text.contains("Language") && text != "中文") left << text; };
        for (auto *w : window.findChildren<QWidget *>()) {
            check(w->toolTip());
            check(w->accessibleName());
            if (auto *label = qobject_cast<QLabel *>(w)) check(label->text());
            if (auto *button = qobject_cast<QAbstractButton *>(w)) check(button->text());
            if (auto *edit = qobject_cast<QLineEdit *>(w)) check(edit->placeholderText());
            if (auto *box = qobject_cast<QComboBox *>(w)) for (int i=0;i<box->count();++i) check(box->itemText(i));
            if (auto *tree = qobject_cast<QTreeWidget *>(w)) for (QTreeWidgetItemIterator it(tree);*it;++it) for (int i=0;i<tree->columnCount();++i) check((*it)->text(i));
        }
        for (auto *a : window.findChildren<QAction *>()) check(a->text());
        for (const auto &s : tabs->activeMap()->model().sections) for (const auto &n : s.nodes) { check(n.title); check(n.detail); check(n.tooltip); }
        QVERIFY2(left.isEmpty(),qPrintable(left.join(" | ")));
        if (qEnvironmentVariableIsSet("HEFW_SCREENSHOT")) { QTest::qWait(100); QVERIFY(window.grab().save("english.png")); }
        auto *menu = window.findChild<QMenu *>("languageMenu");
        QCOMPARE(menu->actions().size(),2);
        menu->actions().last()->trigger();
        QCOMPARE(settings.value("language").toString(),"en");
    }

    void formatDocument()
    {
        using namespace hefw;
        QTemporaryDir dir;
        const auto project = Project::create(dir.path());
        const QByteArray source = "<?xml version='1.0'?>\r\n<!-- head -->\r\n<mission a='1>2'\r\n   b=\"x\">\r\n<goals><goal type='x'/><!-- same line -->\r\n\r\n\r\n\r\n"
            "      <!-- next -->\r\n<goal type='y'/></goals><empty>  </empty>\r\n"
            "  <body>  text <b>  <i/>  </b>\r\n tail</body><c><![CDATA[ <x> ]]></c><d>\xe4\xb8\xad</d></mission>\r\n";
        const QByteArray wanted = "<?xml version='1.0'?>\r\n<!-- head -->\r\n<mission a='1>2'\r\n   b=\"x\">\r\n    <goals>\r\n        <goal type='x'/><!-- same line -->\r\n\r\n"
            "        <!-- next -->\r\n        <goal type='y'/>\r\n    </goals>\r\n    <empty>  </empty>\r\n"
            "    <body>  text <b>  <i/>  </b>\r\n tail</body>\r\n    <c><![CDATA[ <x> ]]></c>\r\n    <d>\xe4\xb8\xad</d>\r\n</mission>\r\n";
        QFile file(dir.filePath("Missions/F.xml"));
        QVERIFY(file.open(QIODevice::WriteOnly) && file.write(source) == source.size());
        file.close();
        QSettings settings(dir.filePath("ui.ini"),QSettings::IniFormat);
        MainWindow window(settings);
        window.show();
        window.openProject(project.file);
        window.openFile(file.fileName());
        auto *tabs = window.findChild<FileTabs *>();
        auto *text = tabs->currentEditor();
        window.findChild<QAction *>("formatXml")->trigger();
        QCOMPARE(text->utf8(),wanted);
        QVERIFY(formatXml(wanted).isEmpty());
        tabs->undo();
        QCOMPARE(text->utf8(),source);
        // 元素、属性、正文和注释不变。
        auto tokens = [](const QByteArray &bytes) {
            QStringList out;
            QXmlStreamReader r(bytes);
            while (!r.atEnd()) {
                r.readNext();
                if (r.isWhitespace()) continue;
                out << r.tokenString() + r.name().toString() + r.text().toString();
                for (const auto &a : r.attributes()) out << a.name().toString() + a.value().toString();
            }
            return out;
        };
        QCOMPARE(tokens(wanted),tokens(source));
        text->send(SCI_SETTEXT,0,reinterpret_cast<sptr_t>("<a><b></a>"));
        QVERIFY(!tabs->formatCurrent().isEmpty());
        QCOMPARE(text->utf8(),QByteArray("<a><b></a>"));
    }

    void projectSetup()
    {
        using namespace hefw;
        QTemporaryDir temp;
        QDir root(temp.path());
        QVERIFY(root.mkdir("Signal Lost") && root.mkdir("Plain"));
        ProjectDialog d(root.filePath("Signal Lost"),nullptr);
        auto *name = d.findChild<QLineEdit *>("setupName");
        auto *create = d.findChild<QPushButton *>("setupCreate");
        auto *preview = d.findChild<QPlainTextEdit *>("setupPreview");
        QCOMPARE(name->text(),"Signal Lost");
        QVERIFY(create->isEnabled());
        // 名称至少要有一个字母或数字，否则游戏无法建立存档目录。
        name->setText("！！");
        QVERIFY(!create->isEnabled());
        name->setText("信号 & <Lost>");
        QVERIFY(create->isEnabled() && preview->toPlainText().contains("<Name>信号 &amp; &lt;Lost&gt;</Name>"));
        d.findChild<QLineEdit *>("setupNodeId")->setText("a b");
        QVERIFY(!create->isEnabled());
        d.findChild<QLineEdit *>("setupNodeId")->setText("playerComp");
        QVERIFY(!create->isEnabled());
        d.findChild<QLineEdit *>("setupNodeId")->setText("relay");
        d.findChild<QComboBox *>("setupLanguage")->setCurrentIndex(0);
        d.findChild<QComboBox *>("setupTheme")->setCurrentIndex(3);
        d.findChild<QPlainTextEdit *>("setupDescription")->setPlainText("一段说明");
        d.findChild<QCheckBox *>("setupFaction")->setChecked(true);
        d.findChild<QCheckBox *>("setupIntro")->setChecked(true);
        d.findChild<QPlainTextEdit *>("setupIntroText")->setPlainText("第一行\n第二行");
        if (qEnvironmentVariableIsSet("HEFW_SCREENSHOT")) { d.show(); QVERIFY(QTest::qWaitForWindowExposed(&d)); QVERIFY(d.grab().save("setup.png")); }
        const auto project = Project::create(root.filePath("Signal Lost"),d.setup());
        QVERIFY2(project.error.isEmpty(),qPrintable(project.error));
        QSettings settings(temp.filePath("ui.ini"),QSettings::IniFormat);
        MainWindow window(settings);
        window.show();
        window.openProject(project.file);
        auto *tabs = window.findChild<FileTabs *>();
        QTRY_VERIFY(tabs->index().files.contains("ExtensionInfo.xml"));
        const auto &files = tabs->index().files;
        QMap<QString,QString> info;
        for (const auto &e : files["ExtensionInfo.xml"].elements) info[e.tag] = e.text;
        QCOMPARE(info["Language"],"zh-cn");
        QCOMPARE(info["StartingTheme"],"HacknetYellow");
        QCOMPARE(info["StartingVisibleNodes"],"relay");
        QCOMPARE(info["StartingActions"],"Actions/Start.xml");
        QCOMPARE(info["Faction"],"Factions/main.xml");
        QCOMPARE(info["HasIntroStartup"],"true");
        QCOMPARE(files["Actions/Start.xml"].kind,ResourceKind::Actions);
        QCOMPARE(files["Factions/main.xml"].kind,ResourceKind::Faction);
        QVERIFY(files.contains("Nodes/relay.xml") && files.contains("Missions/Start.xml"));
        // 生成的内容不应带有任何错误。
        for (const auto &r : tabs->index().reports) QVERIFY2(!isError(r.code),qPrintable(r.path + " " + r.code + " " + r.message));
        QFile intro(root.filePath("Signal Lost/Intro.txt"));
        QVERIFY(intro.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(intro.readAll()),"第一行\n第二行\n");
        // 已有内容的文件夹不会被覆盖。
        QVERIFY(!Project::create(root.filePath("Signal Lost"),d.setup()).error.isEmpty());
        ProjectSetup plain;
        const auto small = Project::create(root.filePath("Plain"),plain);
        QVERIFY(small.error.isEmpty());
        QVERIFY(!QFileInfo::exists(root.filePath("Plain/Actions")) && !QFileInfo::exists(root.filePath("Plain/Intro.txt")));
    }

    void groupStage()
    {
        using namespace hefw;
        QTemporaryDir dir;
        const auto project = Project::create(dir.path());
        auto put = [&](QString path,QByteArray bytes) {
            QFile f(dir.filePath(path));
            QVERIFY(QDir().mkpath(QFileInfo(f).absolutePath()));
            QVERIFY(f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size());
        };
        put("ExtensionInfo.xml","<ExtensionInfo><Name>T</Name><StartingMission>NONE</StartingMission><StartingActions>Actions/Boot.xml</StartingActions></ExtensionInfo>");
        put("Actions/Boot.xml","<ConditionalActions>\r\n  <Instantly>\r\n    <SaveGame/>\r\n    <HideNode TargetComp=\"relay\" Delay=\"2\" DelayHost=\"relay\"/>\r\n"
            "    <ShowNode Target=\"relay\" Delay=\"5\" DelayHost=\"relay\"/>\r\n  </Instantly>\r\n  <OnConnect target=\"relay\">\r\n    <HideAllNodes/>\r\n  </OnConnect>\r\n</ConditionalActions>");
        put("Nodes/R.xml","<Computer id='relay'><IRCDaemon/></Computer>");
        QSettings settings(dir.filePath("ui.ini"),QSettings::IniFormat);
        MainWindow window(settings);
        window.resize(1300,800);
        window.show();
        window.openProject(project.file);
        auto *tabs = window.findChild<FileTabs *>();
        auto *map = tabs->activeMap();
        QTRY_VERIFY(map->containsSection("ExtensionInfo.xml"));
        QTRY_VERIFY(tabs->index().files.contains("Actions/Boot.xml"));
        const auto text = [&] { return tabs->index().files["Actions/Boot.xml"].source; };
        const auto item = [&](int id) { return tabs->index().files["Actions/Boot.xml"].elements.value(id); };
        // 双击分组内的空白处进入。
        const auto model = map->model().sections.first();
        QCOMPARE(model.groups.size(),1);
        const auto box = model.groups.first();
        QPoint empty;
        map->fit();
        for (double x = box.left()+8; x < box.right() && empty.isNull(); x += 12)
            for (double y = box.top()+8; y < box.bottom()-4 && empty.isNull(); y += 12)
                if (const auto at = map->mapFromScene(x,y); !map->itemAt(at) || map->itemAt(at)->zValue() < 1) empty = at;
        QVERIFY(!empty.isNull());
        QTest::mouseDClick(map->viewport(),Qt::LeftButton,{},empty);
        QVERIFY(map->stage());
        auto *view = map->stage()->view();
        // 文件一条，两个条件各一条。条件写在箭头上。
        QCOMPARE(view->lanes().size(),4);
        QCOMPARE(view->lanes()[1].kind,StageView::Lane::File);
        const auto &first = view->lanes()[2];
        QCOMPARE(first.title,"立即");
        QCOMPARE(first.blocks.size(),3);
        QCOMPARE(first.blocks[1].time,2.);
        QCOMPARE(view->lanes()[3].title,"连接到 relay 时");
        QVERIFY(view->labelRect(first).width() > 30);
        QTRY_VERIFY(view->viewport()->width() > 600);
        if (qEnvironmentVariableIsSet("HEFW_SCREENSHOT")) { QTest::qWait(60); QVERIFY(window.grab().save("stage.png")); }
        auto centre = [&](int lane,int block) { return view->blockRect(view->lanes()[lane].blocks[block]).center().toPoint(); };
        auto drag = [&](QPoint from,QPoint to) {
            QTest::mousePress(view->viewport(),Qt::LeftButton,{},from);
            for (int i=1;i<=4;++i) { QMouseEvent move(QEvent::MouseMove,from+(to-from)*i/4,view->viewport()->mapToGlobal(from+(to-from)*i/4),Qt::NoButton,Qt::LeftButton,{}); QApplication::sendEvent(view->viewport(),&move); }
            QTest::mouseRelease(view->viewport(),Qt::LeftButton,{},to);
        };
        // 向右拖动改变延迟，其他内容和换行保持不变。
        const auto before = text();
        const int shift = int(view->pixels() * 1.5);
        drag(centre(2,1),centre(2,1)+QPoint(shift,2));
        QTRY_VERIFY(item(3).delay != 2);
        QVERIFY2(qAbs(item(3).delay-3.5) < .11,qPrintable(text()));
        QCOMPARE(QString(text()).replace(QString("Delay=\"%1\"").arg(item(3).delay),"Delay=\"2\""),before);
        QTRY_COMPARE(view->lanes()[2].blocks[1].time,item(3).delay);
        // 撤销一次即恢复。
        tabs->undo();
        QTRY_COMPARE(text(),before);
        QTRY_COMPARE(view->lanes()[2].blocks[1].time,2.);
        // 没有延迟的动作拖动后自动补上宿主。拖回起点则移除延迟。
        drag(centre(2,0),centre(2,0)+QPoint(int(view->pixels()),0));
        QTRY_VERIFY(item(2).delay > 0 || QApplication::activeModalWidget());
        if (auto *box = QApplication::activeModalWidget()) QFAIL(qPrintable(box->objectName()));
        QCOMPARE(item(2).attributes["DelayHost"],"relay");
        QTRY_COMPARE(view->lanes()[2].blocks[0].time,item(2).delay);
        QTest::keyClick(view,Qt::Key_Left);
        tabs->undo();
        tabs->undo();
        QTRY_COMPARE(text(),before);
        QTRY_COMPARE(view->lanes()[2].blocks[0].time,0.);
        // 拖到另一个条件，延迟从该条件触发时算起。
        drag(centre(2,1),QPoint(centre(2,1).x(),centre(3,0).y()));
        QTRY_COMPARE(view->lanes()[3].blocks.size(),2);
        QTRY_VERIFY(text().indexOf("HideNode") > text().indexOf("<OnConnect"));
        QTRY_COMPARE(tabs->index().files["Actions/Boot.xml"].elements.size(),7);
        QCOMPARE(view->lanes()[2].blocks.size(),2);
        tabs->undo();
        QTRY_COMPARE(text(),before);
        // 双击空白处新建，时间写入延迟。
        QTRY_COMPARE(view->lanes()[2].blocks.size(),3);
        const auto lane = view->lanes()[2];
        const QPoint spot(int(view->x(4)),int(view->blockRect(lane.blocks[0]).bottom())+3);
        bool seen = false;
        QTimer::singleShot(0,&window,[&] {
            auto *dialog = dynamic_cast<EntryDialog *>(QApplication::activeModalWidget());
            if (!dialog) return;
            seen = true;
            dialog->findChild<QLineEdit *>("entrySearch")->setText("RunFunction");
            dialog->findChild<QComboBox *>("entry_FunctionName")->setCurrentText("addFlags:met");
            dialog->accept();
        });
        QTest::mouseDClick(view->viewport(),Qt::LeftButton,{},spot);
        QVERIFY(seen);
        QTRY_VERIFY(text().contains("addFlags:met"));
        QTRY_COMPARE(view->lanes()[2].blocks.size(),4);
        const auto made = view->lanes()[2].blocks.last();
        QVERIFY2(qAbs(made.time-4) < .3,qPrintable(text()));
        QVERIFY(text().contains("DelayHost=\"relay\"></RunFunction>"));
        // 新条目自动选中，删除键移除它。
        QTRY_COMPARE(view->selection(),QList<ElementRef>{made.ref});
        QTest::keyClick(view,Qt::Key_Delete);
        QTRY_COMPARE(text(),before);
        // 连续操作时，后一步等前一步解析后再执行。
        QTRY_COMPARE(view->lanes()[2].blocks.size(),3);
        view->select(view->lanes()[2].blocks[1].ref);
        for (int i=0;i<3;++i) QTest::keyClick(view,Qt::Key_Right,Qt::ShiftModifier);
        QTRY_COMPARE(item(3).delay,2.03);
        // 复制、粘贴和副本。
        QTest::keyClick(view,Qt::Key_D,Qt::ControlModifier);
        QTRY_COMPARE(tabs->index().files["Actions/Boot.xml"].elements.size(),8);
        QCOMPARE(text().count("HideNode "),2);
        for (int i=0;i<4;++i) tabs->undo();
        QTRY_COMPARE(text(),before);
        // 双击条目打开编辑表单，只改动填写的属性。
        QTRY_COMPARE(view->lanes()[2].blocks.size(),3);
        seen = false;
        QTimer::singleShot(0,&window,[&] {
            auto *dialog = dynamic_cast<EntryDialog *>(QApplication::activeModalWidget());
            if (!dialog) return;
            seen = dialog->findChild<QComboBox *>("entry_Delay")->currentText() == "2";
            if (qEnvironmentVariableIsSet("HEFW_SCREENSHOT")) dialog->grab().save("entry-edit.png");
            dialog->findChild<QComboBox *>("entry_Delay")->setCurrentText("9");
            dialog->accept();
        });
        QTest::mouseDClick(view->viewport(),Qt::LeftButton,{},centre(2,1));
        QVERIFY(seen);
        QTRY_COMPARE(text(),QString(before).replace("Delay=\"2\"","Delay=\"9\""));
        // Esc 先取消选择，再返回流程图。
        QTest::keyClick(view,Qt::Key_Escape);
        QTest::keyClick(view,Qt::Key_Escape);
        QVERIFY(!map->stage());
    }

    void flowCreate()
    {
        QTimer watchdog;
        watchUnexpectedDialogs(watchdog);
        using namespace hefw;
        QTemporaryDir dir;
        const auto project = Project::create(dir.path());
        auto put = [&](QString path,QByteArray bytes) {
            QFile f(dir.filePath(path));
            QVERIFY(QDir().mkpath(QFileInfo(f).absolutePath()));
            QVERIFY(f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size());
        };
        put("Missions/Start.xml","<mission>\n  <goals></goals>\n  <posting title=\"x\">y</posting>\n</mission>");
        QSettings settings(dir.filePath("ui.ini"),QSettings::IniFormat);
        MainWindow window(settings);
        window.show();
        window.openProject(project.file);
        auto *tabs = window.findChild<FileTabs *>();
        auto *editor = window.findChild<FlowEditor *>();
        auto *map = tabs->activeMap();
        QVERIFY(editor);
        QTRY_VERIFY(map->containsSection("Missions/Start.xml"));
        const auto source = [&](const QString &path) { return tabs->index().files.value(path).source; };
        const auto before = source("Missions/Start.xml");
        // 在任务上添加后续任务：新建文件、按要求的顺序写入引用，流程图随之延长。
        auto choose = [&](const QString &label,const QString &name) {
            QTimer::singleShot(0,&window,[&window,label,name] {
                auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
                if (!menu) return;
                for (auto *action : menu->actions())
                    if (action->text() == label) {
                        QTimer::singleShot(0,&window,[name] {
                            if (auto *input = qobject_cast<QInputDialog *>(QApplication::activeModalWidget())) { input->setTextValue(name); input->accept(); }
                        });
                        menu->close();
                        action->trigger();
                        return;
                    }
            });
            editor->run({CanvasEdit::AddMenu,{},{"Missions/Start.xml",0},-1,-1,{},map->mapToGlobal(QPoint(40,40))},map);
        };
        choose("后续任务…","Second");
        QTRY_VERIFY(map->containsSection("Missions/Second.xml"));
        QVERIFY(QFileInfo(dir.filePath("Missions/Second.xml")).isFile());
        auto text = source("Missions/Start.xml");
        QVERIFY2(text.indexOf("<nextMission>Missions/Second.xml</nextMission>") > text.indexOf("</goals>") && text.indexOf("<nextMission>") < text.indexOf("<posting"),qPrintable(text));
        choose("分支任务…","Side");
        QTRY_VERIFY(map->containsSection("Missions/Side.xml"));
        text = source("Missions/Start.xml");
        QVERIFY2(text.contains("<branch>Missions/Side.xml</branch>") && text.indexOf("<branchMissions>") > text.indexOf("</nextMission>"),qPrintable(text));
        choose("任务开始时执行的动作…","Begin");
        QTRY_VERIFY(source("Missions/Start.xml").contains("<missionStart>loadConditionalActions:Actions/Begin.xml</missionStart>"));
        QTRY_VERIFY(tabs->index().files.contains("Actions/Begin.xml"));
        QCOMPARE(tabs->index().files["Actions/Begin.xml"].kind,ResourceKind::Actions);
        for (const auto &r : tabs->index().reports) QVERIFY2(!isError(r.code),qPrintable(r.path + " " + r.message));
        // 撤销同时收回新建的文件，重做恢复。
        tabs->undo();
        QTRY_VERIFY(!QFileInfo::exists(dir.filePath("Actions/Begin.xml")));
        QTRY_VERIFY(!source("Missions/Start.xml").contains("missionStart"));
        tabs->redo();
        QTRY_VERIFY(QFileInfo::exists(dir.filePath("Actions/Begin.xml")));
        QTRY_VERIFY(source("Missions/Start.xml").contains("missionStart"));
        for (int i=0;i<3;++i) { tabs->undo(); QTest::qWait(30); }
        QTRY_COMPARE(source("Missions/Start.xml"),before);
        QVERIFY(!QFileInfo::exists(dir.filePath("Missions/Second.xml")) && !QFileInfo::exists(dir.filePath("Missions/Side.xml")));
        // 没有宿主时询问，确认后新建隐藏的宿主节点。
        put("Actions/Late.xml","<ConditionalActions><Instantly><SaveGame/></Instantly></ConditionalActions>");
        emit tabs->diskChanged();
        QTRY_VERIFY(tabs->index().files.contains("Actions/Late.xml"));
        QTimer::singleShot(0,&window,[] {
            if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()); box && box->objectName() == "createHost")
                for (auto *button : box->buttons()) if (box->buttonRole(button) == QMessageBox::AcceptRole) return button->click();
        });
        CanvasEdit late{CanvasEdit::Move,{{"Actions/Late.xml",2}},{"Actions/Late.xml",1},-2};
        late.delays = {4};
        editor->run(late,map);
        QTRY_VERIFY(source("Actions/Late.xml").contains("<SaveGame Delay=\"4\" DelayHost=\"delayHost\"/>"));
        QTRY_VERIFY(tabs->index().computers.contains("delayhost") || tabs->index().computers.contains("delayHost"));
        for (const auto &r : tabs->index().reports) QVERIFY2(!isError(r.code),qPrintable(r.path + " " + r.message));
    }

    void managers()
    {
        using namespace hefw;
        QTemporaryDir dir;
        const auto project = Project::create(dir.path());
        auto put = [&](QString path,QByteArray bytes) {
            QFile f(dir.filePath(path));
            QVERIFY(QDir().mkpath(QFileInfo(f).absolutePath()));
            QVERIFY(f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size());
        };
        put("Nodes/R.xml","<Computer id=\"relay\" name=\"Relay\">\r\n    <ports>22, 21</ports>\r\n    <!-- 主账户 -->\r\n    <account username=\"root\" password=\"a\"/>\r\n"
            "    <file path=\"home\" name=\"a.txt\">one &amp; two</file>\r\n    <DHSDaemon groupName=\"G\">\r\n        <agent name=\"K\" pass=\"p\" color=\"1,2,3\"/>\r\n    </DHSDaemon>\r\n</Computer>");
        put("Nodes/S.xml","<Computer id='second'/>");
        put("People/K.xml","<Person id=\"k\" handle=\"Kay\"/>");
        put("Factions/F.xml","<CustomFaction id=\"f\" name=\"F\"><Action ValueRequired=\"2\"/></CustomFaction>");
        QSettings settings(dir.filePath("ui.ini"),QSettings::IniFormat);
        MainWindow window(settings);
        window.resize(1300,820);
        window.show();
        window.openProject(project.file);
        auto *tabs = window.findChild<FileTabs *>();
        QTRY_VERIFY(tabs->index().files.contains("Nodes/R.xml"));
        QTRY_VERIFY(tabs->manage("Nodes/R.xml"));
        auto *page = window.findChild<ManagerPage *>();
        QVERIFY(page && page->isVisible());
        const auto source = [&](const QString &path) { return tabs->index().files.value(path).source; };
        const auto before = source("Nodes/R.xml");
        auto field = [&](const QString &key) { return static_cast<FieldEdit *>(page->findChild<QWidget *>("field_" + key)); };
        auto type = [&](const QString &key,const QString &value) {
            auto *f = field(key);
            QVERIFY2(f,qPrintable(key));
            auto *line = f->findChild<QLineEdit *>();
            QVERIFY(line);
            line->setText(value);
            f->commit();
        };
        QCOMPARE(page->findChild<QListWidget *>("managerList")->count(),2);
        QCOMPARE(field("ports@")->value(),"22, 21");
        if (qEnvironmentVariableIsSet("HEFW_SCREENSHOT")) { QTest::qWait(80); QVERIFY(window.grab().save("manager.png")); }
        // 改动只影响对应的位置。
        type("ports@","22, 80");
        QTRY_COMPARE(source("Nodes/R.xml"),QString(before).replace("22, 21","22, 80"));
        // 没有的元素自动补上，清空后移除，不留痕迹。
        type("trace@time","60");
        QTRY_VERIFY(source("Nodes/R.xml").contains("<trace time=\"60\" />"));
        QTRY_COMPARE(field("trace@time")->value(),"60");
        type("trace@time","");
        QTRY_COMPARE(source("Nodes/R.xml"),QString(before).replace("22, 21","22, 80"));
        // 连续修改多个字段，后面的等前面解析完再写入，不会丢失。
        type("portsForCrack@val","2");
        type("adminPass@pass","x\"<y");
        type("@name","New & name");
        QTRY_VERIFY(source("Nodes/R.xml").contains("name=\"New &amp; name\""));
        QVERIFY(source("Nodes/R.xml").contains("<portsForCrack val=\"2\" />"));
        QVERIFY(source("Nodes/R.xml").contains("<adminPass pass=\"x&quot;&lt;y\" />"));
        QTRY_VERIFY(page->findChild<QListWidget *>("managerList")->item(0)->text().startsWith("New & name"));
        // 卡片：编辑属性和正文，添加、移动、删除。
        auto element = [&](const QString &path,const QString &tag,int nth = 0) {
            for (const auto &e : tabs->index().files.value(path).elements) if (e.tag == tag && !nth--) return e;
            return GameElement();
        };
        type(element("Nodes/R.xml","account").uuid + "@password","secret");
        QTRY_COMPARE(element("Nodes/R.xml","account").attributes["password"],"secret");
        QVERIFY(source("Nodes/R.xml").contains("<!-- 主账户 -->"));
        auto *body = field(element("Nodes/R.xml","file").uuid + "@");
        QVERIFY(body && body->value() == "one & two");
        body->findChild<QPlainTextEdit *>()->setPlainText("第一行\n<b>");
        body->commit();
        QTRY_COMPARE(element("Nodes/R.xml","file").text,"第一行\n<b>");
        auto press = [&](const QString &section) {
            for (auto *button : page->findChildren<QToolButton *>("managerAdd"))
                if (button->property("section") == section && button->isVisibleTo(page)) { button->click(); return; }
            QFAIL(qPrintable(section));
        };
        press("账户");
        QTRY_COMPARE(source("Nodes/R.xml").count("<account"),2);
        auto choose = [&](const QString &tag) {
            QTimer::singleShot(0,&window,[tag] {
                auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
                if (!menu) return;
                for (auto *action : menu->actions()) if (action->text().section(' ',0,0) == tag) { menu->close(); action->trigger(); return; }
                menu->close();
            });
        };
        choose("IRCDaemon");
        press("服务");
        QTRY_VERIFY(source("Nodes/R.xml").contains("<IRCDaemon name=\"IRC\">"));
        // 代理人在 DHSDaemon 的卡片内继续编辑。
        type(element("Nodes/R.xml","agent").uuid + "@pass","q");
        QTRY_COMPARE(element("Nodes/R.xml","agent").attributes["pass"],"q");
        for (auto *button : page->findChildren<QToolButton *>("cardDelete"))
            if (button->parentWidget()->property("tag") == "DHSDaemon") { button->click(); break; }
        QTRY_VERIFY(!source("Nodes/R.xml").contains("DHSDaemon"));
        for (int i=0;i<30 && source("Nodes/R.xml") != before;++i) { tabs->undo(); QTest::qWait(40); }
        QCOMPARE(source("Nodes/R.xml"),before);
        // 人物：逐级补齐容器。
        QVERIFY(tabs->manage("People/K.xml"));
        type("Medical/Blood@","AB");
        type("Birthplace@name","上海");
        press("学历");
        QTRY_VERIFY(source("People/K.xml").contains("<Degree uni="));
        QVERIFY2(element("People/K.xml","Blood").text == "AB" && element("People/K.xml","Birthplace").attributes["name"] == "上海",qPrintable(source("People/K.xml")));
        QCOMPARE(tabs->index().files["People/K.xml"].elements.at(element("People/K.xml","Degree").parent).tag,"Degrees");
        // 任务：邮件、流程和公告。
        QVERIFY(tabs->manage("Missions/Start.xml"));
        type("email/subject@","新主题");
        type("nextMission@","Missions/Start.xml");
        type("posting@title","公开标题");
        QTRY_COMPARE(element("Missions/Start.xml","posting").attributes["title"],"公开标题");
        QCOMPARE(element("Missions/Start.xml","subject").text,"新主题");
        // 邮件必须在公告之后，这是游戏读取的顺序。
        QVERIFY(source("Missions/Start.xml").indexOf("<posting") < source("Missions/Start.xml").indexOf("<email"));
        // 扩展信息。
        QVERIFY(tabs->manage("ExtensionInfo.xml"));
        type("StartingVisibleNodes@","relay,second");
        type("Language@","zh-cn");
        type("AllowSaves@","");
        QTRY_VERIFY(!source("ExtensionInfo.xml").contains("AllowSaves"));
        QCOMPARE(element("ExtensionInfo.xml","StartingVisibleNodes").text,"relay,second");
        QCOMPARE(element("ExtensionInfo.xml","Language").text,"zh-cn");
        if (qEnvironmentVariableIsSet("HEFW_SCREENSHOT")) { QTest::qWait(80); QVERIFY(window.grab().save("manager-info.png")); }
        // 新建阵营时一并在扩展信息中登记。
        page->setKind(ResourceKind::Faction);
        QTimer::singleShot(0,&window,[] {
            if (auto *input = qobject_cast<QInputDialog *>(QApplication::activeModalWidget())) { input->setTextValue("rebels"); input->accept(); }
        });
        page->findChild<QToolButton *>("managerNew")->click();
        QTRY_COMPARE(page->path(),"Factions/rebels.xml");
        QVERIFY(source("ExtensionInfo.xml").contains("<Faction>Factions/rebels.xml</Faction>"));
        for (const auto &r : tabs->index().reports) QVERIFY2(!isError(r.code) || r.path == "Factions/F.xml",qPrintable(r.path + " " + r.code + " " + r.message));
        // 保存快捷键先提交正在输入的内容。
        field("@name")->findChild<QLineEdit *>()->setText("Rebels");
        QVERIFY(tabs->saveCurrent());
        QTRY_VERIFY(source("Factions/rebels.xml").contains("name=\"Rebels\""));
    }

    void netMap()
    {
        using namespace hefw;
        QTemporaryDir dir;
        QVERIFY(Project::create(dir.path()).error.isEmpty());
        auto put = [&](QString path,QByteArray bytes) {
            QFile f(dir.filePath(path));
            QVERIFY(QDir().mkpath(QFileInfo(f).absolutePath()));
            QVERIFY(f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size());
        };
        // 文件夹中的文件先于子文件夹载入，link 只认已载入的节点。
        put("Nodes/b.xml","<Computer id='b' name='B' ip='1.2.3.4'><link target='a'/><link target='z'/><dlink target='1.2.3.5'/></Computer>");
        put("Nodes/a.xml","<Computer id='a'/>");
        put("Nodes/A0/z.xml","<Computer id='z' ip='1.2.3.5'/>");
        put("Nodes/near.xml","<Computer id='near'><positionNear target='a' position='2' total='8' force='true'/></Computer>");
        const auto index = VanillaAdapter::scan(dir.path(),{});
        const auto map = NetLayout::build(index);
        QCOMPARE(map.order,QStringList({"playercomp","a","b","near","z","jmail"}));
        QCOMPARE(map.nodes["b"].links,QStringList({"a","z"}));
        QCOMPARE(map.nodes["jmail"].location,QPointF(.8,.2));
        // 总数少于 20 时换算为 30 等分，序号从 1 开始。
        const auto a = map.nodes["a"].location, near = map.nodes["near"].location;
        const double angle = 11/30. * 2 * M_PI;
        const QPointF expected(a.x() + std::cos(angle) * .066, a.y() + std::sin(angle) * .066 * 1.9);
        if (QRectF(0,0,1,1).contains(expected)) QVERIFY(QLineF(near,expected).length() < 1e-9);
        QVERIFY(QRectF(0,0,1,1).contains(near));
        // 位置稳定，互不重叠。
        const auto again = NetLayout::build(index);
        for (const auto &id : map.order) QCOMPARE(again.nodes[id].location,map.nodes[id].location);
        QVERIFY(QLineF(map.nodes["a"].location,map.nodes["b"].location).length() > .075);
        // 网格按载入顺序，顺序网格按发现顺序。
        const QStringList seen{"z","a"};
        QVERIFY(map.position("a","grid",seen).y() < map.position("b","grid",seen).y());
        QVERIFY(map.position("z","seqgrid",seen).y() < map.position("a","seqgrid",seen).y());
        for (const auto *sort : {"scatter","grid","seqgrid","chaos","unknown"})
            for (const auto &id : map.order) QVERIFY(QRectF(0,0,1,1).contains(map.position(id,sort,seen)));
    }

    void nodeSystem()
    {
        using namespace hefw;
        QTemporaryDir dir;
        auto put = [&](QString path,QByteArray data) {
            QFile file(dir.filePath(path));
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write(data),data.size());
        };
        put("ExtensionInfo.xml","<ExtensionInfo><Name>Demo</Name><StartingVisibleNodes>a</StartingVisibleNodes>"
            "<StartingActions>boot.xml</StartingActions></ExtensionInfo>");
        put("a.xml","<Computer id='a' name='Relay'><dlink target='b'/><ports>22, 80</ports>"
            "<Memory><Data><Block>node:c</Block></Data></Memory><IRCDaemon name='Relay Chat'/>"
            "<file path='bin' name='Custom.exe'>#UNKNOWN#</file>"
            "<file path='home/inbox' name='note 1.txt'>Hello &amp; &lt;tag&gt; 10.0.0.2</file>"
            "<encryptedFile path='sys' name='x'>hidden</encryptedFile></Computer>");
        put("c.xml","<Computer id='c' ip='10.0.0.3'/>");
        put("b.xml","<Computer id='b' ip='10.0.0.2'><dlink target='a'/><file path='home' name='b.txt'>B</file></Computer>");
        put("boot.xml","<ConditionalActions><Instantly><AddAsset TargetComp='a' TargetFolderpath='log' FileName='events' FileContents='start'/>"
            "<AppendToFile TargetComp='a' TargetFolderpath='log' TargetFilename='events'>!</AppendToFile></Instantly></ConditionalActions>");
        const auto project = Project::importExtension(dir.path());
        QSettings settings(dir.filePath("ui.ini"),QSettings::IniFormat);
        MainWindow window(settings);
        window.resize(1480,900);
        window.show();
        window.openProject(project.file);
        auto *host = window.findChild<SimulationHost *>();
        QTRY_VERIFY(host->sim.shown.contains("a"));
        auto &s = host->sim;
        window.findChild<QToolButton *>("playButton")->click();
        auto *page = window.findChild<GamePage *>();
        page->visit("a.xml");
        QVERIFY(!s.shown.contains("b"));
        page->findChild<QToolButton *>("gameScan")->click();
        QVERIFY(s.shown.contains("b"));
        QCOMPARE(s.volumes["a"]["/log/events"].text,"start!");
        auto *tree = page->findChild<QTreeWidget *>("nodeFiles");
        auto *input = page->findChild<QLineEdit *>("nodeCommand");
        auto *text = page->findChild<QPlainTextEdit *>("nodeFileText");
        QVERIFY(tree->isVisible() && input->isVisible());
        auto select = [&](QString file) {
            const auto items = tree->findItems(file,Qt::MatchExactly|Qt::MatchRecursive);
            QCOMPARE(items.size(),1);
            tree->setCurrentItem(items.first());
        };
        auto enter = [&](QString line) { input->setText(line); QTest::keyClick(input,Qt::Key_Return); };
        select("x");
        QVERIFY(!text->toPlainText().contains("hidden"));
        select("note 1.txt");
        QCOMPARE(text->toPlainText(),"Hello & <tag> 10.0.0.2");
        auto complete = [&](QString line) {
            input->setText(line);
            QTest::keyClick(input,Qt::Key_Tab);
            return input->text();
        };
        QCOMPARE(complete("sca"),"scan");
        QCOMPARE(complete("run MemV"),"run MemView.exe");
        QCOMPARE(complete("cd /ho"),"cd /home/");
        enter("cd /home/inbox");
        QCOMPARE(complete("cat no"),"cat note 1.txt");
        enter("cat note 1.txt");
        QCOMPARE(s.console.last(),text->toPlainText());
        auto *views=page->findChild<QTabWidget *>("nodeViews");
        QVERIFY(views);
        QCOMPARE(page->findChild<QTreeWidget *>("nodeDaemons")->topLevelItemCount(),1);
        page->findChild<QToolButton *>("nodeAnalyse")->click();
        QVERIFY(host->playing());
        host->play(false);
        QCOMPARE(s.usedRam(),128);
        QCOMPARE(s.processes.size(),1);
        host->step();
        QCOMPARE(s.usedRam(),0);
        QCOMPARE(s.clues.size(),1);
        QCOMPARE(s.clues.first().node,"b");
        QVERIFY(!s.shown.contains("c"));
        enter("MemView.exe");
        enter("MemView.exe");
        enter("LinkScan.exe");
        host->play(false);
        QCOMPARE(s.usedRam(),512);
        QCOMPARE(s.processes.size(),2);
        enter("kill 2");
        QCOMPARE(s.usedRam(),256);
        views->setCurrentIndex(2);
        QCOMPARE(page->findChild<QTreeWidget *>("nodeProcesses")->topLevelItemCount(),1);
        host->step();
        QVERIFY(s.shown.contains("c"));
        QCOMPARE(s.clues.size(),2);
        views->setCurrentIndex(3);
        QCOMPARE(page->findChild<QTreeWidget *>("nodeClues")->topLevelItemCount(),2);
        views->setCurrentIndex(0);
        enter("Custom.exe");
        host->play(false);
        QCOMPARE(s.processes.first().kind,Simulation::Process::Preview);
        host->step();
        QVERIFY(s.console.last().contains("#UNKNOWN#"));
        enter("run Unknown.exe");
        QVERIFY(s.processes.isEmpty());
        enter("TraceFile.exe /sys/x");
        QVERIFY(s.processes.isEmpty());
        select("note 1.txt");
        if (qEnvironmentVariableIsSet("HEFW_SCREENSHOT")) {
            enter("MemView.exe");
            QTest::qWait(550);
            QVERIFY(window.grab().save("node-system.png"));
            host->play(false);
            host->step();
        }
        enter("scp note 1.txt");
        QVERIFY(s.volumes["playercomp"].contains("/home/note 1.txt"));
        enter("rm note 1.txt");
        QVERIFY(!s.volumes["a"].contains("/home/inbox/note 1.txt"));
        enter("connect 10.0.0.2");
        QCOMPARE(s.connected,"b");
        QCOMPARE(s.cwd,"/");
        QCOMPARE(text->toPlainText(),"B");
        host->reset();
        QVERIFY(s.volumes["a"].contains("/home/inbox/note 1.txt"));
        QVERIFY(!s.shown.contains("b") && s.console.isEmpty());
        QVERIFY(s.clues.isEmpty() && s.processes.isEmpty());
        host->command("connect a");
        host->command("MemView.exe");
        QTRY_VERIFY_WITH_TIMEOUT(!host->playing(),10000);
        QVERIFY(s.shown.contains("c"));
        QCOMPARE(s.now,4.);
    }

    // 路线由模拟推算，步骤的含义与 GameTestPlugin.cs 一致。
    void gameTestRoute()
    {
        using namespace hefw;
        QTemporaryDir dir;
        auto put = [&](QString path,QByteArray bytes) {
            QFile f(dir.filePath(path));
            QVERIFY(QDir().mkpath(QFileInfo(f).absolutePath()));
            QVERIFY(f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size());
        };
        auto mission = [&](const char *name,QByteArray goals,QByteArray next,QByteArray extra = {}) {
            put(QString("Missions/%1.xml").arg(name),"<mission id='m'><goals>"+goals+"</goals>"+extra+"<nextMission>"+next+"</nextMission>"
                "<email><sender>K</sender><subject>S</subject><body>B</body></email></mission>");
        };
        put("ExtensionInfo.xml","<HacknetExtension><Name>T</Name><StartingVisibleNodes>Relay</StartingVisibleNodes><StartingMission>Missions/A.xml</StartingMission>"
            "<StartingActions>Actions/Boot.xml</StartingActions></HacknetExtension>");
        put("Nodes/relay.xml","<Computer id='Relay' name='R'/>");
        put("Nodes/vault.xml","<Computer id='vault' name='V'/>");
        put("Nodes/irc.xml","<Computer id='irc' name='I'><IRCDaemon name='C'/></Computer>");
        put("Nodes/dhs.xml","<Computer id='dhs' name='D'><DHSDaemon groupName='G'/></Computer>");
        // A 到 B：B 需要 Flag，来自连接 vault。
        mission("A","<goal type='getadmin' target='relay'/>","Missions/B.xml");
        mission("B","<goal type='hasflag' target='open'/><goal type='hasflag' target='ghost'/>","Missions/C.xml","<branchMissions><branch>Missions/Side.xml</branch></branchMissions>");
        // C 结束后没有后续任务，由延迟动作载入 D。
        mission("C","","NONE","<missionEnd>loadConditionalActions:Actions/Late.xml</missionEnd>");
        mission("D","","NONE","<missionEnd>loadConditionalActions:Actions/Board.xml</missionEnd>");
        mission("Side","<goal type='getadmin' target='vault'/>","Missions/SideNext.xml");
        mission("SideNext","","NONE","<branchMissions><branch>Missions/Deep.xml</branch></branchMissions>");
        mission("Deep","","NONE");
        mission("Job","","NONE","<missionEnd>loadConditionalActions:Actions/AfterJob.xml</missionEnd>");
        mission("Last","<goal type='delay' time='5'/>","NONE");
        mission("Alone","","NONE");
        put("Missions/Auto.xml","<mission id='m' activeCheck='true'><goals/><nextMission>Missions/Last.xml</nextMission></mission>");
        put("Actions/Boot.xml","<ConditionalActions><OnConnect target='vault'><RunFunction FunctionName='addFlags:open'/></OnConnect></ConditionalActions>");
        put("Actions/Late.xml","<ConditionalActions><Instantly><LoadMission MissionName='Missions/D.xml' Delay='30' DelayHost='irc'/></Instantly></ConditionalActions>");
        put("Actions/Board.xml","<ConditionalActions><Instantly><AddMissionToHubServer MissionFilepath='Missions/Job.xml' TargetComp='dhs'/></Instantly></ConditionalActions>");
        put("Actions/AfterJob.xml","<ConditionalActions><OnDisconnect target='irc'><LoadMission MissionName='Missions/Auto.xml'/></OnDisconnect></ConditionalActions>");
        const auto index = VanillaAdapter::scan(dir.path(),{},{},true);
        auto text = [](const Route &r) {
            QStringList out;
            for (const auto &s : r.steps) out << QStringList{s.kind + (s.admin ? "+" : ""),QFileInfo(s.mission).baseName(),s.node,QFileInfo(s.branch).baseName(),
                QFileInfo(s.contract).baseName(),s.flag,QFileInfo(s.until).baseName()}.join(' ').simplified();
            return out;
        };
        auto find = [&](const char *name) { return Route::find(index,QString("Missions/%1.xml").arg(name)); };
        // 起始任务不需要跳转。
        for (const auto &r : {Route::find(index,{}),find("A")}) {
            QVERIFY(r.found && !r.jump() && r.missions.isEmpty());
            QCOMPARE(r.arrive,"Missions/A.xml");
        }
        auto r = find("B");
        QVERIFY(r.found && r.jump());
        // 节点 ID 使用文件中的写法，游戏区分大小写。
        QCOMPARE(text(r),QStringList({"visit+ A Relay","delays","solve A","finish A"}));
        QCOMPARE(r.missions,QStringList({"Missions/A.xml"}));
        r = find("C");
        QCOMPARE(text(r).mid(4),QStringList({"visit B vault","delays","delays","flag B ghost","solve B","finish B"}));
        QCOMPARE(r.assumed,QStringList({"ghost"}));
        QCOMPARE(r.missions,QStringList({"Missions/A.xml","Missions/B.xml"}));
        // 延迟动作载入的任务，等到它出现为止。
        r = find("D");
        QVERIFY(r.found);
        QCOMPARE(text(r).last(),"delays D");
        QCOMPARE(r.missions.size(),3);
        // 分支任务停在提供分支的任务。
        r = find("Side");
        QCOMPARE(r.arrive,"Missions/B.xml");
        QCOMPARE(r.missions,QStringList({"Missions/A.xml"}));
        r = find("SideNext");
        QCOMPARE(text(r).last(),"finish B Side");
        QCOMPARE(r.missions,QStringList({"Missions/A.xml","Missions/Side.xml"}));
        // 旧版 Pathfinder 在回信完成分支后清空后续任务的分支，因此走不到。
        r = find("Deep");
        QVERIFY(r.found);
        QCOMPARE(r.arrive,"Missions/SideNext.xml");
        QVERIFY(!Route::find(index,"Missions/Deep.xml",nullptr,true).found);
        // DHS 合约，以及完成合约后由断开连接载入的任务。
        r = find("Job");
        QCOMPARE(r.steps.last().kind,"accept");
        QCOMPARE(text(r).last(),"accept dhs Job");
        r = find("Last");
        QVERIFY(r.found);
        QCOMPARE(text(r).last(),"visit irc");
        QVERIFY(text(r).contains("submit Job dhs"));
        QCOMPARE(r.arrive,"Missions/Last.xml");
        r = find("Auto");
        QVERIFY(r.found && r.passing);
        QCOMPARE(r.arrive,"Missions/Last.xml");
        // 剧情中没有引用的任务直接载入。
        r = find("Alone");
        QVERIFY(!r.found && r.jump());
        QCOMPARE(text(r),QStringList({"load A Alone"}));
        const auto plan = r.plan("x","/p","/s");
        QCOMPARE(plan["target"].toString(),"Missions/Alone.xml");
        QVERIFY(plan["jump"].toBool());
        QCOMPARE(plan["steps"].toArray().at(0).toObject()["contract"].toString(),"Missions/Alone.xml");
    }

    // 计时目标和自动完成的任务随延迟动作一起推进。
    void gameTestTimedRoute()
    {
        using namespace hefw;
        QTemporaryDir dir;
        auto put = [&](QString path,QByteArray bytes) {
            QFile f(dir.filePath(path));
            QVERIFY(QDir().mkpath(QFileInfo(f).absolutePath()));
            QVERIFY(f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size());
        };
        put("ExtensionInfo.xml","<HacknetExtension><Name>T</Name><StartingMission>Missions/Intro.xml</StartingMission><StartingActions>Actions/Boot.xml</StartingActions></HacknetExtension>");
        put("Nodes/irc.xml","<Computer id='irc' name='I'><IRCDaemon name='C'/></Computer>");
        put("Nodes/dhs.xml","<Computer id='dhs' name='D'><DHSDaemon groupName='G'/></Computer>");
        put("Missions/Intro.xml","<mission id='m'><goals><goal type='getstring' target='x'/></goals><missionEnd>loadConditionalActions:Actions/End.xml</missionEnd><nextMission>NONE</nextMission></mission>");
        put("Actions/End.xml","<ConditionalActions><Instantly><RunFunction FunctionName='addFlags:one'/></Instantly></ConditionalActions>");
        put("Actions/Boot.xml","<ConditionalActions><HasFlags requiredFlags='one'><AddIRCMessage Author='K' TargetComp='irc' Delay='1'>a</AddIRCMessage>"
            "<AddIRCMessage Author='K' TargetComp='irc' Delay='5'>b</AddIRCMessage><LoadMission MissionName='Missions/Contract.xml'/>"
            "<AddMissionToHubServer MissionFilepath='Missions/Heist.xml' TargetComp='dhs'/></HasFlags></ConditionalActions>");
        put("Missions/Contract.xml","<mission id='c' activeCheck='true'><goals><goal type='delay' time='1'/></goals><nextMission>NONE</nextMission></mission>");
        // 自动检查的 DHS 合约由游戏直接结束，不必回频道提交。
        put("Missions/Heist.xml","<mission id='h' activeCheck='true'><goals><goal type='hasflag' target='keys'/></goals><nextMission>Missions/Race.xml</nextMission>"
            "<posting title='Heist'>P</posting></mission>");
        // 限时动作会换掉任务，应当赶在它之前完成。
        put("Missions/Race.xml","<mission id='r'><goals><goal type='getstring' target='y'/></goals><missionStart>loadConditionalActions:Actions/Timer.xml</missionStart>"
            "<nextMission>Missions/Won.xml</nextMission></mission>");
        put("Actions/Timer.xml","<ConditionalActions><Instantly><LoadMission MissionName='Missions/Lost.xml' Delay='60' DelayHost='irc'/></Instantly></ConditionalActions>");
        put("Missions/Won.xml","<mission id='w'><goals/><nextMission>NONE</nextMission></mission>");
        put("Missions/Lost.xml","<mission id='l'><goals/><nextMission>NONE</nextMission></mission>");
        const auto index = VanillaAdapter::scan(dir.path(),{},{},true);

        Simulation sim;
        sim.reset(index);
        sim.finish();
        QCOMPARE(sim.mission,"Missions/Contract.xml");
        const int count = sim.missionsDone;
        while (sim.scheduled() && !sim.mission.isEmpty()) sim.advance();
        QVERIFY(sim.mission.isEmpty());
        QCOMPARE(sim.missionsDone,count+1);
        QVERIFY(sim.accept("dhs",0).isEmpty());
        QCOMPARE(sim.contractHost,"dhs");
        sim.changeFlags("keys",true);
        while (sim.mission == "Missions/Heist.xml" && sim.scheduled()) sim.advance();
        sim.advanceTo(sim.now);
        QCOMPARE(sim.mission,"Missions/Race.xml");
        QVERIFY(sim.contractHost.isEmpty());

        auto find = [&](const char *name) { return Route::find(index,QString("Missions/%1.xml").arg(name)); };
        auto r = find("Contract");
        QVERIFY(r.found && !r.passing);
        QCOMPARE(r.arrive,"Missions/Contract.xml");
        r = find("Heist");
        QVERIFY(r.found);
        QCOMPARE(r.missions,QStringList({"Missions/Intro.xml","Missions/Contract.xml"}));
        QCOMPARE(r.steps.last().kind,"accept");
        // 合约要在上一项任务自行完成之后接取。
        const auto ends = std::find_if(r.steps.cbegin(),r.steps.cend(),[](const auto &s) { return s.ends; });
        QVERIFY(ends != r.steps.cend());
        QCOMPARE(ends->kind,"delays");
        QCOMPARE(ends->mission,"Missions/Contract.xml");
        QVERIFY(ends->until.isEmpty());
        QVERIFY(r.steps.last().mission.isEmpty());
        const auto steps = r.plan("x","/p","/s")["steps"].toArray();
        QVERIFY(steps.at(int(ends - r.steps.cbegin())).toObject()["ends"].toBool());
        r = find("Won");
        QVERIFY(r.found);
        QCOMPARE(r.arrive,"Missions/Won.xml");
        QVERIFY(!r.missions.contains("Missions/Lost.xml"));
        QVERIFY(std::none_of(r.steps.cbegin(),r.steps.cend(),[](const auto &s) { return s.kind == "submit"; }));
        r = find("Lost");
        QVERIFY(r.found);
        QCOMPARE(r.arrive,"Missions/Lost.xml");
        QCOMPARE(r.steps.last().until,"Missions/Lost.xml");
        QVERIFY(!r.steps.last().ends);
    }

    void gameTest()
    {
        using namespace hefw;
        QTemporaryDir dir, steam;
        const auto project = Project::create(dir.path());
        auto put = [&](const QTemporaryDir &at,QString path,QByteArray bytes) {
            QFile f(at.filePath(path));
            QVERIFY(QDir().mkpath(QFileInfo(f).absolutePath()));
            QVERIFY(f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size());
        };
        put(dir,"ExtensionInfo.xml","<HacknetExtension><Name>T</Name><StartingVisibleNodes>relay</StartingVisibleNodes><StartingMission>Missions/A.xml</StartingMission>"
            "<Faction>Factions/F.xml</Faction></HacknetExtension>");
        put(dir,"Nodes/relay.xml","<Computer id='relay' name='Relay'/>");
        put(dir,"Factions/F.xml","<CustomFaction id='f' name='F' playerVal='0'/>");
        for (const auto &[name,next] : {std::pair{"A","Missions/B.xml"},{"B","Missions/C.xml"},{"C","NONE"}})
            put(dir,QString("Missions/%1.xml").arg(name),QByteArray("<mission id='m'><goals><goal type='getadmin' target='relay'/></goals><nextMission>")+next+
                "</nextMission><email><sender>K</sender><subject>"+name+"</subject><body>B</body></email></mission>");
        QSettings settings(dir.filePath("ui.ini"),QSettings::IniFormat);
        const QString mark = "BepInEx.Hacknet";
        const QByteArray patched = "MZ" + QByteArray(reinterpret_cast<const char *>(mark.utf16()),mark.size()*2);

        // 选择程序时说明不能使用的原因。
        put(steam,"Hacknet.exe","MZ");
        QVERIFY(GameTest::check({}).contains("还没有选择"));
        QVERIFY(GameTest::check(steam.filePath("none.exe")).contains("找不到"));
        QVERIFY(GameTest::check(steam.filePath("Hacknet.exe")).contains("BepInEx/core/0Harmony.dll"));
        for (const auto *name : {"FNA.dll","BepInEx/core/0Harmony.dll","BepInEx/core/BepInEx.Core.dll","BepInEx/core/BepInEx.Hacknet.dll","HacknetPathfinder.exe"}) put(steam,name,"MZ");
        QVERIFY(GameTest::check(steam.filePath("Hacknet.exe")).contains("原版"));
        QVERIFY(GameTest::check(steam.filePath("HacknetPathfinder.exe")).isEmpty());
        put(steam,"Hacknet.exe",patched);
        QVERIFY(GameTest::check(steam.filePath("Hacknet.exe")).isEmpty());
        QVERIFY(!GameTest::clearsBranches({}));
        put(steam,"BepInEx/plugins/PathfinderAPI.dll","MZ");
        QVERIFY(GameTest::clearsBranches(steam.filePath("Hacknet.exe")));
        put(steam,"BepInEx/plugins/PathfinderAPI.dll","MZ KeepBranchesOnMailMissionCompletion");
        QVERIFY(!GameTest::clearsBranches(steam.filePath("Hacknet.exe")));
        QCOMPARE(GameTest::libraries("\"libraryfolders\"{\"0\"{\"path\"\t\t\"D:\\\\Steam 库\" \"label\" \"\"} \"1\"{ \"path\" \"E:\\\\G\" }}"),
                 QStringList({QDir::fromNativeSeparators("D:\\Steam 库"),QDir::fromNativeSeparators("E:\\G")}));

        MainWindow window(settings);
        window.resize(1500,900);
        window.show();
        window.openProject(project.file);
        auto *tabs = window.findChild<FileTabs *>();
        QTRY_VERIFY(tabs->index().files.contains("Missions/C.xml"));
        auto *map = tabs->visibleMap();
        QTRY_VERIFY(map && map->containsSection("Missions/C.xml"));
        auto *test = window.findChild<GameTest *>();
        auto *panel = window.findChild<GameTestPanel *>();
        QVERIFY(test && panel);
        auto label = [&](const char *name) { return panel->findChild<QLabel *>(name)->text(); };
        QVERIFY(!panel->findChild<QToolButton *>("gameTestStop")->isEnabled());

        // 流程图右键任务打开确认框，没有可用的游戏时不能启动。
        auto menu = [&](const QString &path) {
            QMenu m;
            emit map->nodeMenu(&m,{path,0});
            auto *action = m.findChild<QAction *>("testInGame");
            if (action) action->trigger();
            return action != nullptr;
        };
        bool seen = false;
        auto dialog = [&](bool launch, auto check) {
            seen = false;
            QTimer::singleShot(0,&window,[&,launch,check] {
                auto *d = window.findChild<GameTestDialog *>();
                QVERIFY(d);
                auto *start = d->findChild<QPushButton *>("gameTestStart");
                QTRY_VERIFY(!d->findChild<QLabel *>("gameTestSummary")->text().contains("正在"));
                check(d,start);
                seen = true;
                if (launch && start->isEnabled()) start->click();
                else d->reject();
            });
        };
        QVERIFY(!menu("Nodes/relay.xml"));
        // 使用不可用的测试路径，避免自动检测到本机已安装的游戏。
        const auto unavailable = steam.filePath("none.exe");
        test->setProgram(unavailable);
        dialog(false,[&](GameTestDialog *d,QPushButton *start) {
            QVERIFY(!start->isEnabled());
            QCOMPARE(d->findChild<QListWidget *>("gameTestMissions")->count(),1);
            QVERIFY(d->findChild<QLabel *>("gameTestCheck")->text().contains("找不到"));
            if (qEnvironmentVariableIsSet("HEFW_SCREENSHOT")) {
                test->setProgram(steam.filePath("HacknetPathfinder.exe"));
                QTest::qWait(50);
                d->grab().save("gametest-dialog.png");
                test->setProgram(unavailable);
            }
        });
        QVERIFY(menu("Missions/B.xml"));
        QVERIFY(seen);
        QCOMPARE(test->state().phase,GameTest::Idle);

        // 选好之后可以启动。这里的游戏文件是空壳，插件无法编译，应当说明原因。
        test->setProgram(steam.filePath("HacknetPathfinder.exe"));
        QCOMPARE(settings.value("gameTest/program").toString(),steam.filePath("HacknetPathfinder.exe"));
        dialog(true,[&](GameTestDialog *,QPushButton *start) { QVERIFY(start->isEnabled()); });
        QVERIFY(menu("Missions/B.xml"));
        QVERIFY(seen);
        QVERIFY(panel->isVisible());
        QTRY_COMPARE_WITH_TIMEOUT(test->state().phase,GameTest::Failed,30000);
        QVERIFY(!label("gameTestProblem").isEmpty());
        QVERIFY(!test->running());

        // 以下用测试程序自身代替游戏，按插件的格式写状态。
        const auto route = Route::find(tabs->index(),"Missions/B.xml");
        QVERIFY(route.found && route.jump());
        const auto fake = QCoreApplication::applicationFilePath();
        auto play = [&](const char *mode) {
            qputenv("HEFW_FAKE_GAME",mode);
            test->launch(fake,{},route,dir.path());
            qunsetenv("HEFW_FAKE_GAME");
        };
        map->scene()->clearSelection();
        const auto before = map->mapToScene(QPoint());
        play("play");
        QVERIFY(test->running());
        QTRY_COMPARE_WITH_TIMEOUT(test->state().phase,GameTest::Ready,10000);
        QCOMPARE(test->state().mission,"Missions/B.xml");
        // 标出当前任务，但不改变选中内容和视图位置。
        QCOMPARE(map->live(),"Missions/B.xml");
        QVERIFY(map->marked());
        QVERIFY(map->scene()->selectedItems().isEmpty());
        QCOMPARE(map->mapToScene(QPoint()),before);
        auto *tree = panel->findChild<QTreeWidget *>("gameTestState");
        QStringList groups;
        for (int i = 0; i < tree->topLevelItemCount(); ++i) groups << tree->topLevelItem(i)->text(0);
        QCOMPARE(groups,QStringList({"需要留意 (1)","跳转时没有执行的动作 (1)","Flag (2)","阵营 (1)","可见节点 (1)"}));
        if (qEnvironmentVariableIsSet("HEFW_SCREENSHOT")) {
            QTest::qWait(100);
            window.grab().save("gametest.png");
            map->zoom(20);
            QTest::qWait(100);
            window.grab().save("gametest-far.png");
            map->zoom(100);
        }
        // 重建画布后标记仍在，大小写与磁盘不同的路径也能对应。
        map->repaint();
        QVERIFY(map->marked());
        QTRY_COMPARE_WITH_TIMEOUT(map->live(),"Missions/C.xml",10000);
        QVERIFY(label("gameTestStatus").contains("missions/c.xml"));
        QVERIFY(label("gameTestProblem").contains("与推算不同"));
        QVERIFY(panel->findChild<QToolButton *>("gameTestLocate")->isEnabled());
        panel->findChild<QToolButton *>("gameTestStop")->click();
        QTRY_COMPARE_WITH_TIMEOUT(test->state().phase,GameTest::Ended,10000);
        QVERIFY(map->live().isEmpty() && !map->marked());
        // 意外退出，以及插件没有运行。
        play("crash");
        QTRY_COMPARE_WITH_TIMEOUT(test->state().phase,GameTest::Failed,10000);
        QVERIFY(label("gameTestProblem").contains("代码 3"));
        play("silent");
        QTRY_COMPARE_WITH_TIMEOUT(test->state().phase,GameTest::Failed,10000);
        QVERIFY(label("gameTestProblem").contains("插件没有运行"));
        // 换成别的项目后不再标记。
        play("play");
        QTRY_COMPARE_WITH_TIMEOUT(map->live(),"Missions/B.xml",10000);
        test->stop();
        QTRY_VERIFY_WITH_TIMEOUT(!test->running(),10000);
    }

    void gamePreview()
    {
        using namespace hefw;
        QTemporaryDir dir;
        const auto project = Project::create(dir.path());
        auto put = [&](QString path,QByteArray bytes) {
            QFile f(dir.filePath(path));
            QVERIFY(QDir().mkpath(QFileInfo(f).absolutePath()));
            QVERIFY(f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size());
        };
        put("ExtensionInfo.xml","<HacknetExtension>\n<Name>T</Name>\n<StartingVisibleNodes>relay</StartingVisibleNodes>\n<StartingMission>Missions/Start.xml</StartingMission>\n"
            "<StartingActions>Actions/Boot.xml</StartingActions>\n<Faction>Factions/F.xml</Faction>\n</HacknetExtension>");
        put("Missions/Start.xml","<mission id='s'><goals><goal type='getadmin' target='relay'/><goal type='filedownload' target='relay' file='a' path='home'/></goals>"
            "<missionStart>setFaction:f</missionStart><missionEnd val='1'>addFlags:done</missionEnd><nextMission>Missions/Next.xml</nextMission>"
            "<email><sender>K</sender><subject>第一封</subject><body>正文 &lt;1&gt;</body><attachments><link comp='irc'/><note title='N'>note text</note></attachments></email></mission>");
        put("Missions/Next.xml","<mission id='n'><goals/><missionStart>addFlags:next</missionStart><nextMission IsSilent='true'>NONE</nextMission>"
            "<email><sender>K</sender><subject>安静</subject><body>b</body></email></mission>");
        put("Missions/Job.xml","<mission id='j'><goals><goal type='hasflag' target='jobdone'/></goals><missionEnd>addFlags:jobend</missionEnd><nextMission>NONE</nextMission>"
            "<posting title='送货'>说明</posting><email><sender>K</sender><subject>合约</subject><body>细节</body><attachments/></email></mission>");
        put("Factions/F.xml","<CustomFaction id='f' name='F' playerVal='0'><Action ValueRequired='1'><RunFunction FunctionName='addFlags:ranked'/></Action></CustomFaction>");
        put("Nodes/relay.xml","<Computer id='relay' name='Relay'><dlink target='irc'/></Computer>");
        put("Nodes/irc.xml","<Computer id='irc' name='IRC'><IRCDaemon name='Chat'><user name='Kay' color='255,0,0'/><post user='Kay'>早先的消息</post></IRCDaemon></Computer>");
        put("Nodes/dhs.xml","<Computer id='dhs' name='DHS'><DHSDaemon groupName='组' allowContractAbbandon='true'><agent name='Kay' pass='1' color='0,255,0'/></DHSDaemon></Computer>");
        put("Actions/Boot.xml","<ConditionalActions><OnConnect target='relay'><AddIRCMessage TargetComp='irc' Author='Kay' Delay='2' DelayHost='irc'>你好 &lt;b&gt;</AddIRCMessage>"
            "<ShowNode Target='dhs'/><AddMissionToHubServer MissionFilepath='Missions/Job.xml' TargetComp='dhs' AssignmentTag=''/></OnConnect>"
            "<OnAdminGained target='relay'><RunFunction FunctionName='addFlags:admin'/></OnAdminGained>"
            "<OnDisconnect target='relay'><RunFunction FunctionName='addFlags:left'/></OnDisconnect>"
            "<Instantly needsMissionComplete='true'><RunFunction FunctionName='addFlags:goals'/></Instantly></ConditionalActions>");
        QSettings settings(dir.filePath("ui.ini"),QSettings::IniFormat);
        MainWindow window(settings);
        window.resize(1500,900);
        window.show();
        window.openProject(project.file);
        auto *tabs = window.findChild<FileTabs *>();
        auto *host = window.findChild<SimulationHost *>();
        QTRY_VERIFY(tabs->index().files.contains("Nodes/dhs.xml"));
        for (const auto &r : tabs->index().reports) QVERIFY2(!isError(r.code),qPrintable(r.path + " " + r.code + " " + r.message));
        window.findChild<QToolButton *>("playButton")->click();
        auto *page = window.findChild<GamePage *>();
        QVERIFY(page && page->isVisible());
        auto *map = page->map();
        auto &sim = host->sim;
        auto click = [&](const QString &name) {
            auto *b = page->findChild<QToolButton *>(name);
            QVERIFY2(b && b->isVisible() && b->isEnabled(),qPrintable(name));
            b->click();
        };
        // 原版也会显示 StartingVisibleNodes。
        QCOMPARE(sim.order,QStringList({"relay"}));
        QCOMPARE(sim.mails.size(),1);
        // 地图上点击节点即连接，触发 OnConnect。
        QTest::mouseClick(map,Qt::LeftButton,{},map->center("relay").toPoint());
        QCOMPARE(sim.connected,"relay");
        QCOMPARE(sim.order,QStringList({"relay","dhs"}));
        QCOMPARE(sim.pending.size(),1);
        QCOMPARE(sim.board["dhs"].size(),1);
        // 播放时按实际时间推进。
        click("gamePlay");
        QTRY_COMPARE(sim.lines["irc"].size(),2);
        QCOMPARE(sim.lines["irc"].last().time,2.);
        click("gamePlay");
        QVERIFY(!host->playing());
        QVERIFY(map->unread.contains("irc"));
        // 邮件附件让节点出现在地图上。
        auto *bar = page->findChild<QTabBar *>("gameTabs");
        bar->setCurrentIndex(1);
        auto *mail = page->findChild<QTextBrowser *>("gameMail");
        QVERIFY(mail->toPlainText().contains("正文 <1>") && mail->toPlainText().contains("note text"));
        emit mail->anchorClicked(QUrl("node:irc"));
        QVERIFY(sim.order.contains("irc"));
        QTest::mouseClick(map,Qt::LeftButton,{},map->center("irc").toPoint());
        QVERIFY(sim.flags.contains("left"));
        auto *chat = page->findChild<QTextBrowser *>("gameChat");
        QVERIFY(chat->isVisible());
        QVERIFY(chat->toPlainText().contains("早先的消息") && chat->toPlainText().contains("你好 <b>"));
        QVERIFY(!map->unread.contains("irc"));
        if (qEnvironmentVariableIsSet("HEFW_SCREENSHOT")) { QTest::qWait(80); QVERIFY(window.grab().save("game-irc.png")); }
        // 目标：获得权限自动达成，其余手动勾选。全部达成后等待任务完成的条件触发。
        QTest::mouseClick(map,Qt::LeftButton,{},map->center("relay").toPoint());
        click("gameAdmin");
        QVERIFY(sim.flags.contains("admin") && !sim.flags.contains("goals"));
        bar->setCurrentIndex(1);
        click("gameReply");
        QCOMPARE(sim.mission,"Missions/Start.xml");
        QVERIFY(page->findChild<QLabel *>("gameNote")->isVisible());
        bar->setCurrentIndex(2);
        auto *goals = page->findChild<QListWidget *>("gameGoals");
        QCOMPARE(goals->count(),2);
        QCOMPARE(goals->item(0)->checkState(),Qt::Checked);
        goals->item(1)->setCheckState(Qt::Checked);
        QVERIFY(sim.flags.contains("goals"));
        if (qEnvironmentVariableIsSet("HEFW_SCREENSHOT")) { QTest::qWait(80); QVERIFY(window.grab().save("game-mission.png")); }
        bar->setCurrentIndex(1);
        click("gameReply");
        QCOMPARE(sim.mission,"Missions/Next.xml");
        QVERIFY(sim.flags.contains("done") && sim.flags.contains("next"));
        // IsSilent 的任务不发送邮件。
        QCOMPARE(sim.mails.size(),1);
        // DHS：接取、查看、提交，并计入等级。
        QTest::mouseClick(map,Qt::LeftButton,{},map->center("dhs").toPoint());
        auto *parts = page->findChild<QTabBar *>("gameParts");
        QVERIFY(parts->isVisible());
        parts->setCurrentIndex(1);
        if (qEnvironmentVariableIsSet("HEFW_SCREENSHOT")) { QTest::qWait(80); QVERIFY(window.grab().save("game-dhs.png")); }
        click("gameAccept");
        QCOMPARE(sim.mission,"Missions/Job.xml");
        QCOMPARE(sim.contractHost,"dhs");
        QCOMPARE(parts->currentIndex(),2);
        QCOMPARE(sim.mails.size(),1);
        click("gameAbandon");
        QVERIFY(sim.mission.isEmpty() && sim.board["dhs"].first().agent.isEmpty());
        parts->setCurrentIndex(1);
        click("gameAccept");
        // 修改文件后重放，保留连接、权限和进度。
        tabs->navigate(dir.filePath("Nodes/dhs.xml"),1);
        ScintillaEditor *editor = nullptr;
        for (auto *e : window.findChildren<ScintillaEditor *>()) if (e->utf8().contains("DHSDaemon")) editor = e;
        QVERIFY(editor);
        auto text = editor->utf8();
        text.replace("name='DHS'","name='DHS 2'");
        editor->send(SCI_SETTEXT,0,reinterpret_cast<sptr_t>(text.constData()));
        QTRY_VERIFY(sim.index.files["Nodes/dhs.xml"].source.contains("DHS 2"));
        QCOMPARE(sim.connected,"dhs");
        QCOMPARE(sim.mission,"Missions/Job.xml");
        QVERIFY(sim.admins.contains("relay") && sim.flags.contains("done"));
        QCOMPARE(sim.lines["irc"].size(),2);
        window.findChild<QToolButton *>("playButton")->click();
        host->act([](Simulation &s) { s.changeFlags("jobdone",true); });
        QVERIFY(sim.ready());
        parts->setCurrentIndex(2);
        click("gameSubmit");
        QVERIFY(sim.flags.contains("jobend") && sim.flags.contains("ranked"));
        QCOMPARE(sim.ranks["Factions/F.xml"],1);
        QVERIFY(sim.board["dhs"].isEmpty() && sim.mission.isEmpty());
        QVERIFY(sim.lines["dhs"].last().text.contains("CONTRACT COMPLETE"));
        // 重置回到开局。
        click("gameReset");
        QVERIFY(sim.now == 0 && sim.connected.isEmpty() && sim.admins.isEmpty() && sim.mails.size() == 1);
        // 管理器可以直接在预览中打开节点。
        QVERIFY(tabs->manage("Nodes/irc.xml"));
        window.findChild<QToolButton *>("managerPreview")->click();
        QVERIFY(page->isVisible());
        QCOMPARE(sim.connected,"irc");
        // 切换项目时关闭并清空。
        QTemporaryDir other;
        window.openProject(Project::create(other.path()).file);
        QVERIFY(sim.connected.isEmpty() && !host->playing());
    }

    void incrementalAnalysis()
    {
        using namespace hefw;
        QTemporaryDir dir;
        QVERIFY(Project::create(dir.path()).error.isEmpty());
        QMap<QString,QString> files;
        auto put = [&](const QString &path,const QString &text) {
            files[path] = text;
            QFile f(dir.filePath(path));
            QVERIFY(QDir().mkpath(QFileInfo(f).absolutePath()));
            QVERIFY(f.open(QIODevice::WriteOnly) && f.write(text.toUtf8()) == text.toUtf8().size());
        };
        put("ExtensionInfo.xml","<HacknetExtension><Name>T</Name><StartingMission>Missions/M0.xml</StartingMission><StartingActions>Actions/A0.xml</StartingActions>"
            "<StartingVisibleNodes>c0,c9</StartingVisibleNodes><Faction>Factions/F.xml</Faction></HacknetExtension>");
        put("Factions/F.xml","<CustomFaction id='f' name='F' playerVal='0'><Action ValueRequired='1'><AddConditionalActions Filepath='Actions/A1.xml'/></Action></CustomFaction>");
        for (int i=0;i<4;++i) {
            put(QString("Nodes/C%1.xml").arg(i),QString("<Computer id='c%1' name='n'><dlink target='c%2'/></Computer>").arg(i).arg((i+1)%4));
            put(QString("Actions/A%1.xml").arg(i),QString("<ConditionalActions><Instantly><AddConditionalActions Filepath='Actions/A%1.xml'/><ShowNode Target='c%2' Delay='1' DelayHost='c0'/></Instantly></ConditionalActions>").arg((i+1)%4).arg(i));
            put(QString("Missions/M%1.xml").arg(i),QString("<mission id='m%1'><goals/><missionStart>loadConditionalActions:Actions/A%1.xml</missionStart><missionEnd>addFlags:x</missionEnd><nextMission>%2</nextMission>"
                "<email><sender>K</sender><subject>S%1</subject><body>b</body><attachments/></email></mission>").arg(i).arg(i<3 ? QString("Missions/M%1.xml").arg(i+1) : "NONE"));
        }
        // 去掉随机生成的标识后比较全部字段。
        auto dump = [](const GameIndex &index) {
            QStringList out;
            for (const auto &[path,doc] : index.files.asKeyValueRange()) {
                out << path + QString("|%1|%2|%3|%4|").arg(int(doc.kind)).arg(doc.malformed).arg(doc.digest).arg(doc.elements.size()) + doc.edges.join(',') + "|" + doc.instant.join(',');
                for (const auto &e : doc.elements) {
                    QString row = QString("  %1|%2|%3|%4|%5|%6").arg(e.tag,e.reference,e.target).arg(int(e.expected)).arg(e.delay).arg(e.line);
                    for (const auto &[k,v] : e.links.asKeyValueRange()) row += "|" + k + "=" + v;
                    out << row;
                }
                for (const auto &i : doc.issues) out << QString("  ! %1 %2 %3").arg(i.line).arg(i.code,i.message);
            }
            for (const auto &[k,v] : index.computers.asKeyValueRange()) out << "c " + k + "=" + v;
            for (const auto &[k,v] : index.factions.asKeyValueRange()) out << "f " + k + "=" + v;
            for (const auto &[k,v] : index.callers.asKeyValueRange()) out << "r " + k + "=" + v;
            for (const auto &r : index.reports) out << QString("! %1 %2 %3 %4").arg(r.path).arg(r.line).arg(r.code,r.message);
            return out;
        };
        auto view = [](const FlowLayout &flow) {
            QStringList out;
            for (const auto &s : flow.sections) {
                out << QString("%1|%2|%3|%4|%5|%6|%7").arg(s.path,s.phase,s.owner).arg(s.height).arg(s.lane).arg(s.upward).arg(s.offset.x()) + s.groupNames.join(',') + s.groupKeys.join(',');
                for (const auto &n : s.nodes)
                    out << QStringList{QString::number(int(n.kind)),n.title,n.detail,n.path,QString::number(n.line),QString::number(n.seconds),n.tooltip,QString::number(n.ordinal),n.key,QString::number(n.group),
                        n.viewId,n.priorId,n.legacyKey,n.object,QString::number(n.order),QString::number(n.finish),QString::number(n.shift),n.note,n.phrase,n.clause,n.summary,QString::number(n.owner),
                        QString::number(n.delay),QString::number(n.base),QString::number(n.expanded),QString("%1,%2,%3,%4").arg(n.box.x()).arg(n.box.y()).arg(n.box.width()).arg(n.box.height())}.join('|');
                for (const auto &e : s.edges) out << QString("%1>%2 %3").arg(e.from).arg(e.to).arg(e.loop);
                for (const auto &g : s.groups) out << QString("g %1 %2 %3 %4").arg(g.x()).arg(g.y()).arg(g.width()).arg(g.height());
            }
            for (const auto &r : flow.routes) out << QString("%1>%2 %3 %4 %5").arg(r.from).arg(r.to).arg(r.loop).arg(r.branch).arg(r.merge);
            return out;
        };
        IdentityBook book;
        book.open(dir.path());
        auto last = VanillaAdapter::scan(dir.path(),{});
        book.reconcile(last);
        FlowCache cache;
        QJsonObject layout;
        auto flow = FlowLayout::build(last,layout,&cache);
        QCOMPARE(view(flow),view(FlowLayout::build(last,layout)));
        QRandomGenerator random(20261223);
        const QStringList changes{"c1=>c2","c2=>c1","id='c3'=>id='c1'","id='c1'=>id='c7'","Delay='1'=>Delay='3'","Delay='3'=>Delay='1'","</Instantly>=></Instantly><Instantly><RunFunction FunctionName='addFlags:z'/></Instantly>",
            "<Instantly><RunFunction FunctionName='addFlags:z'/></Instantly>=>","Actions/A2.xml=>Actions/None.xml","Actions/None.xml=>Actions/A2.xml","</mission>=></missio","</missio=></mission","<Computer=><mission","NONE=>Missions/M1.xml",
            "Missions/M2.xml=>NONE","<goals/>=><!-- 注释 --><goals/>","name='n'=>name='q'","Filepath==>Filepth=","Filepth==>Filepath=","S1=>改名","\"=>'","c0,=>c0 "};
        const auto paths = files.keys();
        QMap<QString,QByteArray> buffers;
        int partial = 0;
        for (int step=0;step<260;++step) {
            const auto path = paths.at(random.bounded(int(paths.size())));
            const auto change = changes.at(random.bounded(int(changes.size())));
            const int cut = change.indexOf("=>");
            const auto text = QString(files[path]).replace(change.left(cut),change.mid(cut+2));
            if (text == files[path] && random.bounded(8)) { --step; continue; }
            files[path] = text;
            buffers[path.toCaseFolded()] = text.toUtf8();
            auto next = VanillaAdapter::scan(dir.path(),buffers,last.disk,false,false,{},&last);
            const auto full = VanillaAdapter::scan(dir.path(),buffers,last.disk);
            const auto a = dump(next), b = dump(full);
            if (a != b) {
                for (int i=0;i<qMin(a.size(),b.size());++i) if (a[i] != b[i]) QFAIL(qPrintable(QString("%1 %2 %3\n%4\n%5").arg(step).arg(path,change,a[i],b[i])));
                QFAIL("size");
            }
            // 未改动的文件沿用同一份数据。
            for (const auto &p : paths) if (p != path && next.files.contains(p) && last.files.contains(p)) partial += next.files[p].elements.constData() == last.files[p].elements.constData();
            // 标识：沿用的结果与逐条核对一致。
            auto other = full;
            auto twin = book;
            twin.reconcile(other);
            book.reconcile(next);
            QSet<QString> ids;
            for (const auto &[p,doc] : next.files.asKeyValueRange()) {
                if (doc.malformed) continue;
                QCOMPARE(doc.uuid.isEmpty(),false);
                for (const auto &e : doc.elements) {
                    QVERIFY(!e.uuid.isEmpty() && !ids.contains(e.uuid));
                    ids.insert(e.uuid);
                    if (p != path) QCOMPARE(e.uuid,other.files[p].elements.at(e.ordinal).uuid);
                }
            }
            // 分组名称和位置调整也参与比较。
            if (step % 5 == 0 && !flow.sections.isEmpty()) {
                const auto &section = flow.sections.at(random.bounded(int(flow.sections.size())));
                auto groups = layout["groups"].toObject(), shifts = layout["shifts"].toObject();
                const auto &node = section.nodes.at(random.bounded(int(section.nodes.size())));
                if (step % 2) groups[node.key] = QString("组 %1").arg(step);
                else shifts[node.key] = random.bounded(200) - 60;
                layout["groups"] = groups;
                layout["shifts"] = shifts;
            }
            flow = FlowLayout::build(next,layout,&cache);
            const auto x = view(flow), y = view(FlowLayout::build(next,layout));
            if (x != y) {
                for (int i=0;i<qMin(x.size(),y.size());++i) if (x[i] != y[i]) QFAIL(qPrintable(QString("flow %1 %2 %3\n%4\n%5").arg(step).arg(path,change,x[i],y[i])));
                QFAIL("flow size");
            }
            last = next;
        }
        QVERIFY2(partial > 1000,qPrintable(QString::number(partial)));
    }

    void newEntry()
    {
        using namespace hefw;
        QTemporaryDir dir;
        const auto project = Project::create(dir.path());
        auto put = [&](QString path,QByteArray bytes) {
            QFile f(dir.filePath(path));
            QVERIFY(QDir().mkpath(QFileInfo(f).absolutePath()));
            QVERIFY(f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size());
        };
        put("Missions/Start.xml","<mission>\r\n  <goals></goals>\r\n  <nextMission>NONE</nextMission>\r\n</mission>");
        put("Actions/A.xml","<ConditionalActions><Instantly/></ConditionalActions>");
        put("Nodes/R.xml","<Computer id='relay'/>");
        QSettings settings(dir.filePath("ui.ini"),QSettings::IniFormat);
        MainWindow window(settings);
        window.show();
        window.openProject(project.file);
        auto *tabs = window.findChild<FileTabs *>();
        QTRY_VERIFY(tabs->index().files.contains("Actions/A.xml"));
        const auto index = tabs->index();
        EditService service(index);
        auto well = [](QString xml) { QXmlStreamReader r(xml.replace(QChar(2),"\n")); while (!r.atEnd()) r.readNext(); return !r.hasError(); };
        auto pick = [](EntryDialog &d,const QString &text) { d.findChild<QLineEdit *>("entrySearch")->setText(text); };
        // email 补齐子元素并排在 nextMission 之后，missionStart 插到它前面。
        {
            EntryDialog d(index,{"Missions/Start.xml",0},"mission",nullptr);
            pick(d,"email");
            auto out = service.transfer({},{"Missions/Start.xml",0},d.before(),true,d.xml()).replacements.value("Missions/Start.xml");
            QVERIFY(well(out));
            QVERIFY2(out.contains("</nextMission>\r\n  <email>\r\n      <sender></sender>\r\n      <subject></subject>\r\n      <body></body>\r\n      <attachments></attachments>\r\n  </email>\r\n</mission>"),qPrintable(out));
            pick(d,"missionStart");
            out = service.transfer({},{"Missions/Start.xml",0},d.before(),true,d.xml()).replacements.value("Missions/Start.xml");
            QVERIFY(out.indexOf("<missionStart>") > out.indexOf("</goals>") && out.indexOf("<missionStart>") < out.indexOf("<nextMission>"));
            pick(d,"nextMission");
            QVERIFY(d.findChild<QLabel *>("entryNote")->text().contains("已存在"));
        }
        {
            EntryDialog d(index,{"Actions/A.xml",1},"actions",nullptr);
            pick(d,"HideNode");
            auto *note = d.findChild<QLabel *>("entryNote");
            auto *target = d.findChild<QComboBox *>("entry_TargetComp");
            QVERIFY(note->text().contains("TargetComp"));
            QCOMPARE(target->itemText(0),"relay");
            target->setCurrentText("no\"<&pe");
            QVERIFY(note->text().contains("不存在"));
            QVERIFY(well(d.xml()));
            target->setCurrentText("relay");
            QVERIFY(note->text().isEmpty());
            d.findChild<QComboBox *>("entry_Delay")->setCurrentText("x");
            QVERIFY(note->text().contains("数字"));
            d.findChild<QComboBox *>("entry_Delay")->setCurrentText("2");
            if (qEnvironmentVariableIsSet("HEFW_SCREENSHOT")) { d.show(); QVERIFY(QTest::qWaitForWindowExposed(&d)); QVERIFY(d.grab().save("entry.png")); }
            QCOMPARE(d.xml(),"<HideNode TargetComp=\"relay\" Delay=\"2\"></HideNode>");
            QVERIFY(tabs->applyChange(service.transfer({},{"Actions/A.xml",1},d.before(),true,d.xml())).isEmpty());
            pick(d,"RunFunction");
            auto *name = d.findChild<QComboBox *>("entry_FunctionName");
            name->setCurrentText("loadConditionalActions:");
            QVERIFY(name->findText("loadConditionalActions:Actions/A.xml") >= 0);
            pick(d,"MyOwnAction");
            QCOMPARE(d.xml(),"<MyOwnAction></MyOwnAction>");
        }
        QTRY_COMPARE(tabs->index().files["Actions/A.xml"].elements.size(),3);
        // 所有内置类型都能生成合法 XML。
        for (auto [table,entries] : index.disk->definitions.tables.asKeyValueRange()) {
            if (table == "root" || table == "functions" || table == "goalTypes" || table == "admins" || table == "executable") continue;
            EntryDialog d(index,{"Missions/Start.xml",0},table,nullptr);
            auto *list = d.findChild<QListWidget *>("entryTypes");
            for (int i=0;i<list->count();++i) { list->setCurrentRow(i); QVERIFY2(well(d.xml()),qPrintable(d.xml())); }
        }
    }

    void sequencerAndTarget()
    {
        using namespace hefw;
        QTemporaryDir dir;
        const auto project = Project::create(dir.path());
        auto put = [&](QString path,QByteArray bytes) {
            QFile f(dir.filePath(path));
            QVERIFY(QDir().mkpath(QFileInfo(f).absolutePath()));
            QVERIFY(f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size());
        };
        put("ExtensionInfo.xml","<HacknetExtension><Name>T</Name><StartingMission>NONE</StartingMission><StartingActions>NONE</StartingActions>"
            "<ActionsToRunOnSequencerStart>S.xml</ActionsToRunOnSequencerStart><SequencerFlagRequiredForStart>ready</SequencerFlagRequiredForStart></HacknetExtension>");
        put("S.xml","<ConditionalActions><Instantly><HideAllNodes Delay='3'/></Instantly></ConditionalActions>");
        Simulation sim;
        sim.reset(VanillaAdapter::scan(dir.path(),{}));
        QVERIFY(sim.sequencer().id > 0);
        QCOMPARE(sim.sequencerFlag(),"ready");
        sim.runSequencer();
        QVERIFY(sim.pending.isEmpty());
        sim.changeFlags("ready",true);
        sim.simulate(sim.sequencer());
        QCOMPARE(sim.pending.size(),1);
        QCOMPARE(sim.pending.firstKey().first,3.);

        // 缺少目标环境时让用户选择，保留其他配置。不认识的环境仍拒绝。
        auto config = [&](QByteArray data) { QFile f(project.file); return f.open(QIODevice::WriteOnly) && f.write(data) == data.size(); };
        QVERIFY(config("{\"version\":1,\"extra\":7}"));
        QVERIFY(Project::open(project.file).targetMissing);
        QSettings settings(dir.filePath("ui.ini"),QSettings::IniFormat);
        MainWindow window(settings);
        window.show();
        auto answer = [&](const QString &text) {
            QTimer::singleShot(50,this,[text] {
                auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
                QVERIFY(box);
                for (auto *b : box->buttons()) if (b->text() == text) return b->click();
                QFAIL("missing button");
            });
        };
        answer("取消");
        window.openProject(project.file);
        QVERIFY(window.findChild<FileTabs *>()->projectRoot().isEmpty());
        answer("Pathfinder");
        window.openProject(project.file);
        QVERIFY(window.findChild<FileTabs *>()->pathfinder());
        QFile f(project.file);
        QVERIFY(f.open(QIODevice::ReadOnly));
        const auto saved = QJsonDocument::fromJson(f.readAll()).object();
        QCOMPARE(saved["target"].toString(),"pathfinder");
        QCOMPARE(saved["extra"].toInt(),7);
        QVERIFY(config("{\"version\":1,\"target\":\"future\"}"));
        QVERIFY(!Project::open(project.file).targetMissing && !Project::open(project.file).error.isEmpty());
    }

    void searchAndReplace()
    {
        using namespace hefw;
        QTemporaryDir dir;
        const auto project = Project::create(dir.path());
        auto put = [&](QString path,QByteArray bytes) {
            QFile f(dir.filePath(path));
            QVERIFY(QDir().mkpath(QFileInfo(f).absolutePath()));
            QVERIFY(f.open(QIODevice::WriteOnly));
            QCOMPARE(f.write(bytes),bytes.size());
        };
        const QByteArray a = "\xEF\xBB\xBF<ConditionalActions>\r\n<!-- 中文😀 relay -->\r\n<Instantly><ShowNode Target='relay'/></Instantly>\r\n</ConditionalActions>";
        const QByteArray b = "<Computer id='relay' name='Relay station'/>";
        put("A.xml",a);
        put("Nodes/b.xml",b);
        put("notes.txt","relay relays");
        put(".hefw/hidden.xml","relay");
        put("bad.txt","relay \xff\xfe\xfa");
        QSettings settings(dir.filePath("ui.ini"),QSettings::IniFormat);
        MainWindow window(settings);
        window.show();
        window.openProject(project.file);
        auto *tabs = window.findChild<FileTabs *>();
        QTRY_VERIFY(tabs->index().files.contains("A.xml"));
        window.findChild<QAction *>("findInProject")->trigger();
        auto *panel = window.findChild<QWidget *>("searchPanel");
        auto *list = window.findChild<QTreeWidget *>("searchResults");
        auto *summary = window.findChild<QLabel *>("searchSummary");
        auto *query = window.findChild<QLineEdit *>("searchQuery");
        auto toggle = [&](const char *name,bool on) { window.findChild<QToolButton *>(name)->setChecked(on); };
        QTRY_VERIFY(panel->isVisible());
        // 标题栏标签与内容一致，点击标签打开对应的页。
        auto *caption = window.findChild<QDockWidget *>("output")->titleBarWidget()->findChild<QTabBar *>();
        QCOMPARE(caption->tabText(caption->currentIndex()),"搜索");
        const int search = caption->currentIndex();
        caption->setCurrentIndex(0);
        QVERIFY(!panel->isVisible());
        caption->setCurrentIndex(search);
        QVERIFY(panel->isVisible());
        query->setText("relay");
        // 不分大小写，不搜 .hefw，无法解码的文件单独说明。
        QTRY_VERIFY(summary->text().startsWith("3 个文件，6 处"));
        QVERIFY(summary->text().contains("1 个文件因"));
        toggle("searchWord",true);
        QTRY_VERIFY(summary->text().startsWith("3 个文件，5 处"));
        toggle("searchCase",true);
        QTRY_VERIFY(summary->text().startsWith("3 个文件，4 处"));
        // 逐个跳转，中文和表情之后的位置仍准确。
        auto selected = [&] {
            auto *text = tabs->currentEditor();
            return text ? text->utf8().mid(text->send(SCI_GETSELECTIONSTART),text->send(SCI_GETSELECTIONEND)-text->send(SCI_GETSELECTIONSTART)) : QByteArray();
        };
        for (int i=0;i<4;++i) {
            window.findChild<QAction *>("findNext")->trigger();
            QCOMPARE(selected(),"relay");
        }
        // 全部替换：不落盘，一步撤销。
        toggle("searchSwap",true);
        window.findChild<QLineEdit *>("searchReplacement")->setText("hub");
        QTRY_VERIFY(list->topLevelItemCount() == 3 && list->topLevelItem(0)->child(0)->data(0,Qt::UserRole+2).toStringList().last() == "hub");
        auto press = [&](const char *name) {
            QTimer::singleShot(80,this,[] {
                if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) box->button(QMessageBox::Ok)->click();
            });
            window.findChild<QPushButton *>(name)->click();
        };
        press("replaceAll");
        const auto body = QByteArray(a).mid(3);
        QCOMPARE(tabs->texts().value(dir.filePath("A.xml")),QByteArray(body).replace("relay","hub"));
        QCOMPARE(tabs->texts().value(dir.filePath("notes.txt")),"hub relays");
        QFile disk(dir.filePath("A.xml"));
        QVERIFY(disk.open(QIODevice::ReadOnly));
        QCOMPARE(disk.readAll(),a);
        disk.close();
        // 搜索看到的是未保存的内容。
        QTRY_COMPARE(summary->text().section("，",0,0),"没有找到");
        tabs->undo();
        QCOMPARE(tabs->texts().value(dir.filePath("A.xml")),body);
        QCOMPARE(tabs->texts().value(dir.filePath("Nodes/b.xml")),b);
        QCOMPARE(tabs->texts().value(dir.filePath("notes.txt")),"relay relays");
        QTRY_VERIFY(summary->text().startsWith("3 个文件，4 处"));
        // 保存后保留 BOM 和 CRLF。
        press("replaceAll");
        QVERIFY(tabs->saveAll());
        QVERIFY(disk.open(QIODevice::ReadOnly));
        QCOMPARE(disk.readAll(),QByteArray(a).replace("relay","hub"));
        disk.close();
        tabs->undo();
        // 破坏 XML 语法的替换整体拒绝。
        QTRY_VERIFY(summary->text().startsWith("3 个文件，4 处"));
        window.findChild<QLineEdit *>("searchReplacement")->setText("<");
        QTRY_VERIFY(list->topLevelItemCount() == 3 && list->topLevelItem(0)->child(0)->data(0,Qt::UserRole+2).toStringList().last() == "<");
        const auto before = tabs->texts();
        QMap<QString,QList<TextPatch>> broken;
        broken[dir.filePath("notes.txt")] = {{0,5,"relay","x"}};
        broken[dir.filePath("Nodes/b.xml")] = {{14,19,"relay","<"}};
        QVERIFY(!tabs->replaceText(broken).isEmpty());
        QCOMPARE(tabs->texts(),before);
        // 内容已变化时拒绝。
        QVERIFY(!tabs->replaceText({{dir.filePath("notes.txt"),{{0,5,"other","x"}}}}).isEmpty());
        QCOMPARE(tabs->texts(),before);
        // 正则捕获与错误提示。
        toggle("searchWord",false);
        toggle("searchRegex",true);
        query->setText("(rel)(ay)");
        window.findChild<QLineEdit *>("searchReplacement")->setText("\\2-\\1");
        QTRY_VERIFY(list->topLevelItemCount() && list->topLevelItem(0)->child(0)->data(0,Qt::UserRole+2).toStringList().last() == "ay-rel");
        query->setText("(");
        QTRY_VERIFY(summary->text().startsWith("正则表达式有误"));
        QCOMPARE(list->topLevelItemCount(),0);
        // 当前文件范围。
        toggle("searchRegex",false);
        tabs->navigate(dir.filePath("notes.txt"),1);
        window.findChild<QAction *>("findInFile")->trigger();
        query->setText("relay");
        QTRY_VERIFY(summary->text().startsWith("1 个文件，2 处"));
        if (qEnvironmentVariableIsSet("HEFW_SCREENSHOT")) QVERIFY(window.grab().save("search.png"));
    }

    void crossMissionLinks()
    {
        using namespace hefw;
        QTemporaryDir dir;
        auto put = [&](QString path,QByteArray bytes) {
            QFile f(dir.filePath(path));
            QVERIFY(QDir().mkpath(QFileInfo(f).absolutePath()));
            QVERIFY(f.open(QIODevice::WriteOnly));
            QCOMPARE(f.write(bytes),bytes.size());
        };
        put("ExtensionInfo.xml","<HacknetExtension><Name>Demo</Name><StartingMission>Missions/A.xml</StartingMission></HacknetExtension>");
        put("Missions/A.xml","<mission><goals/><missionStart>loadConditionalActions:A.xml</missionStart><nextMission>Missions/B.xml</nextMission></mission>");
        put("Missions/B.xml","<mission><goals/><missionStart>loadConditionalActions:B.xml</missionStart><nextMission>NONE</nextMission></mission>");
        put("A.xml","<ConditionalActions><Instantly><RunFunction FunctionName='addFlags:go'/></Instantly></ConditionalActions>");
        put("B.xml","<ConditionalActions><HasFlags requiredFlags='go'><SaveGame/></HasFlags></ConditionalActions>");
        QSettings settings(dir.filePath("ui.ini"),QSettings::IniFormat);
        MainWindow window(settings);
        window.show();
        const auto project = Project::importExtension(dir.path());
        QVERIFY2(project.error.isEmpty(), qPrintable(project.error));
        window.openProject(project.file);
        auto *tabs = window.findChild<FileTabs *>();
        auto *map = tabs->activeMap();
        QTRY_COMPARE(map->model().sections.size(),3);
        auto run = [&](QString section,QString title,QString command) {
            for (const auto &s : map->model().sections) {
                if (s.path != section) continue;
                for (int i=0;i<s.nodes.size();++i) {
                    if (s.nodes.at(i).title != title) continue;
                    QMenu menu;
                    emit map->layoutMenu(&menu,section,i,{});
                    for (auto *action : menu.actions())
                        if (action->text().startsWith(command)) { action->trigger(); return true; }
                    return false;
                }
            }
            return false;
        };
        QVERIFY(map->model().links.isEmpty());
        QVERIFY(run("Missions/A.xml","RunFunction","设为跨任务触发起点"));
        // 同一任务内不能确认。
        QVERIFY(!run("Missions/A.xml","Instantly","确认跨任务触发"));
        QVERIFY(run("Missions/B.xml","HasFlags","确认跨任务触发"));
        QCOMPARE(map->model().links.size(),1);
        const auto link = map->model().links.first();
        QCOMPARE(map->model().sections.at(link.fromSection).nodes.at(link.fromNode).title,"RunFunction");
        QCOMPARE(map->model().sections.at(link.toSection).nodes.at(link.toNode).title,"HasFlags");
        // 只写布局，不改 XML。
        QVERIFY(tabs->dirtyPaths().isEmpty());
        QVERIFY(tabs->workspace().contains("links"));
        tabs->undo();
        QVERIFY(map->model().links.isEmpty());
        tabs->redo();
        QCOMPARE(map->model().links.size(),1);
        QVERIFY(run("Missions/B.xml","HasFlags","移除跨任务触发"));
        QVERIFY(map->model().links.isEmpty());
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

    void missionHubGraph()
    {
        using namespace hefw;
        QTemporaryDir dir;
        auto write = [&](QString path, QByteArray data) {
            QVERIFY(QDir(dir.path()).mkpath(QFileInfo(path).path()));
            QFile file(dir.filePath(path));
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write(data), data.size());
        };
        write("ExtensionInfo.xml", "<ExtensionInfo><Name>Test</Name><StartingActions>start.xml</StartingActions></ExtensionInfo>");
        write("start.xml", R"(<ConditionalActions><Instantly>
            <AddMissionToHubServer MissionFilepath="a.xml" TargetComp="DHS"/>
            <RemoveMissionFromHubServer MissionFilepath="hidden.xml" TargetComp="DHS"/>
            </Instantly></ConditionalActions>)");
        write("A.xml", "<mission><missionEnd>loadConditionalActions:unlock.xml</missionEnd></mission>");
        write("unlock.xml", R"(<ConditionalActions><Instantly>
            <ShowChapterTitle ChapterTitle="MISSION COMPLETE"/>
            <ShowChapterTitle ChapterTitle="Chapter 3" ChapterSubTitle="Hub"/>
            <RunFunction FunctionName="setHubServer:board"/>
            <AddConditionalActions Filepath="relay.xml"/>
            </Instantly></ConditionalActions>)");
        write("relay.xml", R"(<ConditionalActions><Instantly>
            <AddConditionalActions Filepath="unlock.xml"/>
            <RunFunction FunctionName="addFlags:first, second"/>
            </Instantly></ConditionalActions>)");
        write("node.xml", R"(<Computer id="Board"><missionHubServer missionFolderPath="jobs/"/></Computer>)");
        write("Jobs/B.xml", R"(<mission><posting reqs="first,second"/><nextMission>C.xml</nextMission></mission>)");
        write("Jobs/Open.xml", "<mission/>");
        write("Jobs/Sub/hidden.xml", "<mission/>");
        write("hidden.xml", "<mission/>");
        write("C.xml", "<mission><missionEnd>addFlags:final</missionEnd></mission>");
        write("Jobs/D.xml", R"(<mission><posting reqs="final"/></mission>)");
        write("cycle.xml", "<mission><nextMission>cycle.xml</nextMission></mission>");
        auto incoming = [](const FlowLayout &flow, QString target) {
            QStringList paths;
            for (const auto &edge : flow.routes)
                if (flow.sections.at(edge.to).path == target) paths << flow.sections.at(edge.from).path;
            return paths;
        };
        FlowCache cache;
        const auto index = VanillaAdapter::scan(dir.path(), {});
        const auto flow = FlowLayout::build(index, {}, &cache);
        QCOMPARE(flow.sections.size(), 9);
        QCOMPARE(incoming(flow,"A.xml"), QStringList{"ExtensionInfo.xml"});
        QCOMPARE(incoming(flow,"Jobs/B.xml"), QStringList{"A.xml"});
        QCOMPARE(incoming(flow,"Jobs/Open.xml"), QStringList{"A.xml"});
        QCOMPARE(incoming(flow,"Jobs/D.xml"), QStringList{"C.xml"});
        QVERIFY(incoming(flow,"hidden.xml").isEmpty());
        for (const auto &s : flow.sections)
            if (s.path == "hidden.xml" || s.path == "cycle.xml")
                QVERIFY(s.nodes.first().detail.contains("未接入入口"));
        QVERIFY(incoming(flow,"Jobs/Sub/hidden.xml").isEmpty());
        QCOMPARE(incoming(flow,"cycle.xml"), QStringList{"cycle.xml"});
        const auto edit = VanillaAdapter::scan(dir.path(), {{"c.xml","<mission/>"}}, index.disk, false, false, {}, &index);
        const auto updated = FlowLayout::build(edit, {}, &cache);
        QCOMPARE(incoming(updated,"Jobs/D.xml"), QStringList{"A.xml"});
        for (const auto &s : updated.sections)
            if (s.path == "Jobs/D.xml") {
                QCOMPARE(s.nodes.first().chapter, "Chapter 3");
                QVERIFY(s.nodes.first().tooltip.contains("setHubServer"));
                QVERIFY(!s.nodes.first().tooltip.contains("addFlags:final"));
            }
    }

    void overlappingSample()
    {
        using namespace hefw;
        const auto root = qEnvironmentVariable("HEFW_OVERLAPPING_SAMPLE");
        if (root.isEmpty()) return;
        const auto index = VanillaAdapter::scan(root, {}, {}, true);
        const auto flow = FlowLayout::build(index);
        QMap<QString,QStringList> parents;
        QSet<QString> missions, reached;
        QMap<QString,int> chapters;
        for (auto [path, doc] : index.files.asKeyValueRange())
            if (doc.kind == ResourceKind::Mission) missions.insert(path);
        for (const auto &e : flow.routes)
            parents[flow.sections.at(e.to).path] << flow.sections.at(e.from).path;
        for (const auto &s : flow.sections) {
            if (!missions.contains(s.path)) continue;
            ++chapters[s.nodes.first().chapter];
            QStringList todo{s.path};
            QSet<QString> seen;
            while (!todo.isEmpty()) {
                const auto path = todo.takeLast();
                if (seen.contains(path)) continue;
                seen.insert(path);
                todo.append(parents.value(path));
            }
            if (seen.contains("ExtensionInfo.xml")) reached.insert(s.path);
            qInfo().noquote() << s.path << "<-" << parents.value(s.path).join(", ");
        }
        qInfo() << "Missions" << missions.size() << "reachable" << reached.size() << "disconnected" << missions - reached;
        qInfo() << "Chapters" << chapters;
        QCOMPARE(missions.size(), 87);
        QCOMPARE(chapters.size(), 6);
        for (int i = 1; i <= 6; ++i) QVERIFY(chapters.contains(QString("CHAPTER %1").arg(i)));
        QCOMPARE(flow.sections.size(), 88);
        QCOMPARE(reached, missions);
        MapView map;
        map.resize(1200,800);
        map.setFlow(flow);
        for (const auto &mission : missions) QVERIFY2(map.containsSection(mission), qPrintable(mission));
        if (qEnvironmentVariableIsSet("HEFW_SCREENSHOT")) {
            map.resize(540,830);
            map.show();
            map.zoom(65);
            for (auto *item : map.scene()->items()) {
                if (item->data(0).toString() != "Missions/2/1.xml" || item->data(1).toInt() != int(FlowKind::Branch)) continue;
                map.centerOn(item->pos() + QPointF(285,140));
                QTest::qWait(60);
                QVERIFY(map.viewport()->grab().save("mission-branches.png"));
                QTest::mouseMove(map.viewport(),map.mapFromScene(item->pos()+QPointF(-18,22)));
                QTest::qWait(60);
                QVERIFY(map.viewport()->grab().save("mission-trace.png"));
                break;
            }
        }
        map.focusNode("Missions/Hub/Mission10.xml", 0);
        QVERIFY(!map.scene()->selectedItems().isEmpty());
        QCOMPARE(parents.value("Missions/1/1.xml"), QStringList{"ExtensionInfo.xml"});
        QCOMPARE(parents.value("Missions/2/1.xml"), QStringList{"Missions/1/1.xml"});
        QCOMPARE(parents.value("Missions/Hub/Mission1.xml"), QStringList{"Missions/Mission1/Mission4.xml"});
        QCOMPARE(parents.value("Missions/Hub/Mission10.xml"), QStringList{"Missions/MissionFinish/MissionF6.xml"});
        QVERIFY(parents.value("Missions/4/Mission42.xml").contains("Missions/Hub/Mission10.xml"));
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

    void branchRouting()
    {
        using namespace hefw;
        FlowLayout flow;
        for (int i = 0; i < 7; ++i) {
            FlowSection s;
            s.path = QString::number(i);
            s.height = 96;
            s.nodes.append({i ? FlowKind::Branch : FlowKind::Start,s.path,{},s.path,1,0,QRectF(0,0,208,84)});
            flow.sections.append(s);
            if (i) flow.routes.append({i <= 3 ? 0 : 1,i,false,true});
        }
        MapView map;
        map.resize(660,620);
        map.show();
        map.setFlow(flow);
        map.zoom(100);
        // 两组各三条分支，只有两条竖线。前一组途经后一组的出口。
        QSet<int> lanes, ends;
        for (auto *item : map.scene()->items()) {
            auto *line = dynamic_cast<QGraphicsPathItem *>(item);
            if (!line) continue;
            const auto path = line->path();
            lanes.insert(qRound(path.boundingRect().left()));
            ends.insert(qRound(path.currentPosition().y()));
            QCOMPARE(path.currentPosition().x(),0.);
            QVERIFY(line->acceptHoverEvents());
        }
        QCOMPARE(lanes.size(),2);
        QCOMPARE(ends.size(),6);
        QVERIFY(ends.contains(162) && ends.contains(862));
        auto *v = map.viewport();
        map.centerOn(100,260);
        const auto point = map.mapFromScene(-18,162);
        QTest::mouseMove(v,point);
        QTRY_VERIFY(map.itemAt(point) && map.itemAt(point)->zValue() > 1);
        QCOMPARE(map.itemAt(point)->toolTip().simplified(), "0 → 1");
        // 折线包围的空白区不响应悬停。
        QVERIFY(!map.itemAt(map.mapFromScene(-18,120)));
        QTest::mouseMove(v,map.mapFromScene(150,220));
        QTRY_COMPARE(map.itemAt(point)->zValue(),1.);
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
        const auto project = Project::importExtension(dir.path());
        QVERIFY2(project.error.isEmpty(), qPrintable(project.error));
        window.openProject(project.file);
        auto *tabs = window.findChild<FileTabs *>();
        auto *map = tabs->activeMap();
        QTRY_VERIFY(map->containsSection("Intro.xml"));
        if (qEnvironmentVariableIsSet("HEFW_SCREENSHOT")) {
            map->focusNode("Intro.xml", 6);
            QVERIFY(map->grab().save("branch-lines.png"));
        }
        QVERIFY(tabs->saveWorkspace(layout));
        // 旧版编号升级为稳定标识，组名与汇合目标保持不变。
        const auto stored = tabs->workspace();
        const auto upgraded = stored.value("groups").toObject().keys();
        QCOMPARE(upgraded.size(), 1);
        QVERIFY(upgraded.first() != mount.key && !QUuid(upgraded.first()).isNull());
        QCOMPARE(stored.value("groups").toObject().value(upgraded.first()).toString(), "Relay");
        QCOMPARE(stored.value("phases"), layout.value("phases"));
        QCOMPARE(map->model().sections.at(1).groups.size(), main.groups.size() + 1);
        QCOMPARE(map->model().routes.last().targetNode, main.nodes.size() - 3);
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
        QCOMPARE(tabs->workspace(), stored);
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

// 代替真实游戏，按 GameTestPlugin.cs 的格式读取计划并写出状态。
static int fakeGame(const QByteArray &mode)
{
    if (mode == "silent") return 0;
    QFile file(qEnvironmentVariable("HEFW_GAME_TEST"));
    if (!file.open(QIODevice::ReadOnly)) return 9;
    const auto plan = QJsonDocument::fromJson(file.readAll()).object();
    auto write = [&](QJsonObject data) {
        data["id"] = plan["id"];
        data["steps"] = plan["steps"].toArray().size();
        QSaveFile out(plan["state"].toString());
        if (out.open(QIODevice::WriteOnly)) out.write(QJsonDocument(data).toJson());
        out.commit();
    };
    write({{"phase","starting"}});
    QThread::msleep(200);
    if (mode == "crash") return 3;
    write({{"phase","jumping"},{"step",1}});
    QThread::msleep(400);
    QJsonObject data{{"phase","ready"},{"mission",plan["target"]},{"flags",QJsonArray{"one","two"}},{"faction","f"},
        {"factions",QJsonArray{QJsonObject{{"id","f"},{"name","F"},{"value",2}}}},
        {"nodes",QJsonArray{QJsonObject{{"id","relay"},{"name","Relay"},{"ip","1.2.3.4"},{"admin",true}}}},
        {"skipped",QJsonArray{QJsonObject{{"action","CrashComputer"},{"target","playerComp"}}}},
        {"notes",QJsonArray{QJsonObject{{"code","missingNode"},{"target","gone"}}}}};
    write(data);
    QThread::msleep(3000);
    data["mission"] = "missions/c.xml";
    data["error"] = QJsonObject{{"code","deviated"},{"expected","Missions/B.xml"},{"actual","Missions/C.xml"}};
    write(data);
    QThread::sleep(60);
    return 0;
}

int main(int argc, char **argv)
{
    if (const auto mode = qgetenv("HEFW_FAKE_GAME"); !mode.isEmpty()) return fakeGame(mode);
    QTEST_SET_MAIN_SOURCE_PATH
    QApplication app(argc,argv);
    WindowTest test;
    return QTest::qExec(&test,argc,argv);
}
#include "WindowTest.moc"
