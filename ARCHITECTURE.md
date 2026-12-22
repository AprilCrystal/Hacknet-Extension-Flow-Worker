# HEFW 的 Qt 技术选型与代码架构

产品行为见 [设计记录](DESIGN.md)，游戏资源加载规则见 [扩展目录与资源路径](EXTENSION_PATHS.md)。

## 已确认的技术方向

| 事项 | 决策 |
|---|---|
| 平台 | 第一阶段仅支持 Windows x64，沿用本机 MSYS2 UCRT64 |
| 外观 | 自定义现代 IDE，允许加载 Hacknet Theme 作为编辑器外观主题 |
| 源码编辑 | 原生集成 Scintilla，验证 Qt 嵌入、中文输入和项目级撤销 |
| 流程图 | 默认在同一画布向右展开时间轴，允许独立标签页。Ctrl + 滚轮以鼠标指针为缩放中心 |
| 授权 | 项目源码采用 [MIT 许可证](LICENSE)，暂不商业化。发布前核对第三方组件及资源的授权和随附声明 |
| 语言 | 中文优先，可切换英文。界面文案统一通过 Qt 翻译机制管理，译文在 `resources/en.json`，以中文原文为键 |

## 暂定实现方案

下列内容作为首轮实现基线。具体库版本、接口、类名和目录可以随原型验证调整。

### 构建与依赖

- C++20、Qt 6 Widgets、CMake、Ninja。采用模块化单体架构，主要模块各自建立 CMake Target，第一阶段优先静态库。
- 本机工具链位于 `E:\Desktop\qt\.tools\msys64\ucrt64`。本轮选型时检测到 Qt 6.12.1、GCC 16.2.0、CMake 4.5.2、Ninja 1.13.2。通过环境变量或本地 CMake 预设指定安装路径，共享配置不绑定开发者目录。
- 基础模块使用 Qt Core、Gui、Widgets、Concurrent、Xml、Test。实现音频预览和矢量图标时再补齐 Multimedia、Svg。
- 以 CMakePresets.json 管理构建预设，Qt Test 配合 CTest 运行单元、集成和回归测试。样例数据使用可公开分发的最小测试文件。

### 模块边界

| 目录 | 职责 |
|---|---|
| `src/app/` | 程序入口、服务组装、生命周期、语言与外观初始化 |
| `src/core/` | 标识、基础类型、诊断和日志 |
| `src/project/` | 项目配置、元数据、个人工作区、文件监听和保存 |
| `src/xml/` | 原文缓冲区、语法树、源码位置、局部修改和格式化 |
| `src/game/` | 游戏语义模型、定义库、引用索引、校验、版本适配器 |
| `src/editor/` | EditorService、编辑命令、跨文件事务、同步、选择与剪贴板 |
| `src/layout/` | 全局流程图与时间轴布局、碰撞避让、连线路由 |
| `src/canvas/` | 场景、视图、图形项、绘制、命中检测和手势 |
| `src/ui/` | 主窗口、面板、对话框、控件、视图模型、源码编辑器适配 |
| `src/preview/` | 游戏模拟、实时节点地图、IRC、DHS、邮件与任务页面，BGM 和主题预览 |
| `src/gametest/` | 在真实游戏中测试：路线推算、游戏内插件的源码、安装与启动、状态读取 |
| `src/terminal/` | 伪终端（Windows ConPTY、Unix pty）和终端屏幕状态 |
| `src/publishing/` | 发布校验、过滤和独立输出目录 |

根目录保留 `definitions/vanilla/` 与 `definitions/pathfinder/`，以及 `resources/`、`translations/`、`tests/`、`third_party/`、`cmake/`、`scripts/` 和 `docs/`。按功能落地逐步创建。

依赖单向组织。应用入口装配服务，界面通过编辑服务提交操作，核心模型不引用 QWidget 或 QGraphicsItem。布局模块读取对象和几何数据，输出位置与连线路径。游戏对象、布局记录和图形项以 Object ID、View ID 关联，可使用 QString、QUuid、QHash 等 Qt Core 类型。

### 主窗口与画布

