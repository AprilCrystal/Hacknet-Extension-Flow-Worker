// HEFW 深度测试插件。由 HEFW 在使用者的电脑上编译，安装到游戏的 BepInEx/plugins/HEFW。
// 只有 HEFW 启动游戏时才会工作，平时启动游戏不做任何事。
// 使用系统自带的 C# 5 编译器，不要使用更新的语法。
using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Reflection;
using System.Text;
using System.Web.Script.Serialization;
using BepInEx;
using Hacknet;
using Hacknet.Extensions;
using Hacknet.Mission;
using Hacknet.PlatformAPI.Storage;
using HarmonyLib;

namespace HefwGameTest
{
    [BepInPlugin("com.hefw.gametest", "HEFW Game Test", "1.0.0")]
    [BepInDependency("com.Pathfinder.API")]
    public class GameTestPlugin : BepInEx.Hacknet.HacknetPlugin
    {
        internal const string Variable = "HEFW_GAME_TEST";
        internal static Runner Active;

        public override bool Load()
        {
            string plan = Environment.GetEnvironmentVariable(Variable);
            if (string.IsNullOrEmpty(plan) || !File.Exists(plan)) return true;
            Active = new Runner(plan, delegate(string text) { Log.LogInfo(text); });
            Hook(typeof(Game1), "Update", null, "AfterUpdate");
            Hook(typeof(ActiveMission), "isComplete", "BeforeIsComplete", null);
            Hook(typeof(DelayMission), "isComplete", "BeforeDelayGoal", null);
            Hook(typeof(SACrashComputer), "Trigger", "BeforeCrash", null);
            Hook(typeof(SALaunchHackScript), "Trigger", "BeforeHackScript", null);
            Hook(typeof(MissionFunctions), "runCommand", "BeforeCommand", null);
            return true;
        }

        private void Hook(Type type, string method, string before, string after)
        {
            HarmonyInstance.Patch(AccessTools.Method(type, method),
                before == null ? null : new HarmonyMethod(typeof(GameTestPlugin), before),
                after == null ? null : new HarmonyMethod(typeof(GameTestPlugin), after));
        }

        private static void AfterUpdate() { Active.Tick(); }

        private static bool BeforeIsComplete(ActiveMission __instance, ref bool __result)
        {
            if (Active.Solved == null || !ReferenceEquals(Active.Solved, __instance)) return true;
            __result = true;
            return false;
        }

        // 计时目标原本按真实时钟计算。跳转时改为随延迟动作一起推进，结果与帧率无关。
        // 到达所选任务后恢复原速，从头计时。
        private static bool BeforeDelayGoal(DelayMission __instance, ref bool __result)
        {
            if (!Active.Jumping) return true;
            __result = Active.Waited(__instance.time);
            return false;
        }

        // 带延迟的动作先入队，到期后再次触发时才真正执行。
        private static bool BeforeCrash(SACrashComputer __instance)
        {
            if (!Active.Jumping || __instance.Delay > 0f) return true;
            Active.Skip("CrashComputer", __instance.TargetComp);
            return false;
        }

        private static bool BeforeHackScript(SALaunchHackScript __instance)
        {
            if (!Active.Jumping || __instance.Delay > 0f) return true;
            Active.Skip("LaunchHackScript", __instance.Filepath);
            return false;
        }

        private static bool BeforeCommand(string name)
        {
            if (!Active.Jumping || name == null) return true;
            foreach (string known in new string[] { "triggerThemeHackRevenge", "triggerDLCHackRevenge", "demoFinalMissionEnd" })
                if (name.StartsWith(known, StringComparison.Ordinal))
                {
                    Active.Skip("RunFunction", name);
                    return false;
                }
            return true;
        }
    }

    internal class Runner
    {
        private const string User = "hefw_test";
        // 与 HEFW 中 Route 的上限一致。
        private const int DelayRounds = 600;

        internal bool Jumping;
        internal ActiveMission Solved;

