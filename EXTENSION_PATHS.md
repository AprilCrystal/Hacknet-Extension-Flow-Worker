# HN / Pathfinder 扩展目录与资源路径

> **按项目模式使用本文。** 第一阶段实现 Hacknet 原版。原版以 HN 5.069 源码为准，PF 专属补丁、目录扫描和解析行为只供后续实现参考。仅列出 PF 解析器的字段需回查 HN 原生读取逻辑后再纳入原版校验。第 7 节的 Keep trying 用于对照资源引用，不能据此判定原版兼容性。

本文供编辑器实现导入、引用查找、文件重命名、校验和发布时使用。依据本机 Hacknet 5.069 和 Pathfinder 源码静态核对，样例为 `Keep trying`。未运行游戏或加载样例 DLL。第三方插件自定义的文件协议需另查对应插件。

## 1. 先判断资源如何被发现

用 **R** 表示包含 `ExtensionInfo.xml` 的扩展根目录，用 **C** 表示游戏安装目录下的 `Content/`。下文 `R/值` 表示把字段值相对扩展根目录解析。XML 用 `元素@属性` 表示属性，只有元素名时读取元素文本。源码位置按文末的本地源码根目录给出。

例如 `Nodes/ATK/Server.xml` 引用 `Docs/Tips` 时，实际位置为 `R/Docs/Tips`。同样，`Themes/Blue.xml` 中的 `Themes/bg.png` 从 R 起算。移动引用方文件时，一般无需改写这些值。

| 路径 | 触发条件和范围 | 依据 |
|---|---|---|
| `R/ExtensionInfo.xml` | HN 菜单枚举 `Extensions/` 下的直接子目录，检查入口文件。PF 读取同名文件。多包一层目录会影响发现。 | HN ExtensionsMenuScreen:104,144，ExtensionInfo:285，PF ExtensionInfoLoader:137 |
| `R/Logo.png`、`R/Logo.jpg` | 可选，先 PNG 后 JPG。与 Workshop 预览图分开处理。 | HN ExtensionInfo:219，PF ExtensionInfoLoader:146 |
| `R/Intro.txt`、`R/intro.txt` | 开场文字模块先找前者，再找后者。 | HN IntroTextModule:59–68 |
| `R/Nodes/` | 新开局和恢复扩展时有目录存在检查。递归枚举，按字符串后缀 `.xml` 筛选，按 Computer 加载。潜在冲突包括备份 XML 或放错位置的 Action。 | HN ExtensionLoader:18–22,231–237，Utils:1371 |
| `R/People/` | 可选，只取第一层 `*.xml` 人物数据，嵌套文件不参与该枚举。 | HN People:112–126 |
| `R/Missions/` | 原版全任务测试递归扫描；同一套测试还扫描 Nodes。两处测试路径直接进入目录枚举，缺目录可能导致测试报错。实际任务入口按路径解析。 | HN ExtensionTests:54–70,95,123，Utils:1371 |
| `R/Themes/` | PF 启用 PreloadAllThemes 且目录存在时递归预加载 `*.xml`。其他位置的主题仍可经显式路径调用。 | PF BaseGameFixes/Performance/ThemeCaching:39–50,68–96 |
| `R/Plugins/` | PF 递归检查 `*.dll`，发现插件后切换插件和配置目录。插件可带非 DLL 资源。 | BepInEx.Hacknet/HacknetChainloader:124–132，PF GUI/ArbitraryCodeWarning:77 |
| `R/Plugins/Configs/` | 扩展插件的默认配置路径。插件还可使用游戏侧 `BepInEx/config/<扩展安全名>/<GUID>.cfg` 作为个人配置。 | BepInEx.Hacknet/HacknetPlugin:21–28 |

`Actions/`、`Factions/`、`HackScripts/`、`Music/`、`Images/`、`Docs/` 等可以作为模板约定。在已核对的调用中，对应资源由具体路径、命令或目录参数指定。不能只凭这些目录名推断文件类型或删除未识别文件。

## 2. Extension Start 与任务入口

编辑器用 Extension Start 表达初始化关系。启动、读档、教程、开场序列的执行时机不同。不要把入口的两条连线解释为同步执行。

