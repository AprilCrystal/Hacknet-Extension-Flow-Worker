#include "ui/MainWindow.h"
#include "preview/PreviewPanel.h"
#include <QComboBox>
#include <QTextBrowser>
#include <QLineEdit>
#include "ui/ScintillaEditor.h"
#include <QStandardItemModel>
#include "ui/FileTabs.h"
#include "ui/GamePanel.h"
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
#include <QFileSystemModel>
#include <QTreeView>
#include <QXmlStreamReader>

#include <QAction>
#include <QDockWidget>
#include <QGraphicsView>
#include <QTabWidget>
#include <QTabBar>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>

class WindowTest : public QObject
{
    Q_OBJECT

private slots:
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
        const auto transfer = service.transfer({row}, other, -1, false);
        QVERIFY(transfer.error.isEmpty());
        QCOMPARE(transfer.replacements.size(), 2);
        QVERIFY(transfer.replacements["B.xml"].contains("<!-- 注释😀 -->"));
        QVERIFY(!transfer.replacements["A.xml"].contains("RunFunction"));
        QVERIFY(tabs->applyChange(transfer).isEmpty());
        QVERIFY(!tabs->applyChange(transfer).isEmpty());
        QTRY_COMPARE(service.document("B.xml")->elements.size(), 3);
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
        calls->selectElement(row, true);
        auto *grid = calls->properties();
        const auto fields = grid->findItems("Delay", Qt::MatchExactly);
        QCOMPARE(fields.size(), 1);
        grid->item(fields.first()->row(), 1)->setText("4.25");
        QTRY_COMPARE(service.element(row)->delay, 4.25);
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
        auto mount = main.nodes.at(main.nodes.size() - 3);
        QCOMPARE(mount.kind, FlowKind::Mounted);
        layout["groups"] = QJsonObject{{mount.key, "Relay"}};
        layout["joins"] = QJsonObject{{"Side.xml", QJsonObject{{"section", "Intro.xml"}, {"node", mount.key}}}};
        flow = FlowLayout::build(index, layout);
        QCOMPARE(flow.sections.at(1).groups.size(), main.groups.size() + 1);
        QCOMPARE(flow.sections.at(1).nodes.at(main.nodes.size() - 2).seconds, 3.);
        QCOMPARE(flow.routes.last().targetNode, main.nodes.size() - 3);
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
        QCOMPARE(pf.entries.size(), 9);
        QStringList commands;
        for (const auto &entry : pf.entries)
            if (entry.kind == "Command")
                commands << entry.name;
        commands.sort();
        QCOMPARE(commands, QStringList({"direct", "forwarded", "second"}));
        QVERIFY(pf.choices("actions").contains("SignalAlias Name=\"\""));
        QVERIFY(pf.choices("actions").contains("SendSignal Name=\"\""));
        QCOMPARE(pf.choices("ConditionalActions"), QStringList{"WaitForSignal"});
        QVERIFY(pf.choices("Computer").contains("Inbox"));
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
        QTRY_VERIFY(tabs->index().disk && tabs->index().disk->mods.entries.size() == 9);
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
        QTRY_VERIFY(tabs->index().disk && tabs->index().disk->mods.entries.size() == 9);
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
        QTRY_COMPARE(tree->model()->rowCount(tree->rootIndex()), 4);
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
        QTRY_COMPARE(secondModel->rowCount(tree->rootIndex()), 4);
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
        {
            QSettings settings(path, QSettings::IniFormat);
            hefw::MainWindow window(settings);
            window.show();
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