        private readonly Action<string> log;
        private readonly JavaScriptSerializer json = new JavaScriptSerializer();
        private readonly string id, root, state, target;
        private readonly bool jump;
        private readonly List<Dictionary<string, object>> steps = new List<Dictionary<string, object>>();
        private readonly List<object> skipped = new List<object>(), notes = new List<object>();
        private Dictionary<string, object> error;
        private string phase = "starting", written = "";
        private int step;
        // 跳转时推进的总时间，以及进入当前任务时的读数。
        private double clock, entered;
        private ActiveMission current;
        private OS session;
        private IEnumerator<bool> work;

        internal Runner(string planPath, Action<string> logger)
        {
            log = logger;
            json.MaxJsonLength = int.MaxValue;
            Dictionary<string, object> plan = (Dictionary<string, object>)json.DeserializeObject(File.ReadAllText(planPath, Encoding.UTF8));
            id = Text(plan, "id");
            root = Text(plan, "root").Replace('\\', '/').TrimEnd('/');
            state = Text(plan, "state");
            target = Text(plan, "target");
            jump = Flag(plan, "jump");
            foreach (object item in (object[])plan["steps"]) steps.Add((Dictionary<string, object>)item);
            work = Run().GetEnumerator();
            Write();
        }

        private static string Text(Dictionary<string, object> from, string key)
        {
            object value;
            return from.TryGetValue(key, out value) && value != null ? value.ToString() : "";
        }

        private static bool Flag(Dictionary<string, object> from, string key)
        {
            object value;
            return from.TryGetValue(key, out value) && value is bool && (bool)value;
        }

        internal void Skip(string action, string subject)
        {
            log("Skipped while jumping: " + action + " " + subject);
            if (skipped.Count < 200) skipped.Add(Pair("action", action, "target", subject));
        }

        private void Note(string code, string subject)
        {
            log(code + ": " + subject);
            if (notes.Count < 200) notes.Add(Pair("code", code, "target", subject));
        }

        private static Dictionary<string, object> Pair(params string[] values)
        {
            Dictionary<string, object> result = new Dictionary<string, object>();
            for (int i = 0; i < values.Length; i += 2) result[values[i]] = values[i + 1] ?? "";
            return result;
        }

        // 每帧一次。任何异常都只结束跳转，不影响游戏本身。
        internal void Tick()
        {
            if (work == null) return;
            try
            {
                if (Jumping && (session == null || session.HasExitedAndEnded)) Stop(Pair("code", "left"));
                if (Jumping && !ReferenceEquals(current, session.currentMission))
                {
                    current = session.currentMission;
                    entered = clock;
                }
                if (!work.MoveNext()) work = null;
            }
            catch (Exception ex)
            {
                log(ex.ToString());
                Stop(Pair("code", "exception", "message", ex.Message, "detail", ex.ToString()));
            }
        }

        internal bool Waited(float time)
        {
            return ReferenceEquals(current, session.currentMission) && clock - entered >= time - 0.001;
        }

        private void Stop(Dictionary<string, object> reason)
        {
            error = reason;
            Jumping = false;
            Solved = null;
            Restore();
            // 尚未进入扩展就失败时没有可以继续的内容。
            if (session == null) phase = "failed";
            work = Watch().GetEnumerator();
        }

        private static T Screen<T>() where T : class
        {
            foreach (GameScreen screen in Game1.getSingleton().sman.GetScreens())
            {
                T found = screen as T;
                if (found != null && !screen.IsExiting) return found;
            }
            return null;
        }

        private ExtensionInfo info;
        private bool allowSave, hasIntro, hasTutorial, changed;

        private void Restore()
        {
            if (!changed) return;
            changed = false;
            info.AllowSave = allowSave;
            info.HasIntroStartup = hasIntro;
            info.StartsWithTutorial = hasTutorial;
        }