| ExtensionInfo 字段 | 读取规则 | 依据 |
|---|---|---|
| `StartingMission` | `R/值`。精确值 `NONE` 表示无起始任务。原版验证代码仍可能校验文件，PF 为此修补了验证与测试。教程、开场会影响起始邮件时机。 | HN ExtensionInfo:110,256，ExtensionLoader:127,170–174，PF FixExtensionTests、FixTutorialStartup |
| `StartingActions` | `R/值` 条件动作文件，支持 `NONE`。PF 移除原位置调用，在 OS.LoadContent 后的新扩展会话加载，读档不重复执行。 | PF ExtensionInfoLoader:87–88，StartingActionsAfterNodes:12–32 |
| `Faction` | 可重复，每项 `R/值` 指向阵营 XML。阵营内部触发器还可引用其他文件。 | HN ExtensionLoader:83–95，PF ReplacementsCommon:65–87 |
| `ActionsToRunOnSequencerStart` | Sequencer 启动时交给条件动作加载器。不能当作 StartingActions 或自动套用其 NONE 规则。 | HN ExtensionSequencerExe:284，PF ExtensionInfoLoader:97 |
| `StartingTheme` | 先考虑内置主题名，再考虑 `R/值` 文件。PF 对内置主题名使用忽略大小写的枚举解析，并保留路径大小写。 | HN ExtensionLoader:98–120，PF ExtensionInfoLoader:93、LoadBuiltinThemes:46 |
| `IntroStartupSong` | 缺少 `.ogg` 后缀时补齐。开局加载依次找 `R/值`、`C/Music/值`、`C/DLC/Music/值`。原版 VerifyExtensionInfo 中的检查只显式覆盖前两处。 | HN ExtensionLoader:133–164，ExtensionInfo:263–280 |
| `WorkshopPreviewImagePath` | `R/值`，原版上传逻辑只对存在且小于 1,000,000 字节的文件调用 SetItemPreview。 | HN SteamWorkshopPublishScreen:108–121 |

### Mission 与 Faction 的间接引用

- `mission/nextMission` 通过 `R/值` 转入下一任务，`NONE` 终止后继加载。PF 对空内容也使用 NONE。见 HN ActiveMission:245–252、PF MissionLoader:108–112。
- `mission/branchMissions/branch` 每项按 `R/值` 读取。扩展模式不会自动补 `Missions/`。见 HN ComputerLoader:1758、PF MissionLoader:113–126。
- `missionStart`、`missionEnd` 内可出现第 4 节的命令字符串。阵营 TriggerActions 复用 Action 解析器。导入时应遍历这些入口。见 PF MissionLoader:91–107、ReplacementsCommon:87。
- 加载条件动作文件时，PF 把 ConditionalActions 中各组加入当前动作集合。若当前没有更新动作集合，还会立即调用 Update(0)。加载文件和满足条件是两个事件。见 PF ActionsLoader:16–33。

## 3. Computer、Daemon 与关联资源

以下标签均位于 Computer 下。表内 PF 行号默认指 `Replacements/ContentLoader.cs`，其余按类名标注。

| 元素或属性 | 资源解析与注意事项 | 依据 |
|---|---|---|
| `missionHubServer@missionFolderPath` | `R/目录`，补尾部斜杠，只读这一层的 `*.xml`，每个按 Mission 加载。空路径有误扫根目录的风险。 | PF 408–422，HN MissionHubServer:130–145 |
| `variableMissionListingServer@articleFolderPath` | `R/目录`，只读第一层 `*.xml`。文章按 Mission 解析。PF 将加载推迟到计算机加载后的回调。 | PF 392–398、MissionListingServerLoadTime:43–49，HN MissionListingServer:145,336–340 |
| `variableMissionListingServer@iconPath` | `R/图片`，读取失败时 HN 使用内置 Academic_Logo。 | HN MissionListingServer:133–143 |
| `messageBoard/thread` | 每个 thread 的文本指定 `R/帖子文件`。 | PF 478–494，HN ComputerLoader:734–738 |
| `addWebServer@url` | 本地网页 `R/值`，读入节点虚拟 web/index.html。渲染缓存位置见第 6 节。保留 HTML 引用的 CSS、脚本、图片等依赖。 | PF 503–512，HN WebServerDaemon:57–73,120–131 |
| `addOnlineWebServer@url` | 交给在线服务器的 setURL，按网址处理，不作为本地文件检查。 | PF 514–526 |
| `MarkovTextDaemon@SourceFilesContentFolder` | `R/语料目录`，只取第一层，扩展名转小写后筛选 `.txt` 和 `.cs`，按文本读取。发布不能笼统排除所有 .cs。 | PF 628–635，HN MarkovTextDaemon:44–50、CorpusGenerator:15–28 |
| `LogoCustomConnectDisplayDaemon@logo`、`@title` | 分别处理。小写 `.png`、`.jpg` 从 R 读图片，其他值作为内置 Content 资源键。 | PF 681–690，HN LogoCustomConnectDisplayDaemon:38–58 |
| `LogoDaemon@LogoImagePath` | PNG/JPG 从 R 读。其他值先检查 `R/值.xnb`，再按内置资源键加载。 | PF 692–700，HN LogoDaemon:53、Utils:1563–1580 |
| `DLCCredits`、`CreditsDaemon` 的 `ConditionalActionSetToRunOnButtonPressPath` | 片尾按钮触发的条件动作文件，路径相对 R。 | PF 706–735，HN DLCCreditsDaemon:236 |
| `customthemefile@themePath` | 指定主题 XML，路径写入虚拟主题文件，应用主题时解析。此标签的 `path` 是虚拟机内目录。 | PF 206–214，HN ThemeManager:604–621 |
| `Memory/Images/*`、`memoryDumpFile/Images/*` | 子项文本是图像引用。取证工具对小写 PNG/JPG 从 R 读，其余走内置资源键。 | PF 189–193,746、ReplacementsCommon:54–58，HN MemoryForensicsExe:151–167 |
| `DHSDaemon`、`IRCDaemon` | PF 内置解析器从子元素读取用户、消息等。DHS 合同可以经 Action 加入，不会按这两个标签名自动扫描同名文件夹。DHS 另有 DLC 检查。 | PF 564–595,637–665，HN SAAddMissionToHubServer:27–38 |

