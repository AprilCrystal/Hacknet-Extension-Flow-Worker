// Separate process, read one managed PE as data. Never load the plugin or resolve dependencies.
using System;
using System.IO;
using System.Linq;
using System.Text;
using System.Collections.Generic;
using System.Web.Script.Serialization;
using Mono.Cecil;
using Mono.Cecil.Cil;

class PfReader {
    sealed class NoResolver : IAssemblyResolver {
        public AssemblyDefinition Resolve(AssemblyNameReference n) { throw new AssemblyResolutionException(n); }
        public AssemblyDefinition Resolve(AssemblyNameReference n, ReaderParameters p) { return Resolve(n); }
        public void Dispose() {}
    }
    static Dictionary<string,TypeDefinition> types = new Dictionary<string,TypeDefinition>();
    static List<object> entries = new List<object>();
    static List<string> plugins = new List<string>();
    static HashSet<string> seen = new HashSet<string>();
    static int unresolved;
    static readonly Dictionary<string,string> calls = new Dictionary<string,string> {
        {"Action.ActionManager.RegisterAction","Action"}, {"Action.ConditionManager.RegisterCondition","Condition"},
        {"Daemon.DaemonManager.RegisterDaemon","Daemon"}, {"Mission.GoalManager.RegisterGoal","Goal"},
        {"Administrator.AdministratorManager.RegisterAdministrator","Administrator"},
        {"Executable.ExecutableManager.RegisterExecutable","Executable"},
        {"Replacements.ContentLoader.RegisterExecutor","ComputerExecutor"},
        {"Replacements.MissionLoader.RegisterExecutor","MissionExecutor"},
        {"Replacements.ExtensionInfoLoader.RegisterExecutor","ExtensionInfoExecutor"},
        {"Replacements.ExtensionInfoLoader.AddLanguage","Language"},
        {"Command.CommandManager.RegisterCommand","Command"}, {"Port.PortManager.RegisterPort","Port"}
    };
    static bool PublicInstance(MethodDefinition m) { return m != null && m.IsPublic && !m.IsStatic; }
    static void ReadStorage(ICustomAttributeProvider member, string name, TypeReference type,
                            SortedDictionary<string,string> fields, ref string content, ref string contentKind) {
        foreach (var a in member.CustomAttributes) {
            if (a.AttributeType.FullName != "Pathfinder.Util.XMLStorageAttribute") continue;
            var kind = a.Properties.Any(p => p.Name == "Converter") ? "text" : FieldKind(type);
            if (a.Properties.Any(p => p.Name == "IsContent" && true.Equals(p.Argument.Value))) {
                if (content == null) { content = name; contentKind = kind; }
            } else if (!fields.ContainsKey(name)) fields[name] = kind;
        }
    }
    static string FieldKind(TypeReference field) {
        switch (field.FullName) {
            case "System.Boolean": return "bool";
            case "System.Int16": case "System.Int32": case "System.Int64":
            case "System.UInt16": case "System.UInt32": case "System.UInt64":
            case "System.Byte": case "System.SByte": case "System.Single":
            case "System.Double": case "System.Decimal": return "number";
        }
        TypeDefinition local;
        if (types.TryGetValue(field.FullName, out local) && local.IsEnum) {
            var names = local.Fields.Where(x => x.IsLiteral && x.IsStatic).Take(128).Select(x => x.Name);
            return "enum:" + String.Join("|", names);
        }
        return "text";
    }
    static void Add(string kind, string name, TypeReference type, string source) {
        if (String.IsNullOrWhiteSpace(name) || name.Length > 250) { unresolved++; return; }
        string cls = type == null ? "" : type.FullName;
        if (!seen.Add(kind + "|" + name + "|" + cls)) return;
        if (entries.Count >= 4096) throw new InvalidDataException();
        var fields = new SortedDictionary<string,string>(StringComparer.Ordinal);
        TypeDefinition t;
        string content = null, contentKind = null;
        bool delayable = false;
        string key = cls;
        for (int depth=0; depth<20 && types.TryGetValue(key, out t); depth++) {
            foreach (var f in t.Fields)
                if (f.IsPublic && !f.IsStatic) ReadStorage(f,f.Name,f.FieldType,fields,ref content,ref contentKind);
            foreach (var p in t.Properties)
                if (PublicInstance(p.GetMethod) && PublicInstance(p.SetMethod)) ReadStorage(p,p.Name,p.PropertyType,fields,ref content,ref contentKind);
            if (t.BaseType == null) break;
            key = t.BaseType.FullName;
            if (key == "Pathfinder.Action.DelayablePathfinderAction") delayable = true;
        }
        entries.Add(new {kind, name, cls, source, content, contentKind, delayable, fields = fields.Keys.Take(128).ToArray(), fieldKinds = fields.Take(128).ToDictionary(p => p.Key,p => p.Value)});
    }
    // Recognize literal PortRecord initializers without invoking getters or constructors.
    static void PortAttribute(TypeDefinition t, ICustomAttributeProvider member) {
        var field = member as FieldDefinition;
        var prop = member as PropertyDefinition;
        var backing = prop == null ? null : "<" + prop.Name + ">k__BackingField";
        var names = new HashSet<string>();
        foreach (var m in t.Methods) {
            if (!m.HasBody || !(m.IsConstructor || (prop != null && m == prop.GetMethod))) continue;
            foreach (var i in m.Body.Instructions) {
                var ctor = i.Operand as MethodReference;
                if (i.OpCode != OpCodes.Newobj || ctor == null ||
                    ctor.DeclaringType.FullName != "Pathfinder.Port.PortRecord") continue;
                var next = i.Next;
                if (next == null) continue;
                var dest = next.Operand as FieldReference;
                bool assigned = (next.OpCode == OpCodes.Stfld || next.OpCode == OpCodes.Stsfld) &&
                                dest != null && (dest == field || dest.Name == backing);
                if (!assigned && !(prop != null && m == prop.GetMethod && next.OpCode == OpCodes.Ret)) continue;
                var arg = Argument(i,0);
                if (arg != null && arg.OpCode == OpCodes.Ldstr) names.Add((string)arg.Operand);
            }
        }
        if (names.Count == 1) Add("Port",names.First(),null,"attribute");
        else unresolved++;
    }
    static void Attributes(TypeDefinition t, ICustomAttributeProvider member) {
        foreach (var a in member.CustomAttributes) {
            string attr = a.AttributeType.FullName;
            if (!attr.StartsWith("Pathfinder.Meta.Load.", StringComparison.Ordinal) || !attr.EndsWith("Attribute")) continue;
            string kind = a.AttributeType.Name.Substring(0, a.AttributeType.Name.Length - 9);
            if (!calls.ContainsValue(kind)) continue;
            // First constructor argument is a serialized string. Later arguments may
            // be external enums, so avoid resolving their assemblies.
            string name = t.Name;
            if (a.Constructor.Parameters.Count > 0 && a.Constructor.Parameters[0].ParameterType.FullName == "System.String") {
                using (var r = new BinaryReader(new MemoryStream(a.GetBlob()))) {
                    if (r.ReadUInt16() != 1) continue;
                    name = r.ReadString();
                }
            } else if (kind == "Port") { PortAttribute(t,member); continue; }
            Add(kind, name, t, "attribute");
        }
    }
    static Instruction Prev(Instruction i) {
        if (i == null) return null;
        do { i = i.Previous; } while (i != null && i.OpCode == OpCodes.Nop);
        return i;
    }
    // Track a single argument backwards by its depth on the IL evaluation stack.
    // In particular, the last string before a wrapper call is often help text.
    static Instruction Argument(Instruction call, int index) {
        var target = (MethodReference)call.Operand;
        int above = target.Parameters.Count - 1 - index;
        if (above < 0) return null;
        var p = Prev(call);
        for (int step = 0; p != null && step < 128; step++, p = Prev(p)) {
            if (p.OpCode == OpCodes.Stsfld && Prev(p) != null && Prev(p).OpCode == OpCodes.Dup) {
                // Roslyn: ldsfld; dup; brtrue ready; pop; ...; newobj; dup; stsfld; ready:
                var branch = Prev(p);
                for (int n=0; n<10 && branch!=null && branch.OpCode != OpCodes.Pop; n++) branch = Prev(branch);
                branch = Prev(branch);
                var load = Prev(Prev(branch));
                if (load != null && load.OpCode == OpCodes.Ldsfld && load.Operand == p.Operand &&
                    Prev(branch).OpCode == OpCodes.Dup && branch.Operand == p.Next &&
                    (branch.OpCode == OpCodes.Brtrue || branch.OpCode == OpCodes.Brtrue_S)) {
                    p = load;
                }
            }
            if (p.OpCode == OpCodes.Newobj || p.OpCode == OpCodes.Call || p.OpCode == OpCodes.Callvirt) {
                var method = (MethodReference)p.Operand;
                bool ctor = p.OpCode == OpCodes.Newobj;
                if (ctor || method.ReturnType.MetadataType != MetadataType.Void) {
                    if (above == 0) return null;
                    above--;
                }
                above += method.Parameters.Count + (!ctor && method.HasThis ? 1 : 0);
                continue;
            }
            if (p.OpCode.FlowControl != FlowControl.Next ||
                p.OpCode.StackBehaviourPop != StackBehaviour.Pop0) return null;
            switch (p.OpCode.StackBehaviourPush) {
                case StackBehaviour.Pushi:
                case StackBehaviour.Pushi8:
                case StackBehaviour.Pushr4:
                case StackBehaviour.Pushr8:
                case StackBehaviour.Push1:
                case StackBehaviour.Pushref:
                    if (above-- == 0) return p;
                    break;
                default: return null;
            }
        }
        return null;
    }
    static Dictionary<MethodDefinition,List<Instruction>> callers = new Dictionary<MethodDefinition,List<Instruction>>();
    static void Command(MethodDefinition owner, Instruction call, int index, int depth) {
        var value = Argument(call,index);
        if (value != null && value.OpCode == OpCodes.Ldstr) {
            Add("Command",(string)value.Operand,null,depth == 0 ? "call" : "forwarded");
            return;
        }
        int arg = -1;
        if (value != null) {
            switch (value.OpCode.Code) {
                case Code.Ldarg_0: case Code.Ldarg_1: case Code.Ldarg_2: case Code.Ldarg_3:
                    arg = (int)value.OpCode.Code - (int)Code.Ldarg_0 - (owner.HasThis ? 1 : 0);
                    break;
                case Code.Ldarg: case Code.Ldarg_S:
                    arg = ((ParameterDefinition)value.Operand).Index;
                    break;
            }
        }
        List<Instruction> sites;
        if (arg < 0 || depth >= 3 || !callers.TryGetValue(owner,out sites)) { unresolved++; return; }
        foreach (var site in sites)
            Command(containers[site],site,arg,depth+1);
    }
    static Dictionary<Instruction,MethodDefinition> containers = new Dictionary<Instruction,MethodDefinition>();
    static void IndexCalls(MethodDefinition m) {
        if (!m.HasBody) return;
        foreach (var i in m.Body.Instructions) {
            if (i.OpCode != OpCodes.Call && i.OpCode != OpCodes.Callvirt) continue;
            var target = i.Operand as MethodDefinition;
            if (target == null || !target.Parameters.Any(p => p.ParameterType.MetadataType == MetadataType.String)) continue;
            List<Instruction> sites;
            if (!callers.TryGetValue(target,out sites)) callers[target] = sites = new List<Instruction>();
            sites.Add(i);
            containers[i] = m;
        }
    }
    static void Calls(MethodDefinition m) {
        if (!m.HasBody) return;
        foreach (var i in m.Body.Instructions) {
            if (i.OpCode != OpCodes.Call) continue;
            var method = i.Operand as MethodReference;
            if (method == null || !method.DeclaringType.FullName.StartsWith("Pathfinder.")) continue;
            string kind;
            if (!calls.TryGetValue(method.DeclaringType.FullName.Substring(11) + "." + method.Name, out kind)) continue;
            var generic = method as GenericInstanceMethod;
            TypeReference type = generic == null ? null : generic.GenericArguments.FirstOrDefault();
            var p = Prev(i);
            string name = null;
            if (kind == "Port" || kind == "Language") {
                var protocol = Argument(p != null && p.OpCode == OpCodes.Newobj ? p : i,0);
                if (protocol != null && protocol.OpCode == OpCodes.Ldstr)
                    name = (string)protocol.Operand;
                Add(kind,name,null,"call");
                continue;
            }
            if (kind == "Command") {
                Command(m,i,0,0);
                continue;
            }
            if (kind.EndsWith("Executor")) p = Prev(p);
            bool named = method.Parameters.Any(x => x.ParameterType.FullName == "System.String");
            if (named && p != null && p.OpCode == OpCodes.Ldstr) {
                name = (string)p.Operand;
                p = Prev(p);
            }
            if (type == null && p != null && p.OpCode == OpCodes.Call && Prev(p) != null && Prev(p).OpCode == OpCodes.Ldtoken)
                type = Prev(p).Operand as TypeReference;
            if (!named && type != null) name = type.Name;
            Add(kind,name,type,"call");
        }
    }
    static int Main(string[] args) {
        try {
            using (var module = ModuleDefinition.ReadModule(args[0], new ReaderParameters {AssemblyResolver = new NoResolver()})) {
                if (module.Assembly == null) return 2;
                foreach (var t in module.GetTypes()) {
                    types[t.FullName] = t;
                    foreach (var a in t.CustomAttributes)
                        if (a.AttributeType.FullName == "BepInEx.BepInPlugin" && a.ConstructorArguments.Count == 3)
                            plugins.Add(String.Join(" · ", a.ConstructorArguments.Select(x => Convert.ToString(x.Value))));
                }
                foreach (var t in types.Values)
                    foreach (var m in t.Methods) IndexCalls(m);
                bool auto = types.Values.Any(t => t.CustomAttributes.Any(a => a.AttributeType.FullName=="BepInEx.BepInPlugin")
                    && !t.CustomAttributes.Any(a => a.AttributeType.FullName=="Pathfinder.Meta.Load.IgnorePluginAttribute"));
                foreach (var t in types.Values) {
                    if (auto) {
                        Attributes(t,t);
                        foreach (var f in t.Fields) Attributes(t,f);
                        foreach (var p in t.Properties) Attributes(t,p);
                    }
                    foreach (var m in t.Methods) {
                        if (auto) Attributes(t,m);
                        Calls(m);
                    }
                }
                Console.OutputEncoding = new UTF8Encoding(false);
                Console.Write(new JavaScriptSerializer().Serialize(new {assembly = module.Assembly.Name.Name, plugins, entries, unresolved}));
            }
            return 0;
        } catch (Exception e) { Console.Error.Write(e.GetType().Name); return 2; }
    }
}