        private IEnumerable<bool> Run()
        {
            MainMenu menu;
            while ((menu = Screen<MainMenu>()) == null) yield return true;
            // 等主菜单画出来，之后的确认框才能显示。
            for (int i = 0; i < 30; ++i) yield return true;

            phase = "loading";
            Write();
            yield return true;
            info = ExtensionInfo.ReadExtensionInfo(root);
            menu.State = MainMenu.MainMenuState.Extensions;
            menu.extensionsScreen.ActivateExtensionPage(info);
            int waited = 0;
            // 扩展自带插件时，Pathfinder 会请使用者在游戏里确认。
            while (!Settings.IsInExtensionMode || !ReferenceEquals(ExtensionLoader.ActiveExtensionInfo, info) ||
                   !ReferenceEquals(menu.extensionsScreen.ExtensionInfoToShow, info))
            {
                if (++waited == 60)
                {
                    phase = "confirm";
                    Write();
                }
                if (waited > 60 && !ReferenceEquals(Screen<MainMenu>(), menu)) throw new InvalidOperationException("The extension page was closed.");
                yield return true;
            }
            phase = "loading";
            Write();
            for (int i = 0; i < 5; ++i) yield return true;

            SaveFileManager.DeleteUser(User);
            OS.WillLoadSave = false;
            allowSave = info.AllowSave;
            hasIntro = info.HasIntroStartup;
            hasTutorial = info.StartsWithTutorial;
            if (jump)
            {
                changed = true;
                info.AllowSave = false;
                info.HasIntroStartup = false;
                info.StartsWithTutorial = false;
            }
            MainMenu.CreateNewAccountForExtensionAndStart(User, "hefw", Game1.getSingleton().sman, menu, menu.extensionsScreen);
            OS os;
            while ((os = Screen<OS>()) == null)
            {
                if (++waited > 1200) throw new InvalidOperationException("The game did not start a session. " + MainMenu.AccumErrors);
                yield return true;
            }
            session = os;
            while (!os.isLoaded || !os.canRunContent || os.bootingUp)
            {
                if (os.HasExitedAndEnded) throw new InvalidOperationException("The session ended while loading.");
                yield return true;
            }

            if (jump)
            {
                Jumping = true;
                phase = "jumping";
                foreach (bool frame in Wait(10)) yield return frame;
                for (step = 0; step < steps.Count; ++step)
                {
                    Write();
                    foreach (bool frame in Perform(os, steps[step])) yield return frame;
                    if (error != null) break;
                }
                if (error == null) foreach (bool frame in Expect(os, target)) yield return frame;
                Jumping = false;
                Solved = null;
                Restore();
            }
            foreach (bool frame in Watch()) yield return frame;
        }

        // 持续报告当前任务与状态，直到游戏结束。
        private IEnumerable<bool> Watch()
        {
            while (true)
            {
                if (session != null)
                {
                    OS now = Screen<OS>();
                    if (now != null) session = now;
                    phase = now == null ? "menu" : "ready";
                }
                Write();
                foreach (bool frame in Wait(10)) yield return frame;
            }
        }

        private static IEnumerable<bool> Wait(int frames)
        {
            for (int i = 0; i < frames; ++i) yield return true;
        }

        // 任务切换可能晚几帧，稍等后仍不一致才算偏离路线。
        private IEnumerable<bool> Expect(OS os, string mission)
        {
            // 游戏不限定帧率，帧数和时间都要足够。
            DateTime start = DateTime.UtcNow;
            for (int i = 0; (i < 180 || (DateTime.UtcNow - start).TotalSeconds < 3) && !Same(Current(os), mission); ++i) yield return true;
            if (!Same(Current(os), mission)) error = Pair("code", "deviated", "expected", mission, "actual", Current(os));
        }