## 4. Action 与命令参数

PF 的 `GetOrThrow` 在缺键或校验失败时抛异常。**GetOrWarn 会记录警告并返回空字符串**，原始路径可能在运行对象中消失。编辑器要保留原文和行号。依据为 PF DictionaryExtensions:14–55、StringExtensions:10–20。下表行号指 PF ActionsLoader。

| Action 字段 | PF 解析时 | 执行时的含义 |
|---|---|---|
| `LoadMission@MissionName` 152–156 | 文件存在性，失败抛异常 | HN SALoadMission:13 加载 `R/任务`。 |
| `AddMissionToHubServer@MissionFilepath` 173–183 | 文件存在性，失败警告并置空 | HN SAAddMissionToHubServer:25–41 按目标 Daemon 分派给 MissionHub、DHS 或 MissionListing，传入 `R/任务`。 |
| `RemoveMissionFromHubServer@MissionFilepath` 184–189 | 同上，即使是移除操作也检查文件 | HN SARemoveMissionFromHubServer:22–32 传给服务器移除方法。MissionHubServer:159 还会按前缀重读任务。 |
| `AddThreadToMissionBoard@ThreadFilepath` 190–195 | 文件存在性，失败警告并置空 | HN SAAddThreadToMissionBoard:24 读取 `R/帖子` 文本。 |
| `AddConditionalActions@Filepath` 204–207 | 文件存在性，失败警告并置空 | HN SAAddConditionalActions:18 转入条件动作加载器，PF 解析 `R/动作文件`。可能形成循环。 |
| `LaunchHackScript@Filepath` 239–247 | 文件存在性，失败抛异常 | HN SALaunchHackScript:70、HackerScriptExecuter:20–25 先查 R 再尝试 C。PF 的提前校验可能阻止进入回退分支。 |
| `SwitchToTheme@ThemePathOrName` 249–255 | 非空检查 | HN SASwitchToTheme:23–29 先尝试 OSTheme 枚举，再走自定义主题。该处 TryParse 没有显式忽略大小写。 |
| `StartScreenBleedEffect@CompleteAction` 257–264 | 可选字符串 | HN SAStartScreenBleedEffect:33、ActiveEffectsUpdater:78 在效果结束时加载条件动作文件。 |
| `RunFunction@FunctionName` 157–162 | 读取命令字符串 | HN SARunFunction:20 交给 MissionFunctions。需要继续拆解命令参数。 |

### 命令字符串中的路径

| 前缀 | 资源规则 | HN MissionFunctions |
|---|---|---|
| `loadConditionalActions:` | 冒号后的整个值是相对 R 的条件动作路径。 | 109–112 |
| `playCustomSong:` | 相对 R 的自定义曲目，移除小写 .ogg 后缀并转换加载前缀，渐变播放。 | 695–712 |
| `playCustomSongImmediatley:` | 同样取相对 R 的路径，立即播放。保留源码中的 Immediatley 拼写。 | 713–730 |

固定剧情函数也可能间接查找脚本。例如 HN MissionFunctions:129,600 和 TrackerCompleteSequence:27 分别向脚本执行器传入 `HackerScripts/ThemeHack.txt`、`DLC/ActionScripts/Hackers/SystemHack.txt`、`HackerScripts/TrackSequence.txt`。这些调用可回退到 C，不能因此要求每个扩展都创建上述目录。

