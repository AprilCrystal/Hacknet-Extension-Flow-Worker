// Metadata only. The reader must work without instantiating these classes.
using System;
namespace BepInEx {
    public class BepInPlugin : Attribute { public BepInPlugin(string id, string name, string version) {} }
}
namespace Pathfinder.Port {
    public class PortRecord { public PortRecord(string protocol, string display, int port) {} }
    public static class PortManager { public static void RegisterPort(string protocol, string display, int port) {} }
}
namespace Pathfinder.Replacements {
    public static class ExtensionInfoLoader { public static void AddLanguage(string name) {} }
}
namespace Pathfinder.Meta.Load {
    public class PortAttribute : Attribute {}
    public class MissionExecutorAttribute : Attribute { public MissionExecutorAttribute(string name) {} }
    public class ExtensionInfoExecutorAttribute : Attribute { public ExtensionInfoExecutorAttribute(string name) {} }
    public class ActionAttribute : Attribute { public ActionAttribute(string name) {} }
    public class DaemonAttribute : Attribute {}
    public class GoalAttribute : Attribute { public GoalAttribute(string name) {} }
    public class ComputerExecutorAttribute : Attribute { public ComputerExecutorAttribute(string name) {} }
}
namespace Pathfinder.Util {
    public class XMLStorageAttribute : Attribute { public bool IsContent { get; set; } }
}
namespace Pathfinder.Action {
    public class DelayablePathfinderAction {}
    public static class ConditionManager { public static void RegisterCondition<T>(string name) {} }
    public static class ActionManager { public static void RegisterAction(Type type, string name) {} }
}
namespace Pathfinder.Command {
    public static class CommandManager {
        public static void RegisterCommand(string name, System.Action handler, bool complete = true, bool sensitive = false) {}
    }
}
[BepInEx.BepInPlugin("fixture.mod","测试插件","1.0")]
class Plugin {
    [Pathfinder.Meta.Load.Port]
    public Pathfinder.Port.PortRecord port = new Pathfinder.Port.PortRecord("relay", "Relay", 5544);
    public Plugin() { throw new Exception(); }
    static Action cached;
    static void Handle() {}
    static Action Make(string label) { return Handle; }
    static void Forward(string name, Action handler, string usage, string help) {
        Pathfinder.Command.CommandManager.RegisterCommand(name, handler);
    }
    void Load() {
        Pathfinder.Port.PortManager.RegisterPort("signal", "Signal", 5555);
        Pathfinder.Replacements.ExtensionInfoLoader.AddLanguage("demo-lang");
        Pathfinder.Command.CommandManager.RegisterCommand("direct", cached ?? (cached = Handle));
        Forward("forwarded", Make("not-a-command"), "[file]", "help text");
        Forward("second", Handle, "", "second help");
        Pathfinder.Action.ConditionManager.RegisterCondition<Wait>("WaitForSignal");
        Pathfinder.Action.ActionManager.RegisterAction(typeof(Signal), "SignalAlias");
    }
}
[Pathfinder.Meta.Load.MissionExecutor("mission.Slot")]
class Slot {}
[Pathfinder.Meta.Load.ExtensionInfoExecutor("ModOptions")]
class Options {}
[Pathfinder.Meta.Load.Action("TimedSignal")]
class Timed : Pathfinder.Action.DelayablePathfinderAction {}
class Wait {}
[Pathfinder.Meta.Load.Action("SendSignal")]
class Signal {
    [Pathfinder.Util.XMLStorage] public string Name { get; set; }
    [Pathfinder.Util.XMLStorage(IsContent=true)] public string Body { get; set; }
}
[Pathfinder.Meta.Load.Daemon] class Inbox {
    public enum DisplayMode { Quiet, Normal }
    [Pathfinder.Util.XMLStorage] public bool Enabled { get; set; }
    [Pathfinder.Util.XMLStorage] public DisplayMode Mode { get; set; }
}
[Pathfinder.Meta.Load.Goal("CheckSignal")] class Goal {}
[Pathfinder.Meta.Load.ComputerExecutor("Computer.SignalPort")] class Loader {}