        private IEnumerable<bool> Perform(OS os, Dictionary<string, object> item)
        {
            string kind = Text(item, "kind"), mission = Text(item, "mission"), node = Text(item, "node");
            if (kind == "delays")
            {
                bool ends = Flag(item, "ends");
                if (ends)
                {
                    foreach (bool frame in Expect(os, mission)) yield return frame;
                    if (error != null) yield break;
                }
                foreach (bool frame in Delays(os, Text(item, "until"), ends)) yield return frame;
                Solved = null;
                yield break;
            }
            // 直接载入不依赖前面的进度。
            if (kind != "load") foreach (bool frame in Expect(os, mission)) yield return frame;
            if (error != null) yield break;
            switch (kind)
            {
                case "visit":
                    foreach (bool frame in Visit(os, node, Flag(item, "admin"))) yield return frame;
                    break;
                case "flag":
                    os.Flags.AddFlag(Text(item, "flag"));
                    break;
                case "solve":
                    Solved = os.currentMission;
                    break;
                case "finish":
                    Finish(os, Text(item, "branch"));
                    Solved = null;
                    break;
                case "accept":
                    if (!Accept(os, node, Text(item, "contract"))) error = Pair("code", "contract", "expected", Text(item, "contract"), "actual", node);
                    break;
                case "submit":
                    Solved = os.currentMission;
                    if (!Submit(os, node)) error = Pair("code", "contract", "expected", mission, "actual", node);
                    Solved = null;
                    break;
                case "load":
                    ComputerLoader.loadMission(root + "/" + Text(item, "contract"));
                    os.currentMission.ActivateSuppressedStartFunctionIfPresent();
                    break;
                default:
                    throw new InvalidOperationException("Unknown step " + kind);
            }
            foreach (bool frame in Wait(4)) yield return frame;
        }

        private static Computer Find(OS os, string name)
        {
            foreach (Computer c in os.netMap.nodes)
                if (string.Equals(c.idName, name, StringComparison.OrdinalIgnoreCase)) return c;
            return Programs.getComputer(os, name);
        }

        // 每一步都留出几帧，让游戏检查 OnConnect、OnAdminGained 与 OnDisconnect。
        private IEnumerable<bool> Visit(OS os, string node, bool admin)
        {
            Computer c = Find(os, node);
            if (c == null)
            {
                Note("missingNode", node);
                yield break;
            }
            Programs.connect(new string[] { "connect", c.ip }, os);
            foreach (bool frame in Wait(4)) yield return frame;
            if (!ReferenceEquals(os.connectedComp, c)) Note("refused", node);
            if (admin && c.adminIP != os.thisComputer.ip)
            {
                c.giveAdmin(os.thisComputer.ip);
                foreach (bool frame in Wait(4)) yield return frame;
            }
            Programs.disconnect(new string[] { "disconnect" }, os);
        }

        private static bool KeepsBranches()
        {
            foreach (Assembly item in AppDomain.CurrentDomain.GetAssemblies())
                if (item.GetType("Pathfinder.BaseGameFixes.KeepBranchesOnMailMissionCompletion") != null) return true;
            return false;
        }

        private static void Finish(OS os, string branch)
        {
            if (branch == "")
            {
                os.currentMission.finish();
                return;
            }
            foreach (ActiveMission item in os.branchMissions.ToArray())
            {
                if (!Same(Relative(item.reloadGoalsSourceFile), branch)) continue;
                item.finish();
                // 与邮件界面一致：回信完成分支后，旧版 Pathfinder 会清空后续任务自带的分支。
                if (!item.activeCheck && !KeepsBranches()) os.branchMissions.Clear();
                return;
            }
            throw new InvalidOperationException("Branch mission is not available: " + branch);
        }