### 容易误判的路径

- AddAsset、AppendToFile 的 TargetFolderpath，CopyAsset 的 SourceFilePath 和 DestFilePath，DeleteFile 的 FilePath，任务目标中的 file、path 和 destPath 通常描述游戏内电脑文件系统。仅改动磁盘资源引用时不要重写这些字段。见 PF ActionsLoader:164–172,213–238,274–283、MissionLoader:220–265。
- Computer 下 file、eosDevice/file 的 path，以及 DatabaseDaemon、UploadServerDaemon 的文件夹名也属于虚拟机。DelayHost、TargetComp、SourceComp 是计算机引用。见 PF ContentLoader:127–138,528–545,600–618,810–812，HN DatabaseDaemon:144、UploadServerDaemon:85。
- HN ComputerLoader:2030 的 `#EXTENSION_FOLDER_PATH#` 可在过滤字符串时展开为扩展的完整路径。应保留宏文本，避免将开发机器绝对路径写入共享文件。

## 5. 主题、路径转换与存档

1. HN Utils:1385 的 GetFileLoadPrefix 在扩展模式返回 R 加斜杠。PF StringExtensions:12–20 把反斜杠转为斜杠，字符串若已以扩展目录开头则直接返回，否则 Path.Combine。部分 HN 调用直接拼接字符串。推荐保存相对 R、使用正斜杠的路径，诊断重复前缀、盘符、越界和大小写不一致。
2. HN ThemeManager:87–104,281–296 对主题和背景图分别尝试 R 与 C。PF ThemeCaching 接管自定义主题切换时，CachedCustomTheme:44,61–98 用 ContentFilePath 分别加载主题和 `backgroundImagePath`。主题目录不会自动成为背景图基准目录，不能一律假设有 C 回退。
3. HN LocalizedFileLoader:14–25 将路径中的 `Content/` 尝试替换为 `Content/Locales/<语言>/`，目标不存在时返回原路径。普通扩展根目录下的 Locales 不会因此自动获得同等语义。
4. 原版 ComputerLoader:32 对文件名以 `ExampleComputer.xml` 结尾的文件有 DLC 标记处理。PF ContentLoader:856 起使用自己的解析器。不能把示例文件的特殊处理套用到所有节点。

### 扩展 XML 和游戏存档需要分开读写

| 扩展定义 | PF 存档写入与回读 | 依据 |
|---|---|---|
| `CreditsDaemon` 或 `DLCCredits` 的 `ConditionalActionSetToRunOnButtonPressPath` | `DLCCredits@Action`，按钮文本也由 ButtonText 变为 Button | ContentLoader:706–735，SaveWriter:449–462，SaveLoader:516–524 |
| `variableMissionListingServer` 的 iconPath、articleFolderPath | HasCustomColor 分支保存为 `MissionListingServer` 的 icon、articles | SaveWriter:316–328，SaveLoader:355–373 |
| `missionHubServer@missionFolderPath` | SaveWriter:361 创建 MissionHubServer 存档元素时未将此初始化属性按原样列出。不能靠存档重建全部作者配置。 | ContentLoader:408–422，SaveWriter:361 |
| 当前任务的源文件 | 非生成任务回读时检查 goals 文件并重新加载。移动源 XML 可能破坏旧存档。 | HN ActiveMission:87，PF SaveLoader:593–599 |

建议分层报告 XML 语法、HN/PF 字段解析、文件解析、实际触发、旧存档兼容性。保留未知标签、注释、原始属性名及无效值。导入失败时仍应允许打开源码修复。不要用存档序列化结果直接覆盖作者 XML。

## 6. 运行生成物与发布

| 位置 | 用途 | 依据 |
|---|---|---|
| `R/Web/Cache/HN_OS_WebCache.html` | 本地 WebServer 渲染时创建目录并写入页面。检查相对链接时考虑缓存位置。 | HN WebServerDaemon:120–131 |
| `R/error_report.txt`、`R/report.txt` | 扩展读取异常报告、扩展测试报告。 | HN ExtensionsMenuScreen:154–155,324–325 |
| `R/warnings.txt`、`R/xserver_error.txt` | 警告日志、自定义主题切换异常信息。 | HN Utils:1083、SASwitchToTheme:39 |
| `R/Changelog.txt` | 可选，原版 Workshop 上传时读取为更新说明。 | HN SteamWorkshopPublishScreen:131–138 |
| `R/ExtensionInfo.xml` | 原版 Workshop 发布流程涉及更新发布信息。上传内容目录指向整个 R。 | HN SteamWorkshopPublishScreen:94–99,124–129 |

