# HEFW 交接给 Claude · 节点模拟与 HNPF 联调

先看本节。文末 M10 记录保留作历史参考，分支、任务顺序和验证状态以本节为准。

## 换机与分支

- `main` 固定到 `e0f424e`，含 MissionHub R2、scan 和虚拟文件正文。不要将实验版合并回去。
- `codex/node-simulator` 是继续开发的分支。`388b67b` 加入 daemon、计时 EXE、RAM 和线索发现。本次再加终端 Tab / Shift+Tab 及测试。
- `Transefer` 拼写按原请求保留，继承模拟分支并锁定两个 Git 子模块。请用 Git 递归克隆，GitHub 下载 ZIP 不含子模块内容。需要对应仓库读取权限。构建缓存、旧便携包、游戏安装和本地测试样本不随库分发。

```powershell
git clone --branch Transefer --recurse-submodules https://github.com/AprilCrystal/Hacknet-Extension-Flow-Worker.git HEFW-transfer
Set-Location HEFW-transfer
git submodule status
git worktree add -b codex/node-simulator ../HEFW-dev origin/codex/node-simulator
```

在 HEFW-dev 修改代码，保留 HEFW-transfer/references 用于查阅。本机已有两个独立克隆在 `build/references`，清理 build 前留意。构建安装步骤见下方历史手册。本机使用 UCRT64、Qt 6、Ninja，已有缓存时运行 `cmake --build build/portable --parallel 8` 和 `ctest --test-dir build/portable --output-on-failure`。可选环境变量 `HEFW_OVERLAPPING_SAMPLE` 和 `HEFW_TEST_VIDEO` 分别指向本地扩展目录和视频。

## 已实现与边界

`src/preview/VirtualSystem.cpp` 的 command、launch、completions 共用虚拟节点数据。`SystemPanel.cpp` 的 Prompt 在行尾接收 Tab，重复按可轮选，Shift+Tab 反向。支持命令、可见 ID/IP、PID、虚拟目录和含空格文件名、内置及 Mod 程序名。空输入保留焦点导航。`tests/WindowTest.cpp` 的 nodeSystem 覆盖代表场景。`SimulationHost` 管理本地重放，禁止把重放直接发给真游戏。

**仍待实现**　现在的 EXE 是 C++ 模拟，不能显示真实 Mod 的自定义 UI。真实游戏由下节的「在游戏中测试」启动，目前只到任务一级。调试命令、事件日志、单个动作的高亮和热替换尚未实现。

## 在游戏中测试（深度测试）

浅层检查用模拟，深层测试启动真实可见的 HNPF，由使用者自己操作。使用者已明确不要隐藏窗口、自动测试、结果对比和倍速。

| 文件 | 内容 |
|---|---|
| [Route.cpp](src/gametest/Route.cpp) | 在模拟的副本上搜索从开头到目标任务的路线，输出步骤列表 |
| [GameTestPlugin.cs](src/gametest/GameTestPlugin.cs) | 游戏内的插件。逐步执行路线，之后每 10 帧写一次状态。只能用 C# 5 语法 |
| [GameTest.cpp](src/gametest/GameTest.cpp) | 检查和查找游戏、用系统的 csc.exe 编译并安装插件、启动和关闭进程、读取状态 |
| [GameTestDialog.cpp](src/ui/GameTestDialog.cpp)、[GameTestPanel.cpp](src/ui/GameTestPanel.cpp) | 启动前的确认与游戏位置、底部的状态面板 |