        private bool Accept(OS os, string node, string contract)
        {
            Computer c = Find(os, node);
            if (c == null) return false;
            DLCHubServer dhs = c.getDaemon(typeof(DLCHubServer)) as DLCHubServer;
            if (dhs != null)
                foreach (DLCHubServer.ClaimableMission item in dhs.ActiveMissions)
                    if (!item.IsComplete && item.AgentClaim == null && Same(Relative(item.Mission.reloadGoalsSourceFile), contract))
                    {
                        dhs.PlayerAcceptMission(item);
                        if (item.AgentClaim != null) return true;
                        // 其他插件拦下了接取，例如 HNC 要求先组队。按游戏原来的步骤接取。
                        Note("claimed", contract);
                        item.AgentClaim = os.defaultUser.name;
                        os.currentMission = item.Mission;
                        item.Mission.ActivateSuppressedStartFunctionIfPresent();
                        dhs.ReSerializeActiveMissions();
                        return true;
                    }
            MissionHubServer hub = c.getDaemon(typeof(MissionHubServer)) as MissionHubServer;
            if (hub != null)
                foreach (KeyValuePair<string, ActiveMission> item in hub.listingMissions)
                {
                    if (!Same(Relative(item.Value.reloadGoalsSourceFile), contract)) continue;
                    for (int i = 0; i < hub.listingsFolder.files.Count; ++i)
                        if (hub.getIDStringForContractFile(hub.listingsFolder.files[i]) == item.Key)
                        {
                            hub.acceptMission(item.Value, i, item.Key);
                            if (!hub.listingMissions.ContainsKey(item.Key)) return true;
                            Note("claimed", contract);
                            os.currentMission = item.Value;
                            ComputerLoader.readMission(item.Value.reloadGoalsSourceFile);
                            item.Value.sendEmail(os);
                            item.Value.ActivateSuppressedStartFunctionIfPresent();
                            hub.listingsFolder.files.RemoveAt(i);
                            hub.listingMissions.Remove(item.Key);
                            return true;
                        }
                }
            MissionListingServer list = c.getDaemon(typeof(MissionListingServer)) as MissionListingServer;
            if (list != null)
                for (int i = 0; i < list.missions.Count; ++i)
                {
                    ActiveMission item = list.missions[i];
                    if (!Same(Relative(item.reloadGoalsSourceFile), contract)) continue;
                    os.currentMission = item;
                    ComputerLoader.readMission(item.reloadGoalsSourceFile);
                    item.sendEmail(os);
                    item.ActivateSuppressedStartFunctionIfPresent();
                    list.removeMission(i);
                    return true;
                }
            return false;
        }

        private static bool Submit(OS os, string node)
        {
            Computer c = Find(os, node);
            DLCHubServer dhs = c == null ? null : c.getDaemon(typeof(DLCHubServer)) as DLCHubServer;
            if (dhs == null) return false;
            foreach (DLCHubServer.ClaimableMission item in dhs.ActiveMissions.ToArray())
                if (!item.IsComplete && item.AgentClaim == os.defaultUser.name) return dhs.PlayerAttemptCompleteMission(item, false);
            return false;
        }

        // 依次让先前留下的延迟动作到期，由游戏自己执行，先后顺序不变。
        // 任务改变，或到达 until 时停止。ends 表示当前任务应当在途中自行完成，
        // 动作都执行完仍未完成时（例如联机插件跳过了其他角色的动作）让它完成。
        private IEnumerable<bool> Delays(OS os, string until, bool ends)
        {
            string before = Current(os);
            int quiet = 0;
            for (int round = 0; round < DelayRounds; ++round)
            {
                if (until == "" ? !Same(Current(os), before) : Same(Current(os), until)) yield break;
                float least = float.MaxValue;
                Queues(os, delegate(float left) { least = Math.Min(least, left); return left; });
                if (least == float.MaxValue)
                {
                    if (++quiet > 4)
                    {
                        if (!ends || Solved != null || os.currentMission == null) yield break;
                        Solved = os.currentMission;
                        quiet = 0;
                    }
                }
                else
                {
                    quiet = 0;
                    if (least > 0f)
                    {
                        clock += least;
                        Queues(os, delegate(float left) { return left - least; });
                    }
                }
                yield return true;
            }
            Note("endlessDelays", before);
        }

        private static void Queues(OS os, Func<float, float> change)
        {
            foreach (Computer c in os.netMap.nodes)
                foreach (Daemon daemon in c.daemons)
                {
                    IRCDaemon irc = daemon as IRCDaemon;
                    DLCHubServer dhs = daemon as DLCHubServer;
                    FastActionHost fast = daemon as FastActionHost;
                    if (irc != null) Queue(irc.DelayedActions, change);
                    if (dhs != null) Queue(dhs.DelayedActions, change);
                    if (fast != null && fast.DelayedActions != null)
                    {
                        List<KeyValuePair<float, SerializableAction>> items = fast.DelayedActions.Actions;
                        for (int i = 0; i < items.Count; ++i)
                            items[i] = new KeyValuePair<float, SerializableAction>(change(items[i].Key), items[i].Value);
                    }
                }
            if (os.EffectsUpdater.ScreenBleedActive)
                os.EffectsUpdater.ScreenBleedTimeLeft = change(os.EffectsUpdater.ScreenBleedTimeLeft);
        }