**已确定**：发布排除 HEFW 自身的项目文件、元数据、布局、缓存和工作区数据。

**实现建议**：在独立目录生成发布副本，保留原相对路径和必要空目录。排除版本控制内部数据。对上述游戏日志和缓存单独预览排除清单。保留插件、未知配置、HTML 依赖和动态引用。若在副本上使用原版 Workshop 发布器，注意同步发布 ID。存档、个人插件配置不属于项目资源。

## 7. Keep trying 实例核对

检查目录为 `D:\STEAM\steamapps\common\Hacknet\Extensions\Keep trying`。只读枚举和 XML 解析，未执行插件。下列数字为本次本机快照。

| 项目 | 实测 |
|---|---|
| 起始入口 | StartingMission 为 `Missions/StartingMission.xml`，StartingActions 为 `Actions/StartHack.xml`，阵营为 `Factions/StartingFaction.xml`，Sequencer 引用 `Actions/Sequencer.xml`。 |
| 递归与单层 | Nodes 共 202 个 XML，根层为 0。People 第一层 2 个 XML。Themes 递归共 10 个 XML。 |
| 目录型 Daemon | `Docs/SlashBot`、`Docs/Tips` 各有 4 个直接子 XML，`Missions/HubMission` 有 3 个。 |
| 后续链 | 158 处 AddConditionalActions、47 处 LaunchHackScript、18 处 CompleteAction、10 处 AddMissionToHubServer、10 处 LoadMission。 |
| 命令型引用 | missionStart、missionEnd、RunFunction 共 55 处匹配。其中 loadConditionalActions 30 处，playCustomSong 11 处，playCustomSongImmediatley 14 处。 |
| 其他文件 | 入口及 Workshop 图共 5 处，nextMission 3 处，背景图 10 处，customthemefile 9 处，帖子 3 处，本地网页 2 处，文章服务器图标 2 处，片尾按钮 1 处。 |
| 内置回退 | `IntroStartupSong` 的 `Ryan10.ogg` 可在游戏 `Content/Music/` 找到，单独验证，不计入上面的扩展内文件。 |
| 插件与大小写 | 样例有小写 `plugins/`（9 个 DLL）、`web/`，还同时有 `Image/` 和 `Images/`。保留实际目录名，检查大小写敏感环境下与固定目录的差异。 |

**验证范围**：递归找到 436 个 XML，使用 .NET XmlDocument 并禁用外部解析器，435 个可读。对以上字段中显式带 xml、ogg、jpg、png、txt、html 后缀的文件引用进行抽取，命令去掉首个冒号前缀。333 处引用均在 Windows 下找到文件，按路径字符串忽略大小写去重得到 251 个值。未检查所有动态路径、插件私有字段、网页内部链接或运行可达性。文件存在不代表内容合法。

**样例异常**：`Actions/disconnectBL.xml` 第 3 行开标签为 `OnDisconnect`，第 7 行闭标签为 `Ondisconnect`，大小写不符。该文件未参与后续引用提取。未修改样例。

## 8. 源码索引与覆盖边界

- HN 根目录为 `E:\Desktop\Hacknet Source Code 5.069\hacknet-main`。默认在 `Hacknet/<类名>.cs`。ExtensionInfo、ExtensionLoader 位于 Hacknet.Extensions，菜单与 Workshop 位于 Hacknet.Screens，测试位于 Hacknet.Misc，ActiveEffectsUpdater 位于 Hacknet.Effects，CorpusGenerator 位于 Hacknet.DLC.MarkovTextGenerator。
- PF 仓库为 `E:\Desktop\Hacknet-Pathfinder-master`。加载与存档类位于 `PathfinderAPI/Replacements/`，工具类位于 `PathfinderAPI/Util/`，兼容补丁位于 `PathfinderAPI/BaseGameFixes/`，插件加载器位于仓库的 `BepInEx.Hacknet/`。
- 查找入口包括 FolderPath、GetFullFolderPath、GetFileLoadPrefix、ContentFilePath、ContentFileExists、目录枚举、直接文件读写及其调用方。顺着 XML 标签注册点检查条件动作、任务命令、Daemon 和存档字段。行号对应本地版本。
- PF ExtensionInfoLoader:158–169、ContentLoader:866–875 等允许插件注册自定义解析逻辑。插件动态构造的路径、其他版本补丁、引擎内部资源和样例专用配置没有统一的静态目录清单。导入时保留这些文件并标记来源，避免误报。