- QMainWindow 组织 QToolBar、QStatusBar、QDockWidget、QTabWidget 和 QSplitter。目录树及搜索用 QTreeView，错误列表用 QTableView。可停靠面板支持浮动、隐藏和调整尺寸，布局写入个人工作区。
- 使用 QGraphicsView、QGraphicsScene 和 QPainter。全局场景承载纵向流程及就地展开的横向内容。独立标签页可按需建立只展示对应段落的场景，共享同一份段落布局与源数据，分别维护视口。不同场景各自创建图形项，关闭标签页不删除底层对象。
- 图形项涵盖 Extension Start、Phase、Mission、Timeline、Group、调用表、操作条目、连线、注释、延迟标记和跳转按钮。三类时间轴共用 TimelineItem，以布局策略区分。常态自绘，按需显示按钮、临时编辑控件和预览，避免给每个条目常驻 QWidget。
- 按缩放层级显示细节。最远显示 Phase、Mission 与主连接，拉近后逐步加入 Group、文件名、调用表、参数和注释。拖动时滚动或缩放需重新计算场景坐标，保持抓取点和选区稳定。

### 源码、游戏适配与同步

- 用 ICodeEditor 封装 Scintilla 的文本读写、区间替换、定位和诊断显示。文档层统一转换 UTF-8 字节、QString 的 UTF-16 位置与行列。验证中文、表情、CRLF、输入法组合输入及分屏双向定位。
- 原始文本作为游戏内容的权威数据源。优先验证 Tree-sitter XML 的增量解析、CST、错误恢复及位置映射，使用 QXmlStreamReader 辅助严格语法检查。用注释、实体、CDATA、错误 XML 和原版特殊写法测试原样保存与最小修改。编辑器配置与元数据暂用 QJsonDocument。
- IGameAdapter 提供目标版本、语义解析、校验和定义库接口。先实现 VanillaAdapter，按 Mission、Computer、Action 等拆分解析器。PathfinderAdapter 复用原版索引，按 PF 模式补充协议、初始节点、语言和插件字段规则。PfReader 独立进程静态读取元数据。版本判断集中在适配器选择和版本规则中。
- 画布、属性面板和源码编辑统一经过 EditorService。以 QUndoStack、QUndoCommand 实现项目级历史，协调 Scintilla 内部历史，避免一次输入被重复撤销。跨文件剪切、资源重命名等操作按事务撤销。
- 主线程负责交互、图形项变更和呈现。文件扫描、解析、索引、诊断、布局计算和发布复制使用后台任务。传入不可变快照及修订号，仅应用仍匹配当前版本的结果。
- 引用分析按文件拆分，结果存入各自的 GameResource。`VanillaAdapter::scan` 收到上次结果时只分析内容变化的文件，前提是文件集合、类型、语法状态以及计算机和阵营 ID 均未变化，否则全部重新分析。单文件分析只能读取其他文件的这些信息，新增规则若依赖更多内容，须同步修改 `alike`。FlowCache 按任务保存时间轴，并记录展开时读取过的文件。
- 模拟状态由 SimulationHost 持有，侧栏「模拟」和 GamePage 共用。用户操作以函数形式记录，源码变化后从头重放。NetLayout 负责节点位置，不依赖界面。
- ManagerPage 和 FlowEditor 不直接写文件，修改经 EditService 生成 Change 后由 FileTabs 应用。源码重新解析前到达的修改先排队。GroupStage 绘制组内时间轴，通过 CanvasEdit 提交操作。

### 代码规范

命名空间使用 `hefw`，类名用 PascalCase，函数用 camelCase，成员用 `m_camelCase`，常量用 `kPascalCase`。文件名与主要类名一致。采用 UTF-8、4 空格缩进、英文标识符和中文注释，使用 clang-format 与 clang-tidy。普通对象使用 RAII 和智能指针，QObject 优先使用父子所有权，避免重复管理生命周期。

### 开发阶段

| 阶段 | 交付目标 |
|---|---|
| M0 | 工程骨架、工具链、基础外观、主窗口和面板停靠 |
| M1 | 原版项目新建、导入、目录树与项目配置 |
| M2 | XML 文档模型、Scintilla、增量解析验证与基础诊断 |
| M3 | ExtensionInfo、Mission、ConditionalActions 语义解析 |
| M4 | Extension Start、纵向流程图和基础横向时间轴 |
| M5 | 调用表、连接、属性编辑与源码双向同步 |
| M6 | Phase、Group、游离时间轴与分支汇合 |
| M7 | Computer、Daemon、Faction、HackScript 等原版内容支持 |
| M8 | 资源预览、状态模拟和综合诊断 |
| M8.1 | XML 智能补全、开放定义库、悬停帮助和引用跳转，接入 PF 与 Mod 元数据 |
| M8.2 | 文档、对象与视图 UUID，外部文件监听、自动保存、恢复和冲突合并 |
| M8.3 | 流程图条件分栏、连线路由与画布交互优化 |
| M9 | 发布、性能优化与原版兼容性回归测试 |
| M10 | Pathfinder 入口、任务、动作延迟、PFPorts、Mod 元数据与模拟、发布回归 |