        private static void Queue(DelayableActionSystem system, Func<float, float> change)
        {
            if (system == null || system.folder == null) return;
            foreach (FileEntry file in system.folder.files)
            {
                int end = file.data.IndexOf('\n');
                float left;
                if (end < 0 || !float.TryParse(file.data.Substring(0, end), NumberStyles.Float, CultureInfo.InvariantCulture, out left)) continue;
                float next = change(left);
                if (next != left) file.data = next.ToString("0.0000000000", CultureInfo.InvariantCulture) + file.data.Substring(end);
            }
        }

        private static string Current(OS os)
        {
            return os.currentMission == null ? "" : Relative(os.currentMission.reloadGoalsSourceFile);
        }

        private static string Relative(string path)
        {
            if (path == null) return "";
            string text = path.Replace('\\', '/');
            while (text.Contains("//")) text = text.Replace("//", "/");
            text = text.Replace("/./", "/");
            string folder = ExtensionLoader.ActiveExtensionInfo == null ? "" : ExtensionLoader.ActiveExtensionInfo.FolderPath.Replace('\\', '/').TrimEnd('/');
            while (folder.Contains("//")) folder = folder.Replace("//", "/");
            if (folder != "" && text.StartsWith(folder + "/", StringComparison.OrdinalIgnoreCase)) text = text.Substring(folder.Length + 1);
            return text.TrimStart('/');
        }

        private static bool Same(string a, string b)
        {
            return string.Equals(a, b, StringComparison.OrdinalIgnoreCase);
        }

        private void Write()
        {
            Dictionary<string, object> data = new Dictionary<string, object>();
            data["id"] = id;
            data["phase"] = phase;
            data["step"] = step;
            data["steps"] = steps.Count;
            data["skipped"] = skipped;
            data["notes"] = notes;
            data["error"] = error;
            OS os = session;
            if (os != null && os.isLoaded && phase != "menu")
            {
                data["mission"] = Current(os);
                List<string> branches = new List<string>();
                foreach (ActiveMission item in os.branchMissions) branches.Add(Relative(item.reloadGoalsSourceFile));
                data["branches"] = branches;
                data["flags"] = new List<string>(os.Flags.Flags);
                data["faction"] = os.currentFaction == null ? "" : os.currentFaction.idName;
                List<object> factions = new List<object>();
                if (os.allFactions != null)
                    foreach (Faction item in os.allFactions.factions.Values)
                    {
                        Dictionary<string, object> entry = Pair("id", item.idName, "name", item.name);
                        entry["value"] = item.playerValue;
                        factions.Add(entry);
                    }
                data["factions"] = factions;
                List<object> nodes = new List<object>();
                foreach (int index in os.netMap.visibleNodes)
                {
                    if (index < 0 || index >= os.netMap.nodes.Count) continue;
                    Computer c = os.netMap.nodes[index];
                    Dictionary<string, object> entry = Pair("id", c.idName, "name", c.name, "ip", c.ip);
                    entry["admin"] = c.adminIP == os.thisComputer.ip;
                    nodes.Add(entry);
                }
                data["nodes"] = nodes;
            }
            string text = json.Serialize(data);
            if (text == written) return;
            try
            {
                string temporary = state + ".tmp";
                File.WriteAllText(temporary, text, new UTF8Encoding(false));
                if (File.Exists(state)) File.Replace(temporary, state, null);
                else File.Move(temporary, state);
                written = text;
            }
            catch (IOException) { }
            catch (UnauthorizedAccessException) { }
        }
    }
}
