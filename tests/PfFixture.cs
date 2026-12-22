// Metadata only. The reader must work without instantiating these classes.
using System;
namespace BepInEx {
    public class BepInPlugin : Attribute { public BepInPlugin(string id, string name, string version) {} }
}
namespace Pathfinder.Meta.Load {
    public class ActionAttribute : Attribute { public ActionAttribute(string name) {} }
    public class DaemonAttribute : Attribute {}
    public class GoalAttribute : Attribute { public GoalAttribute(string name) {} }
    public class ComputerExecutorAttribute : Attribute { public ComputerExecutorAttribute(string name) {} }
}
namespace Pathfinder.Util {
    public class XMLStorageAttribute : Attribute { public bool IsContent { get; set; } }
}
namespace Pathfinder.Action {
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
    public Plugin() { throw new Exception(); }
    static Action cached;
    static void Handle() {}
    static Action Make(string label) { return Handle; }
    static void Forward(string name, Action handler, string usage, string help) {
        Pathfinder.Command.CommandManager.RegisterCommand(name, handler);
    }
    void Load() {
        Pathfinder.Command.CommandManager.RegisterCommand("direct", cached ?? (cached = Handle));
        Forward("forwarded", Make("not-a-command"), "[file]", "help text");
        Forward("second", Handle, "", "second help");
        Pathfinder.Action.ConditionManager.RegisterCondition<Wait>("WaitForSignal");
        Pathfinder.Action.ActionManager.RegisterAction(typeof(Signal), "SignalAlias");
    }
}
class Wait {}
[Pathfinder.Meta.Load.Action("SendSignal")]
class Signal {
    [Pathfinder.Util.XMLStorage] public string Name { get; set; }
    [Pathfinder.Util.XMLStorage(IsContent=true)] public string Body { get; set; }
}
[Pathfinder.Meta.Load.Daemon] class Inbox {}
[Pathfinder.Meta.Load.Goal("CheckSignal")] class Goal {}
[Pathfinder.Meta.Load.ComputerExecutor("Computer.SignalPort")] class Loader {}
