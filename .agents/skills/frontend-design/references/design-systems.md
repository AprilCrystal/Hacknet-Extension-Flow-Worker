# 六套官方布局与间距规范

下列数值和 API 属于各自的设计体系。把设计原则应用到其他工具包时，沿用目标项目的单位、令牌和组件。

## Apple Human Interface Guidelines

- 按阅读方向把重要信息放在靠上、靠前的位置。用对齐和缩进显示层级，用留白或分隔表达分组，把次要功能放到披露控件或菜单中。
- 同时考虑窗口宽度、高度和文字大小。空间变小或字体变大时，让并排内容重新排列、标签换行、容器增高。适配后保留相同功能。原生 Apple 界面遵循平台的安全区、系统边距和布局指南。
- 适合核对主次层级、可读性和尺寸变化。Windows 上把安全区原则应用于各工作区域的可用空间与系统装饰边界。

[Apple HIG · Layout](https://developer.apple.com/design/human-interface-guidelines/layout)

## Google Material Design 3

| 模式 | 选择依据 | 空间缩小时 |
| --- | --- | --- |
| Feed | 浏览大量同类条目，例如卡片集合 | 减少列数，维持条目的阅读顺序 |
| List-detail | 详情对应列表中当前选中项 | 单独显示列表或详情，提供回到列表的路径，保持选中项 |
| Supporting pane | 次区承载主内容需要的工具、说明或辅助信息 | 将次区移到其他位置或放入可开启的面板，保持主区可操作 |

官方示例覆盖 compact、medium、expanded 三类布局。切换依据是应用窗口可用空间。Android 的分档和 dp 值用于相应实现。Qt 和 Web 按自身窗格的内容尺寸确定切换点。

[Material 3 · Canonical layout examples](https://m3.material.io/foundations/layout/canonical-examples/overview) · [Android Developers · Canonical layouts](https://developer.android.com/develop/adaptive-apps/guides/canonical-layouts)

## Microsoft Fluent 2

- 全局间距以 4 为基准，常用值有 4、8、12、16、20、24、32。2、6、10 是官方尺度中的补充值，可用于校正含内边距的 Fluent 图标的对齐。度量基于元素边界，具体单位随平台变化。
- 区分组件内部、重复模式与整页布局的间距。对图标加文字的列表，优先检查文字对齐线和图标的视觉中心。
- 定义列、列间距和外边距，按内容选择固定、弹性或混合栅格。可用宽高改变时，按需缩放、重排或调整局部信息的可见性。

[Fluent 2 · Layout](https://fluent2.microsoft.design/layout)

## IBM Carbon

- 当前官方间距尺度从 `$spacing-01` 到 `$spacing-13`，对应 2、4、8、12、16、24、32、40、48、64、80、96、160 px（按 16 px 根字号换算）。
- 小尺度处理组件内部细节，大尺度处理布局和密度。等距排列可由 Carbon Stack 统一管理。按断点选用不同 token，token 自身的值保持固定。
- 对数据密集的表格、日志或检查器，用近距离表达对应关系，为各组标题和关键区域保留足够空间。

[IBM Carbon · Spacing](https://carbondesignsystem.com/building-blocks/foundations/spacing/overview)

## Atlassian Design System

- 基准 `space.100` 对应 8 px。官方使用范围按用途分为 0–8 px 的紧凑控件、12–24 px 的较大控件与组间距、32–80 px 的布局留白。代表值包括 `space.050`（4 px）、`space.200`（16 px）和 `space.400`（32 px）。
- 采用 Atlassian 组件时在代码中使用对应的 space token。相同含义的重复列表采用同一种节奏。用间距和尺度为重要内容增加区分度。有意调整光学对齐时优先用同一尺度中的值。

[Atlassian Design · Spacing](https://atlassian.design/foundations/spacing/)

## Ant Design

- 基础栅格单位为 8，典型内容区采用 24 列。12、8、6 栏可分别形成二等分、三等分、四等分。给每个区域说明起止列或跨度，并明确 gutter 和可伸缩区域。
- 左右布局可让导航在一个宽度范围内保持稳定，工作区伸缩。上下布局可设定最小外边距，让中央内容宽度随窗口变化。官方示例中列宽可以在一个范围内伸缩，gutter 在该范围内固定。
- Ant Design React 项目用 `Row`、`Col` 的 `gutter`、`span` 和响应式列配置。在 Qt 中可借鉴对齐和比例，通过原生布局、伸缩因子或可拖动分隔条表达。

[Ant Design · Layout](https://ant.design/docs/spec/layout/) · [Ant Design · Grid](https://ant.design/components/grid/)