- 插件在使用者的电脑上对照实际的游戏文件编译，因此不随库分发 DLL。源码或游戏文件变化时重新编译。只有环境变量 `HEFW_GAME_TEST` 指向计划文件时才工作。
- 计划和状态都是临时文件夹中的 JSON。步骤种类在 Route.h 与插件的 Perform 中一一对应，延迟轮数上限也要保持一致。
- 没有使用 Bridge 传状态，因为它在一个游戏进程内只接受 4096 次请求。Bridge 与 Freezer 留给之后的调试命令和暂停。
- 路线只决定步骤，不会把模拟的重放发给游戏。结束任务、接取和提交合约都调用游戏自己的方法。每一步先核对当前任务，不一致就停下。
- 任务的分支：原版在回信完成分支后，会清空后续任务自带的分支。Pathfinder 5.3.4 源码中的 KeepBranchesOnMailMissionCompletion 去掉了这一行为，较早的版本没有。`GameTest::clearsBranches` 按所选游戏的 PathfinderAPI.dll 判断，插件也在运行时自行判断。
- 计时：`DelayMission` 用真实时钟计时，延迟动作用游戏时间，而且游戏不限定帧率。跳转时插件把两者放在同一个时钟上推进，到达所选任务后恢复原速、从头计时。步骤中的 `ends` 表示当前任务会在推进途中自行完成（`activeCheck`），与 Simulation 的 `finish()` 对应。DHS 合约开启 `activeCheck` 时也由游戏直接结束，不经过频道提交。
- HNC：没有大厅和角色时，HNC 跳过带 `players` 的动作，并把组队合约的接取改为申请锁定。插件发现接取被拦下时按游戏原来的步骤接取，记为 `claimed`，在面板中提示。
- 验证状态：2026-12-23 已在 Windows 上完成构建、csc 编译、安装、启动游戏和读取状态，首次真机跳转在 HNC_Grayline 的计时任务处停下，原因即上面的计时问题。修正后的插件只在无画面环境（反编译的游戏源码，不含 Pathfinder 和 HNC 本体）中跑过，HNC 的行为是模拟的，**仍需真机复测**。Steam 查找和扩展自带插件时的确认页面也需要真机验收。
- 待办（使用者要求稍后再做）：HNC 单独适配。HNC 按 `players`、`group` 把动作和任务分给不同玩家，需要多视角，例如按角色切换推算、预览和测试。目前这些属性不参与推算。
- 后续可由 Bridge 发送调试命令。事件日志可参考 Hacknet-Connected 的 ServerClientEventsMod，相关项目及来源见致谢。[事件日志示例](https://github.com/LDTchara/Hacknet-Connected/tree/3b0119a909936aa9c501dcefb2dcdd619b16a11f/ServerClientEventsMod) · [致谢](ACKNOWLEDGEMENTS.md#游戏测试设计参考)

## 推荐实施顺序

以下为早期建议，第 1、2 条的嵌入画面和由 Bridge 读取状态已由上节的做法取代，其余供实现暂停、热替换和动作高亮时参考。

1. 保留本地模拟模式。先做可选 Qt 停靠面板，用户选择本机 HNPF 和测试扩展副本，QProcess 启动独立进程，按 PID 绑定实例。先用 Bridge Host 的 stdio JSON-RPC 和 `hnpb_ui capture` 显示单帧 PNG，验证 EXE 界面与交互。capture 会额外 Draw，不能当作无副作用的连续视频。需要原生嵌入时再测 HWND、DPI、焦点和退出恢复。只关闭本工具启动的进程。
2. 阅读 [Bridge 工具契约](https://github.com/AprilCrystal/HacknetPathfinderBridge/blob/db52e9ad5b38805d595b277f837ab2d271aaec16/docs/tools.md) 和 [Freezer](https://github.com/AprilCrystal/HacknetPathfinderBridge/tree/db52e9ad5b38805d595b277f837ab2d271aaec16/AuxiliaryMods/Freezer)。先 instances，再 state，首次只观察须显式 pause=false。按 sessionEpoch 控制 pause、advance、resume，分别记录 Update 和 Draw 预算。检查 structuredContent.ok。换存档、重连后清空旧 epoch、UI revision、选中位置及队列。
3. 首先验证暂停时的心跳和替换回执。Freezer 在 Game1.Update 的 Harmony Prefix 决定是否跳过原更新，[HotReplace 服务端](https://github.com/fengxu-30338/HacknetHotReplace/blob/bc7464c04890482cf66a31d9f56bde39481cdef5/Server/HotReplaceServer.cs) 用 Postfix 处理队列。仅凭源码无法保证两插件共存时的行为。用单实例测试本地 UDP、注册表端口与心跳，按 MsgGuid 匹配 XML 回执。多实例无法确认目标时禁用写入。按服务端 handlers 列出可替换资源，先备份副本、校验、暂停、发一次、读回确认，超时保持暂停并提示核查，避免重复副作用。别默认支持任意 DLL 热卸载。
4. 取 Bridge 状态核实是否提供当前任务源路径。缺字段时在插件补充任务切换、Action 触发和阶段事件，携带会话、递增序号、相对路径及元素标识。用 HEFW 源码索引映射到 UUID，在 `src/canvas/MapView.cpp` 画独立高亮层，保留用户选择。MissionHub 多分支同名时按路径及父调用消歧，不能确定则展示候选。重载、断线清除旧标记。
5. 验收覆盖原版、PF、自定义带 UI 的 EXE、暂停下单步、失败恢复、切换存档与同名任务。无游戏环境时用模拟桥接响应测试过期回执及断线，仍需真机验收。

---

# HEFW 开发交接手册 · M10

项目全名为 Hacknet Extension Flow Worker。面向 Hacknet 扩展作者，在 Windows x64 上用流程图、调用表、源码和预览编辑原版及 Pathfinder 扩展。本文面向换机继续开发的维护者和接手的 Codex 会话。

**交接状态**　主分支为 [main](https://github.com/AprilCrystal/Hacknet-Extension-Flow-Worker/tree/main)。此前 Git 基线为 `14bb48d`，止于 M8。本次交接把 M8.1、M8.2、M8.3、M9、M10 的本地成果一起纳入版本控制。M10 是可构建、可打包的开发基线，完整产品验收仍在进行。建议先做 [M10 审查清单](M10-TODO.md) 的 R1，再做跨文件事务和视图身份。M11 及以后是建议排期。

| 现在要做什么 | 阅读入口 |
|---|---|
| 在新电脑跑起来 | 第 1～3 节，按顺序执行 |
| 验证真实项目、排查 DLL 或打包问题 | 第 4～6 节 |
| 迁移自己的扩展和编辑信息 | 第 7 节 |
| 接手代码、理解数据流与历史 | 第 8～10 节 |
| 决定下一批工作、验收交付 | 第 11～13 节及 [M10-TODO.md](M10-TODO.md) |

## 1. 取回完整代码

在 Windows 上建议使用 Git for Windows、PowerShell 7 和 MSYS2 UCRT64。建议把仓库放在较短的可写路径下。以下命令假设当前目录是准备存放项目的父目录。

~~~powershell
git clone --branch main https://github.com/AprilCrystal/Hacknet-Extension-Flow-Worker.git
Set-Location Hacknet-Extension-Flow-Worker
git status -sb
git log -1 --oneline
git remote -v
git ls-files definitions | Measure-Object
Test-Path .\third_party\cecil\Mono.Cecil.dll
Test-Path .\src\publishing\Publisher.cpp
Test-Path .\M10-TODO.md
~~~

交接提交应有 28 份 JSON 定义，之后增加到 44 份，三个路径检查均应为 True。若只看到 M8，检查分支、远端地址和提交。新克隆通常将远端命名为 `origin`，旧机的远端名为 `remote`。使用当前克隆实际名称。已有本地修改时先检查差异，避免用覆盖式操作同步。干净的旧克隆可用 `git pull --ff-only`。

**仓库已包含** C++ 源码、测试、C# 扫描器与夹具源码、Scintilla、Tree-sitter、XML 语法、Mono.Cecil.dll、原版和 PF 定义、部署与打包脚本、说明文档、`.agents/skills/frontend-design/`。第三方源文件直接入库，不需要额外初始化子模块。

**需在新机准备** MSYS2 编译环境、Windows .NET Framework 4.x 工具、可选的游戏及本地测试扩展。Git 忽略 build、CMakeUserPresets、缓存、测试截图和旧版 ZIP。真实扩展、个人配置、游戏源码、插件样本和自动保存内容不作为 HEFW 仓库的一部分。不能从仓库恢复另一台电脑中未另行同步的个人 Extension。

## 2. 工具链与依赖

### 推荐安装路径

在 **MSYS2 UCRT64 终端** 中执行。旧机器上的绝对路径仅用于说明环境，不需要创建同名磁盘和用户目录。先更新包数据库与系统，若提示重开终端，重开后再完成更新。

~~~bash
pacman -Syu
~~~

~~~bash
pacman -S --needed \
  mingw-w64-ucrt-x86_64-gcc \
  mingw-w64-ucrt-x86_64-binutils \
  mingw-w64-ucrt-x86_64-cmake \
  mingw-w64-ucrt-x86_64-ninja \
  mingw-w64-ucrt-x86_64-qt6-base \
  mingw-w64-ucrt-x86_64-qt6-5compat \
  mingw-w64-ucrt-x86_64-qt6-multimedia \
  mingw-w64-ucrt-x86_64-qt6-multimedia-ffmpeg \
  mingw-w64-ucrt-x86_64-qt6-multimedia-wmf \
  mingw-w64-ucrt-x86_64-ffmpeg
~~~

包名依据交接时旧机的 MSYS2 本地安装记录和包文件。MSYS2 是滚动发行，若插件拆包方式变更，用 `pacman -Ss qt6-multimedia` 核对，并检查下列文件。尽量在同一次更新中安装全套 Qt 模块。项目直接链接 MinGW 导入库，避免把 MSVC Qt、MINGW64、UCRT64 或不同 Qt 版本混到一起。

| 组件 | 旧机验证环境 | 代码依赖 |
|---|---|---|
| GCC / C++ | 16.2.0，C++20 | C 和 C++ 均需支持，Tree-sitter 编译 C 源文件 |
| CMake / Ninja | 4.5.2 / 1.13.2，CMake 最低 3.25 | [预设](CMakePresets.json) 使用 Ninja |
| Qt | 6.12.1 | Widgets、Concurrent、Test、Core5Compat、Multimedia、MultimediaWidgets、平台及媒体插件 |
| FFmpeg | 9.1-3 | Qt FFmpeg 媒体后端及其动态库 |
| .NET Framework | Framework64/v4.0.30319 下的 csc.exe | 编译 PfReader.exe、PfFixture.dll，依赖 System.Web.Extensions 和 Mono.Cecil |
| 仓库内第三方 | Scintilla 5.5.5、Tree-sitter 0.22.4、tree-sitter-xml 0.7.0、Mono.Cecil 0.11.4 | 详情见 [第三方说明](ACKNOWLEDGEMENTS.md) |

旧机只安装了一部分 Qt 模块到工具链，另外将 qt6-5compat、qt6-multimedia、qt6-multimedia-ffmpeg 和 qt6-multimedia-wmf 四个包解到旧仓库 `build/packages/ucrt64`。**这个目录不会随 Git 迁移**。新电脑推荐完整安装到 UCRT64。若使用单独解包的兼容层，`COMPAT_ROOT` 和 `MEDIA_ROOT` 指向包含 bin、include、lib、share 的前缀目录。FFmpeg 自身及其他运行库仍应能在 Qt Core 的 bin 下找到。修改工具链后请用新的构建目录重新配置，避免沿用旧缓存。

### PowerShell 环境自检

以下均在**仓库根目录**的 PowerShell 7 终端执行。每次开启新终端都需设置前两行。改成自己的安装位置。

~~~powershell
$env:UCRT64_ROOT = 'C:\msys64\ucrt64'
$env:Path = "$env:UCRT64_ROOT\bin;$env:Path"
Get-Command cmake,ninja,gcc,g++,objdump | Select-Object Name,Source
cmake --version
g++ --version
$required = @(
  'bin\Qt6Core.dll', 'bin\Qt6Widgets.dll', 'bin\Qt6Test.dll',
  'bin\Qt6Core5Compat.dll', 'bin\Qt6Multimedia.dll', 'bin\Qt6MultimediaWidgets.dll',
  'include\qt6\QtCore5Compat\QTextCodec', 'include\qt6\QtMultimedia\QMediaPlayer',
  'share\qt6\plugins\platforms\qwindows.dll',
  'share\qt6\plugins\platforms\qoffscreen.dll',
  'share\qt6\plugins\multimedia\ffmpegmediaplugin.dll',
  'share\qt6\plugins\multimedia\windowsmediaplugin.dll',
  'share\qt6\plugins\imageformats\qjpeg.dll',
  'share\qt6\plugins\imageformats\qgif.dll',
  'share\qt6\plugins\imageformats\qico.dll'
)
foreach ($file in $required) {
    if (!(Test-Path (Join-Path $env:UCRT64_ROOT $file))) { Write-Warning "缺少 $file" }
}
Test-Path "$env:SystemRoot\Microsoft.NET\Framework64\v4.0.30319\csc.exe"
Get-ChildItem "$env:UCRT64_ROOT\bin\avcodec-*.dll"
~~~

通过标准为相关命令都来自预期的 UCRT64、默认安装方案没有缺失警告、csc 检查为 True、avcodec 可见。Windows 构建会强制查找指定位置的 csc，即使只编辑原版也要编译 PF 读取器。单独安装现代 dotnet SDK 不保证满足这个路径。

## 3. 构建与首次启动

日常调试可以使用预设的 Debug 目录。

~~~powershell
cmake --preset ucrt64
cmake --build --preset ucrt64 -j 6
ctest --preset ucrt64
.\build\ucrt64\HEFW.exe
~~~

交接验收推荐走 Release 路线。以下示例在同一终端使用 `$build`，后文测试和打包也使用这个变量。

~~~powershell
$build = 'build/portable'
cmake --preset ucrt64 -B $build -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
if ($LASTEXITCODE) { throw 'CMake 配置失败' }
cmake --build $build -j 6
if ($LASTEXITCODE) { throw '编译或部署失败' }
ctest --test-dir $build --output-on-failure
if ($LASTEXITCODE) { throw '测试失败，检查 Testing/Temporary/LastTest.log' }
& ".\$build\HEFW.exe" --smoke-test | Out-Null
if ($LASTEXITCODE) { throw 'HEFW 启动自检失败' }
~~~

- 内存不足时将 `-j 6` 改为 `-j 2`。首次编译会构建第三方库，增量构建快得多。
- 原机的 `build/M82` 是沿用至 M10 的 Release 构建目录，名称与当前里程碑无关。在新机上使用 `build/portable` 即可，不复制旧 CMakeCache.txt。
- 使用外置依赖前缀时可在配置命令末尾加 `"-DMEDIA_ROOT=$extra" "-DCOMPAT_ROOT=$extra"`，其中 `$extra` 是本地绝对路径。不要把本机路径提交到 CMakePresets.json。
- 正常启动可执行 `& ".\$build\HEFW.exe"`。也可以将项目文件或多个文件路径作为参数。双击 EXE 应能独立启动。`--smoke-test` 仅验证应用初始化、窗口创建及退出。
- 第一次手工验收推荐创建临时空目录，在应用里新建原版项目。确认项目树、Extension Start、起始任务、源码标签和属性面板正常。再用另一个空目录创建 PF 项目，检查 Plugins/Configs。首次验证尽量使用样例副本。


## 4. 测试、样例和证据

[tests/WindowTest.cpp](tests/WindowTest.cpp) 是 Qt Test 测试集合，CTest 负责启动两个测试目标。`WindowTest` 通过 offscreen 插件跑 GUI 和业务测试。`StandaloneStartup` 清除开发工具链 PATH，要求应用通过 Windows 平台插件启动。前者依赖测试工具链中的 Qt6Test 和 qoffscreen，后者能发现缺失 DLL 和插件的情况。

### 可选的真实样例

先用默认环境完成基础测试。具备下列资源后，再按实际位置设置环境变量。原机样例位于 Steam 安装目录下的 `Hacknet/Extensions`。样例及其版权资源不随仓库分发。

| 环境变量 | 预期内容及不设置时的行为 |
|---|---|
| HEFW_TEST_VIDEO | 本地有可播放时长的 MP4。未设置时 videoPreview 会跳过。也曾用 OGG/Vorbis 复验播放和进度 |
| HEFW_PF_SAMPLE | 带真实插件的 Keep trying 目录。pathfinderCatalog 在内置夹具后附加目录扫描。未设置则只跑夹具 |
| HEFW_RELEASE_VANILLA | IntroExtension 根目录。releaseSamples 会核对其特定任务和动作文件，不能随便换成其他扩展 |
| HEFW_RELEASE_PF | Keep trying 根目录。验证临时副本、注册量、复扫和 DLL 缓存。不设置时跳过该分支 |
| HEFW_SCREENSHOT | 变量存在即启用部分截图和详细输出。即使值为 0 也可能生效。测试结束后可关闭当前终端 |

~~~powershell
$extensions = 'D:\Steam\steamapps\common\Hacknet\Extensions'
$env:HEFW_RELEASE_VANILLA = Join-Path $extensions 'IntroExtension'
$env:HEFW_RELEASE_PF = Join-Path $extensions 'Keep trying'
$env:HEFW_PF_SAMPLE = $env:HEFW_RELEASE_PF
$env:HEFW_TEST_VIDEO = 'D:\Media\sample.mp4'
ctest --test-dir $build --output-on-failure
~~~

只设置存在的路径。用临时目录测试发布副本时应留出额外空间。默认测试目标对 WindowTest 设置 55 秒超时，慢机可直接分组运行测试，区分超时和断言失败。手动调用测试程序时显式指定插件目录，在构建目录下执行以便收集截图。

~~~powershell
$env:QT_QPA_PLATFORM_PLUGIN_PATH = "$env:UCRT64_ROOT\share\qt6\plugins\platforms"
Push-Location $build
try {
    & .\WindowTest.exe -platform offscreen -functions
    & .\WindowTest.exe -platform offscreen pathfinderRules pathfinderCatalog publishPathfinder -o pf-check.txt,txt
    if ($LASTEXITCODE) { throw '请检查 pf-check.txt' }
    Get-Content pf-check.txt -Tail 12
} finally {
    Pop-Location
}
~~~

| 改动 | 建议优先跑的测试函数 |
|---|---|
| XML 修改、注释、跨文件历史 | editTransactions、xmlIncremental、diagnosticsAndHistory、textAndBinary |
| 对象身份、外部变更及恢复 | projectIdentity、externalEditing |
| 流程图、连线、布局、缩放 | flowLayout、canvasInteraction、phaseWorkspace |
| PF、Mod 和补全 | pathfinderRules、pathfinderCatalog、xmlAssistance、publishPathfinder |
| 原版、预览、媒体 | vanillaIndex、vanillaCompatibility、contentEditing、previewSimulation、videoPreview |
| 引用分析和流程缓存 | incrementalAnalysis、vanillaIndex、flowLayout、largeMap |
| 流程图编辑、组内时间轴 | flowCreate、groupStage、newEntry |
| 管理器、新建项目向导 | managers、projectSetup |
| 游戏预览、节点地图 | gamePreview、netMap、previewSimulation |
| 删除资源、终端 | deleteResources、terminalScreen、terminalPanel |
| 项目、标签、窗口 | projectRoundTrip、nonDestructiveImport、fileTabs、tabCommands、workspaceSizing、controls、layoutRoundTrip |
| 发布 | publishExtension、publishDialog、publishPathfinder、releaseSamples |

### 交接时的基线

- 旧机 M10 便携版验证记录为 30 项通过、0 失败、0 跳过，计数包括 Qt Test 初始化及清理。在已解压的验证副本里额外放入测试程序、夹具和测试运行库，这些测试组件不供用户分发。
- 本次交接从 Git 索引导出独立工作目录，重新完成 Release 配置、编译和 CTest。使用原机 UCRT64 以及显式指定的外部 Qt 扩展包，启用真实样例及 MP4。WindowTest 30.02 秒，StandaloneStartup 0.72 秒，合计约 30.75 秒。没有在第二台实体电脑上实测全新安装。
- M10 便携版样例记录：IntroExtension 副本 74 个文件，0 错误、12 警告。Keep trying 副本 587 个文件，1 错误、18 警告，9 个插件 DLL、207 条静态注册，含 99 个 Action、22 个 Condition。复扫约 95 毫秒，首次约 1725 毫秒。此数据只描述当时样本与机器，不作为固定性能要求。
- Keep trying 的 `Actions/disconnectBL.xml` 第 3 行开标签 OnDisconnect 与第 7 行闭标签 Ondisconnect 大小写不同。保留作者原文。测试可在临时目录确认带错误发布，故测试通过与样例有错误可以同时成立。另有四处被装饰动作缺少 DelayHost 的提示。
- 尚未做原版与 PF 在游戏里的实机任务推进、实际第三方插件执行和读档回归。静态插件注册量不能用于保证游戏加载结果。详见 [待验收列表](M10-TODO.md)。

## 5. 制作 Windows x64 便携版

区分两种操作。开发人员运行 [PackagePortable.ps1](scripts/PackagePortable.ps1) 分发 HEFW 程序。扩展作者在 HEFW 内点「文件 → 发布扩展…」导出游戏内容。后者不会打包编辑器或上传 Steam。

在 PowerShell 7 的仓库根目录执行。保持 UCRT64_ROOT 和 PATH 有效。脚本默认输出 HEFW-M10-Windows-x64.zip。已有同名文件时使用新名字，避免覆盖旧版。建议使用新建的 Release 构建目录，减少旧 DLL 残留。

~~~powershell
$build = 'build/portable'
$name = 'HEFW-M10-Windows-x64'
if (Test-Path "$name.zip") { $name = 'HEFW-M10-' + (Get-Date -Format yyyyMMdd-HHmmss) + '-Windows-x64' }
& .\scripts\PackagePortable.ps1 -Build $build -Name $name
Get-FileHash "$name.zip" -Algorithm SHA256
~~~

1. 构建后 [DeployUcrt.cmake](cmake/DeployUcrt.cmake) 用 objdump 收集导入依赖，复制平台、图片及音视频插件。修改部署逻辑后需要重新链接 HEFW。
2. PowerShell 脚本收集 HEFW.exe、PfReader.exe、Mono.Cecil.dll、运行 DLL、插件、definitions、说明及许可证，写入 portable.flag 和 qt.conf。脚本还读取 MSYS2 的 `var/lib/pacman/local` 和 `share/licenses`，不要只拷一个 bin 目录。
3. 确认 ZIP 顶层只有一个同名目录，解压到含中文和空格的可写目录，在新 PowerShell 窗口中从该目录执行下列检查。退出该终端即可恢复原环境。

~~~powershell
$env:Path = "$env:SystemRoot\System32"
$env:QT_PLUGIN_PATH = ''
$env:QT_QPA_PLATFORM_PLUGIN_PATH = ''
$env:QT_QPA_PLATFORM = 'windows'
& .\HEFW.exe --smoke-test | Out-Null
if ($LASTEXITCODE) { throw "启动失败 $LASTEXITCODE" }
Test-Path .\data
Get-ChildItem .\definitions -Filter *.json -Recurse | Measure-Object
~~~

4. 正常启动检查导入、切换原版与 PF、Ctrl+Space、分屏、OGG、MP4、关闭再开。核对新 EXE 标题版本。确认包中无样例扩展、个人 data、恢复文件、Qt6Test.dll、WindowTest.exe 和 PfFixture.dll。检查 [第三方声明](ACKNOWLEDGEMENTS.md) 和运行库许可材料。
5. 原机历史 M10 ZIP 为 89,515,335 字节，SHA256 为 `E458ECA023A7552734A210ACF752987B780770A6650370061ECF4945BBEA7F18`。仅用于辨认该份旧包。构建路径、依赖、README 和时间戳均会影响新 ZIP 的哈希。

## 6. 已遇到的问题与排查顺序

| 症状 | 优先检查 |
|---|---|
| CMake 找不到 Qt 或编译器 | UCRT64_ROOT 指向 ucrt64 本身，PATH 最前面为它的 bin。检查 CMakeCache 中 Qt6_DIR、MEDIA_ROOT、COMPAT_ROOT 和实际编译器。换路径后用新目录 |
| 缺 libgcc_s_seh-1、libstdc++-6、Qt6Core、Qt6Gui | 只移动 EXE、部署未执行或依赖不完整。检查构建最后的部署步骤、objdump 和原工具链 bin，重新打包完整目录 |
| 找到 windows 却无法初始化 Qt 平台插件 | 检查 platforms/qwindows.dll 的依赖、Qt 版本、位数和外部 QT_PLUGIN_PATH。临时设 QT_DEBUG_PLUGINS=1 排查。WindowTest 另需 qoffscreen |
| OGG 无法播放 | 检查 multimedia/ffmpegmediaplugin.dll、avcodec、avformat、avutil 等依赖来自同一套 UCRT64，确认 QT_MEDIA_BACKEND 没被外部设为别的值 |
| 无补全或 PF 条目缺失 | 检查程序旁 definitions 和项目目标、Plugins 路径、PfReader.exe、Mono.Cecil.dll、.NET Framework。查看「结构 → PF 插件」和诊断，按 F5。若删除过定义文件，注意 CMake 的目录复制不会清除旧副本 |
| 保存提示外部变化 | 查看「文件 → 外部更改与恢复」。先比较再选择版本。共享布局和身份 JSON 被外部修改时，保留现有副本，核对后重新打开项目 |
| CMake 链接 EXE 时拒绝访问 | 检查同一目录中的 HEFW 或 WindowTest 是否正在运行，保存工作后正常关闭，或换独立构建目录 |
| Git 或 PowerShell 显示中文乱码 | 文档与源码用 UTF-8，优先 PowerShell 7。部分原机 Qt Test 日志采用系统代码页，可按实际编码读取 |


## 7. 换机时怎样迁移自己正在编辑的扩展

HEFW 仓库和游戏扩展项目是两套独立数据。若只继续开发编辑器，新克隆和工具链即可。若还要继续编辑原来的扩展，请另行迁移整个扩展源目录，包含隐藏的 .hefw 目录。先在旧机处理冲突、保存全部并关闭应用，再复制。保留旧副本，直到新机验收完成。

| 文件或目录 | 作用与迁移原则 |
|---|---|
| ExtensionInfo.xml 和所有游戏资源 | 作者源文件，保留目录名、大小写、编码与相对路径。包含未被任务链引用的配置、图片、脚本、音视频和网页 |
| 根目录的项目名.hefw | version 为 1，target 为 vanilla 或 pathfinder。已有项目使用「打开项目」，无需重新导入。缺失或未知目标时当前会拒绝打开 |
| .hefw/identities.json | 文档和对象的 UUID、摘要及匹配信息。随扩展项目共享，避免手工批量改 ID |
| .hefw/layout.json | Phase、Group、游离轴与汇合点。与 identities 同步迁移。仅复制游戏 XML 无法恢复完整布局 |
| .hefw/definitions/ | 可选项目级 XML 或 JSON 定义，覆盖已有定义。随项目源码迁移，但不会进入游戏发布副本 |
| .hefw/recovery/ | 本地自动保存草稿，包含未加密源文件。先处理必要恢复，不提交 Git、不对外发布 |
| Plugins/ 与 Plugins/Configs/ | PF 项目的 DLL 和资源，保留实际依赖。另行确认游戏侧 Pathfinder 环境、插件版本和分发权限 |
| 编辑器个人状态 | 便携程序旁 data/workspace.ini，普通构建使用 Qt 用户配置目录中的 HEFW/workspace.ini。可在新机重新生成。最近路径等可能指向旧电脑 |

在新机打开 .hefw 文件后，先检查目标环境、结构树、入口、任务数、断开的引用、阶段与游离轴。选择有多处引用的 Action 确认属性和源码对应。**「发布扩展」的输出已去掉编辑器元数据，不能当作完整项目备份。** 不要把测试扩展或私人 Mod 放到本仓库的待提交文件中。

## 8. 模块地图

| 模块 | 入口 | 责任与修改提示 |
|---|---|---|
| 应用和工作台 | [main.cpp](src/app/main.cpp)、[MainWindow.cpp](src/ui/MainWindow.cpp) | 初始化 Fusion、FFmpeg、便携配置、命令行文件、Dock、项目树、发布窗口。保留现有控件 objectName 和布局兼容 |
| 界面主题 | [Theme.h](src/ui/Theme.h)、[Theme.cpp](src/ui/Theme.cpp) | 全部颜色、字体、矢量图标、样式表和 Fusion 代理样式的唯一来源，画布与源码高亮也从此取色。新界面引用其中的名称，不写死色值，也不缓存颜色。`theme::apply` 在运行时更换颜色，控件专用样式用 `theme::style`，自绘内容监听 `notifier()->changed` |
| 界面语言 | [Language.cpp](src/ui/Language.cpp)、[Text.h](src/game/Text.h)、[en.json](resources/en.json) | 中文即原文。新增文字用 `tr`，没有 QObject 的模块引用 Text.h。同时在 en.json 补译文，否则 language 测试失败 |
| 项目和身份 | [Project.cpp](src/project/Project.cpp)、[Identity.cpp](src/project/Identity.cpp) | 新建、导入、切换目标、文档匹配、对象身份和身份文件并发保护 |
| 标签和事务 | [FileTabs.cpp](src/ui/FileTabs.cpp)、[Workspace.cpp](src/ui/Workspace.cpp) | 文件与独立时间轴、分屏、图形修改写入、项目级撤销、布局 JSON、资源移动（`moveResource`） |
| 搜索和重命名 | [SearchPanel.cpp](src/ui/SearchPanel.cpp)、[RenameDialog.cpp](src/ui/RenameDialog.cpp) | 后台搜索，未保存内容优先。替换经 `FileTabs::replaceText`，引用位置由 `EditService::mentions` 给出 |
| 文件监听 | [ProjectGuard.cpp](src/ui/ProjectGuard.cpp) | 合并文件系统事件、周期复检、外部修改、冲突比较、合并和草稿恢复 |
| 源码 | [ScintillaEditor.cpp](src/ui/ScintillaEditor.cpp)、[XmlDocument.cpp](src/xml/XmlDocument.cpp)、[XmlAssist.cpp](src/ui/XmlAssist.cpp) | UTF-8 字节与 UTF-16 位置换算、增量解析、高亮、折叠、波浪线、补全、F12、引用 |
| 游戏索引 | [GamePanel.cpp](src/ui/GamePanel.cpp)、[VanillaAdapter.cpp](src/game/VanillaAdapter.cpp)、[Content.cpp](src/game/Content.cpp) | 缓冲区覆盖磁盘快照、语义解析、模板、文件与对象引用、失效区回退 |
| PF 和 Mod | [Pathfinder.cpp](src/game/Pathfinder.cpp)、[PfReader.cs](src/game/PfReader.cs) | PF 特有语义、协议、DLL 元数据缓存、注册分类、独立读取器 |
| 定义库 | [Definitions.cpp](src/game/Definitions.cpp)、[原版](definitions/vanilla)、[PF](definitions/pathfinder) | 合并顺序为原版 → PF → 插件 → 项目。用于补全、说明、创建、引用及部分校验 |
| 编辑操作 | [EditService.cpp](src/editor/EditService.cpp)、[CallsPanel.cpp](src/ui/CallsPanel.cpp) | 属性、连接、插入、移动、剪贴板和前置注释。避免在 UI 中直接写作者 XML。新建条目由 [EntryDialog.cpp](src/ui/EntryDialog.cpp) 按定义生成，整体缩进由 [XmlFormat.cpp](src/xml/XmlFormat.cpp) 计算 |
| 流程图编辑 | [FlowEditor.cpp](src/ui/FlowEditor.cpp)、[GroupStage.cpp](src/canvas/GroupStage.cpp)、[CanvasEdit.h](src/canvas/CanvasEdit.h) | 画布发出 CanvasEdit，FlowEditor 执行新建、编辑、移动和删除，并补齐缺少的文件与延迟宿主。GroupStage 为组内时间轴 |
| 管理器 | [ManagerPage.cpp](src/ui/ManagerPage.cpp)、[FieldEdit.cpp](src/ui/FieldEdit.cpp) | 按定义库生成表单。修改在源码重新解析前排队 |
| 删除和新建项目 | [DeleteDialog.cpp](src/ui/DeleteDialog.cpp)、[ProjectDialog.cpp](src/ui/ProjectDialog.cpp) | 引用列表与三选一、ExtensionInfo.xml 向导 |
| 终端 | [TerminalPanel.cpp](src/ui/TerminalPanel.cpp)、[Screen.cpp](src/terminal/Screen.cpp)、[PtyWindows.cpp](src/terminal/PtyWindows.cpp) | 绘制与输入、屏幕状态、ConPTY。Unix 版本见 PtyUnix.cpp |
| 布局和绘制 | [FlowLayout.cpp](src/layout/FlowLayout.cpp)、[MapView.cpp](src/canvas/MapView.cpp)、[MapView.h](src/canvas/MapView.h) | 构造节点与边、分栏计时、组框、分支和汇合、实际路由、绘制与鼠标交互。部分输入处理在头文件 |
| 模拟与诊断 | [Simulation.cpp](src/preview/Simulation.cpp)、[Diagnostics.cpp](src/preview/Diagnostics.cpp)、[PreviewPanel.cpp](src/preview/PreviewPanel.cpp)、[FilePreview.cpp](src/ui/FilePreview.cpp) | 模拟队列和状态、检查规则、IRC/DHS、节点图、主题、媒体和插件预览 |
| 游戏预览 | [GamePage.cpp](src/preview/GamePage.cpp)、[SimulationHost.cpp](src/preview/SimulationHost.cpp)、[NetLayout.cpp](src/preview/NetLayout.cpp)、[NetMapView.cpp](src/preview/NetMapView.cpp) | 共享模拟状态与操作重放、节点位置计算、实时地图、IRC/DHS、邮件和任务页面 |
| 在游戏中测试 | [Route.cpp](src/gametest/Route.cpp)、[GameTest.cpp](src/gametest/GameTest.cpp)、[GameTestPlugin.cs](src/gametest/GameTestPlugin.cs) | 见文首「在游戏中测试」一节 |
| 扩展发布 | [Publisher.cpp](src/publishing/Publisher.cpp) | 过滤文件、暂存副本、复扫和确认后提交。UI 入口在 MainWindow::publishExtension |
| 验收 | [WindowTest.cpp](tests/WindowTest.cpp)、[PfFixture.cs](tests/PfFixture.cs) | Qt 测试和自建静态注册夹具。新增规则尽量用可分发的最小样例覆盖 |

## 9. 修改前要理解的数据流

### 从源文件到界面

1. 项目入口读取 target。FileTabs 维护编辑器缓冲区、布局和当前打开的视图。项目切换和文件变更触发 GamePanel 调度。
2. Scintilla 内部位置以 UTF-8 字节计算。XmlDocument 对编辑增量使用 Tree-sitter，再做严格 XML 检查。语法层和游戏语义层是两条路径。后者也要解析未打开文件。
3. GamePanel 的源变更按上次分析耗时合并，间隔为 120 至 350 毫秒。后台任务取得根目录、缓冲区、目标、上次快照、身份簿和布局。VanillaAdapter::scan 以磁盘为底，再覆盖内存文本。磁盘变化时可复用内容相同的解析结果。PF 根据 DLL 摘要复用成功的元数据。编辑单个文件时沿用其他文件的分析结果，条件见 [ARCHITECTURE.md](ARCHITECTURE.md) 的同步部分。
4. IdentityBook::reconcile 尝试恢复身份。语法损坏的局部可沿用上次有效图形并标记过期，图形编辑提交时再次检查文本与索引是否一致。版本不匹配的后台结果不应用。
5. FlowLayout 创建与 QWidget 无关的布局。MapView 负责场景和线条。主图、独立时间轴和分屏共享模型和布局，但各自有视口。MapView::rebuild 按 `fingerprint` 判断时间轴是否变化，未变化的只移动位置并更新行号等数据。影响外观的新字段须加入 `fingerprint`，否则画面不会刷新。低于 `kFar` 时由 Overview 图元代替细节。大图会自动折叠长段，单条展开受 48 层和约 1600 个节点的限制。

### 从画布修改到落盘

- 调用表或属性操作经 EditService 生成 Change。FileTabs::applyChange 先检查可编辑性、源版本和语法，再以最小范围替换缓冲区。跨文件操作将多个编辑器记入同一组。
- XML 原文是权威数据。不要把游戏存档序列化结果、模拟状态、布局 UUID 写回作者 XML。避免用整篇重排实现单个属性更新。混合正文、实体、CDATA、单双引号、BOM、CRLF、中文和表情都要覆盖。
- 约 1.8 秒后的自动保存只写恢复副本。Ctrl+S 写作者文件，涉及关联文件时可能触发全部保存。ScintillaEditor::saveGroup 在提交前二次比对并尝试回滚已提交的文件。它不能保证断电情况下多个文件原子提交。
- 布局动作通过 saveWorkspace 单独写入 JSON，身份数据在无未保存项目修改时发布。源码未保存时，因源码变化而更新的布局先留在内存，保存后再写盘。参与过跨文件操作的文件关闭后仍保留编辑器和历史，最多 64 个。
- View ID 由触发链上的对象 ID 和节点类型逐级派生，插入或交换其他引用时不变。旧布局的路径键和序号键（`legacyKey`、`priorId`）只用于读取，下次保存布局时升级。
- `layout.json` 的 `anchors` 记录每个锚点的触发链，节点移动后据此找回，不唯一时不猜测。`links` 保存手动指定的跨任务触发，`shifts` 保存节点的竖直偏移，`spots` 保存任务时间轴的偏移。
- 资源移动把磁盘改名、引用修改和保存合为一步撤销。索引重建前 `m_relocated` 为真，此时不能用旧流程校正布局。

### PF 和自定义 Mod 的边界

- PF 项目递归扫描 Plugins 内的 DLL，启动独立 PfReader，以 Mono.Cecil 读取元数据和部分方法指令。不要为了获得更多类型信息而在 HEFW 进程内加载、实例化或执行未知插件。
- 条目是静态候选。动态生成、跨程序集、同名冲突和自定义转换器可能需要手工定义。缺失静态信息不能直接推断游戏会失败。未确定效果在模拟中应显示未知。
- PFPorts 按文本或子元素解析。15 个协议来自本机参考源码。PF 的 6 种延迟装饰动作需要 Delay 和 DelayHost 同时存在，规则见 VanillaAdapter.cpp。Mod 继承 DelayablePathfinderAction 的识别也影响延迟。保留无效或无效应的原始属性。
- 新开局与模拟跳过 StartingActions 的区别见 Simulation::reset。当前模拟不载入真实存档。不能将模拟结果表述为游戏运行验证。
- 查游戏行为先读 [EXTENSION_PATHS.md](EXTENSION_PATHS.md) 中的文件、行号及路径边界。旧机另有 Hacknet Source Code 5.069/hacknet-main 和 Hacknet-Pathfinder-master/PathfinderAPI。需要深入核对时在本地另行提供对应版本。它们不是构建依赖。

## 10. 里程碑与界面约定

| 阶段 | 已落地的主要内容 |
|---|---|
| M0～M2 | Qt 工作台、项目配置、文件标签、Scintilla、语法诊断、媒体预览 |
| M3～M5 | 原版语义、入口、任务和动作图、调用表、属性、连接、双向定位 |
| M6～M8 | Phase、Group、游离轴、分支汇合、资源视图、预览、状态模拟、综合诊断和早期 PF 接入 |
| M8.1 | 开放定义库、补全、悬停文档、F12 和 Shift+F12 |
| M8.2 | 文档与对象身份、监听、恢复、外部冲突 |
| M8.3 | 同一文件的条件并排、箭头和通道、高亮、游离轴多选、缩放定位 |
| M9 | 独立扩展发布、静态检查、缓存复扫、真实扩展只读回归 |
| M10 | PF 解析差异、Mod 端口和正文、字段检查、初始可见节点、发布及模拟回归 |

界面是中文优先的高密度桌面 IDE。保持现有暗色工作区、橙色焦点、紧凑工具栏、可停靠面板和原生交互。不要未经讨论改成卡片式仪表盘。流程图标签固定在左，文件从右向左排列，过多时压缩并进入菜单。操作以 [README](README.md) 为准。修改 UI 前参考 [本仓库的界面技能](.agents/skills/frontend-design/SKILL.md) 和 [Qt Widgets 指南](.agents/skills/frontend-design/references/qt-widgets.md)，检查小窗口、缩放、焦点、长中文路径和分屏。QuickLook、VS Code 的交互参考已列入致谢。

## 11. 下一步开发顺序

M11、M12、M13 的重命名和移动、M14 的搜索替换，以及外观、英文界面和新建条目已于 2026-12-22 完成。删除资源、终端、流程图可视化编辑、管理器、游戏预览和增量分析已于 2026-12-23 完成。状态见 [M10 验收清单](M10-TODO.md)。其余顺序尚未立项。清单保留了设计条款、代码位置和验收缺口。行号以交接时为准，后续优先搜索函数名。

### M11 数据可靠性（已完成，保留验证场景）

**第一小段只处理 R1，统一编辑器与发布检查。** 先读 [FileTabs.cpp](src/ui/FileTabs.cpp) 的 `refreshErrors`、[Publisher.cpp](src/publishing/Publisher.cpp) 的 `inspect`、[Definitions.cpp](src/game/Definitions.cpp) 的定义索引和 [VanillaAdapter.cpp](src/game/VanillaAdapter.cpp) 的诊断产生位置。编辑器目前靠匹配“引用超出”“引用类型不符”“不是有效数字”等文字提升错误级别，发布端对这部分主要看 `doc.malformed`。发布副本还会过滤掉项目级定义。两条路径可能给同一份文件不同结论。

1. 在 [WindowTest.cpp](tests/WindowTest.cpp) 复用临时项目和发布测试，先固定未修复时的差异。所有样例写到临时目录。比较前先保存编辑缓冲区，保证两边读到相同字节。
2. 分别构造 XML 语法损坏、Delay 填非数字、引用越出项目、引用指向错误资源类型、缺少定义要求字段、未识别 Mod 条目、完全正常的原版样例。一次只改一个条件，以便确认触发的是目标诊断。
3. 在产生诊断的公共层记录稳定编号、严重级别、文件和位置，显示消息保留中文。让 UI 与发布检查共用级别判定。补测更改中文文案后级别不变，原来合理的警告不会全部变成阻断错误。
4. 加一份只在项目内声明的自定义 Mod 定义，验证原项目与发布检查都能识别字段约束。可将读取后的定义作为校验输入传入，资源引用仍按发布副本实际内容检查。断言产物中不含 `.hefw`、缓存和恢复文件，原项目内容未修改。
5. 对比两侧的编号、相对路径、级别和发布是否放行，临时目录前缀可归一化。正常原版、PF 和自定义 Mod 都要有成功样例。对尚未识别的 Mod 保留原始数据，区分无法判断与已确定无效。跑完第 4 节测试后再打包。

| 后续小段 | 建议验证场景 | 通过标准 |
|---|---|---|
| R2 跨文件历史 | 移动带注释、分组、游离轴和汇合关系的 Action，依次撤销、重做、关闭相关标签、保存、重开。模拟第二个文件写入失败 | XML、对象身份与布局一致。失败时可恢复，保留用户未保存内容，明确提示受影响文件 |
| R3 多实例身份 | A、B 引用同一文件，分别放置不同布局，再在前面插入第三条引用，交换 A、B 顺序，重启 | 原有视图维持自己的布局，不能唯一匹配时提供重绑选择，覆盖孤立汇合点 |
| R4 源码定位 | 折叠 Phase、打开分屏，从重复调用的目标源码跳回画布 | 展开目标段，优先当前调用链，其他出现位置可以选择 |
| R5 发布覆盖范围 | 放入超过 16 MiB 的文本、无法解码的文件、未知根标签和读取失败样例 | 清单能区分已校验、仅复制、读取失败，列出原因。未知资源不被静默改写 |

建议每段独立提交，先记录失败用例，再改实现。涉及磁盘格式时保存旧版样例，验证旧项目升级、取消和失败恢复，避免仅用新建项目证明兼容。

### 后续可按功能分批

| 批次建议 | 工作主题 | 建议交付证据 |
|---|---|---|
| M12 | 画布注释、跨 Phase 延迟、跳转、拖动与连线 | 多分支和汇合的前后截图、保存重开对照、撤销测试 |
| M13 | 项目文件操作和引用重构 | 重命名、移动、冲突、取消及回滚样例，核对相对引用和大小写 |
| M14 | 搜索、替换和引用导航 | 未保存标签与磁盘文件混合测试，替换预览、撤销、编码及行尾验证 |
| M15 | 界面细节、编辑交互和可访问性 | 小窗口、高 DPI、中文长路径、键盘操作、多标签溢出及分屏录像或截图 |
| M16 | Pathfinder 和自定义 Mod 兼容性 | 按插件版本记录识别项、动态注册未解析项、定义覆盖与降级行为，保留可分发的最小夹具 |
| M17 | 性能和大项目 | 固定数据集及机器信息，比较冷启动、扫描、编辑后刷新、平移缩放和内存峰值 |
| M18 | 游戏内验收 | 记录游戏、PF、Mod 版本和实际加载路径，发布到独立副本后试玩起始任务、分支、汇合和资源播放 |

每次从清单选择范围，先确认当前版本是否已经覆盖。建议项、待决策项和必须满足的设计条款分别跟踪。游戏内运行结果需要单列，Qt 测试不能证明游戏引擎行为。

## 12. 提交与验收清单

**本次换机前的验证记录**

- 在原电脑将待提交的 Git 索引导出到独立目录 `build/handoff-check`，单独配置 Release，完成 99 步构建。之后仅更新交接相关文档。工具链与额外 Qt 组件仍来自原电脑，未在第二台电脑安装验证。
- 启用 `HEFW_PF_SAMPLE`、`HEFW_RELEASE_VANILLA`、`HEFW_RELEASE_PF` 和 `HEFW_TEST_VIDEO`，使用 IntroExtension、Keep trying 及 MP4 样例。CTest 两个测试目标全部通过，总耗时 30.75 秒。原机日志在 `build/handoff-config.txt`、`build/handoff-build.txt` 和 `build/handoff-test.txt`，不会随 Git 迁移。
- 独立构建生成便携 ZIP，解压到带中文和空格的路径，在 PATH 不含开发工具链的环境中启动，确认 28 份 JSON 定义齐全、进程退出码为 0。这项验证覆盖部署与启动，未完成全部媒体格式及游戏内流程的人工验收。

**后续提交前**

~~~powershell
git status -sb
git remote -v
git branch -vv
git diff --stat
git diff --check
~~~

原电脑远端名为 `remote`，新克隆通常为 `origin`。先核对 URL 和当前分支。新任务建议从已同步的 main 切一个独立分支，例如 `git switch -c codex/m11-diagnostics`。已有修改先辨认归属，避免覆盖其他工作。按实际文件路径暂存后再检查。

~~~powershell
git diff --cached --stat
git diff --cached --check
git diff --cached --name-status
git status -sb
~~~

- [ ] 源码、测试、CMake 依赖、定义文件和必要脚本均已跟踪。新增文件在独立检出后可用。
- [ ] 逐项检查暂存内容，不带入账号凭据、个人扩展、真实 Mod DLL、游戏资源、`.hefw/recovery`、开发环境或生成目录。仓库已有第三方依赖及许可证按原有方式保留。
- [ ] 记录运行了哪些用例、哪些因环境缺失跳过。附配置类型、测试结果、真实样例范围。UI 改动附关键操作前后对照。
- [ ] 涉及发布或依赖时重新打包并解压验证，不要仅从构建目录启动。记录产物名、大小和 SHA-256。
- [ ] 更新 README、对应设计状态及待办。推送后比较 `git rev-parse HEAD` 与 `git ls-remote origin refs/heads/main` 的哈希，远端名与分支按实际替换。

## 13. 可复制给下一次 Codex 的启动说明

> 当前项目是 Hacknet Extension Flow Worker，Windows x64、Qt 6 Widgets、C++，M10 交接基线。先读 HANDOFF.md、M10-TODO.md 和 README.md，再按任务核对 DESIGN.md、ARCHITECTURE.md、EXTENSION_PATHS.md。检查当前 Git 状态、最新提交、工具链和本地可用测试样例，避免重复实现或覆盖已有改动。不要把原机的绝对路径写进代码。
>
> 若没有更新的任务，先按交接手册第 11 节做 M11 第一段 R1，统一编辑诊断与发布检查，并让项目级自定义定义参与发布校验。先添加能复现差异的测试，再改公共诊断及两侧消费逻辑。兼顾原版、Pathfinder 和自定义 Mod。保留未知条目及作者数据，发布包不得混入编辑器私有目录。只在临时副本测试写入。
>
> 分段工作，每段完成后用中文说明改了什么、如何验证、还有哪些限制。先跑目标用例，再跑完整 CTest。没有真实样例就注明跳过范围。未经明确要求不要改动个人项目、上传产物或推送远端。
