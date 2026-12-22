# 致谢

感谢以下开源项目对 HEFW 的启发和支持。

## 交互设计参考

- [QuickLook](https://github.com/QL-Win/QuickLook) 启发了在目录树中用空格键快速查看文件，以及根据文件类型切换预览方式的设计。
- [Visual Studio Code（VS Code）](https://github.com/microsoft/vscode) 启发了多文件标签、未保存标记和从问题列表跳转到源码的交互。

## 编辑器与解析器

- [Scintilla 5.5.5](https://www.scintilla.org/) 提供源码编辑器和 Qt 端口。[许可证](third_party/scintilla/License.txt)
- [Tree-sitter](https://github.com/tree-sitter/tree-sitter) 提供增量语法树。C 运行库取自 npm 包 tree-sitter 0.22.4。[MIT 许可证](third_party/tree-sitter/LICENSE)
- [tree-sitter-xml 0.7.0](https://github.com/tree-sitter-grammars/tree-sitter-xml) 提供 XML 语法和扫描器。[MIT 许可证](third_party/tree-sitter-xml/LICENSE)
- Tree-sitter 随附 Unicode/ICU 的部分头文件。[上游版本记录](third_party/tree-sitter/src/unicode/ICU_SHA) · [许可文本](third_party/tree-sitter/src/unicode/LICENSE)

## 应用框架与开发工具

感谢 [Qt](https://www.qt.io/)、[MSYS2](https://www.msys2.org/)、[GCC](https://gcc.gnu.org/)、[CMake](https://cmake.org/) 和 [Ninja](https://ninja-build.org/) 的开发者与维护者。


## 音视频

Windows x64 构建使用 MSYS2 UCRT64 的 Qt 6.12.1（界面、兼容模块与媒体插件）及 FFmpeg 9.1-3（音视频解码）。Qt 的开源许可按模块和所含第三方组件列出，FFmpeg 的 MSYS2 构建标记为 GPL-3.0-or-later。便携发布脚本会收集运行库的软件包记录和许可文本。对外发布前还需按最终构建核对授权及对应源码的提供方式。[Qt 许可说明](https://doc.qt.io/qt-6/licensing.html) · [MSYS2 Qt 基础包](https://packages.msys2.org/package/mingw-w64-ucrt-x86_64-qt6-base) · [MSYS2 FFmpeg 软件包](https://packages.msys2.org/package/mingw-w64-ucrt-x86_64-ffmpeg) · [FFmpeg 许可说明](https://ffmpeg.org/legal.html)

## Pathfinder 与插件扫描

感谢 [Hacknet Pathfinder](https://github.com/Arkhist/Hacknet-Pathfinder) 的插件注册与 XML 解析实现提供参考。PfReader 使用 [Mono.Cecil 0.11.4](https://github.com/jbevain/cecil/tree/0.11.4) 只读分析托管 DLL。二进制来自本机 Pathfinder 源码的 libs/Mono.Cecil.dll，许可证见 third_party/cecil/LICENSE.txt。

## 游戏测试设计参考

以下外部仓库为设计参考，源码未随 HEFW 分发。

- 感谢 AprilCrystal 的 HacknetPathfinderBridge 和其中的 Freezer 提供调试命令、暂停与步进接口的参考。所参考的提交未包含独立许可文件。[Bridge 工具契约](https://github.com/AprilCrystal/HacknetPathfinderBridge/blob/db52e9ad5b38805d595b277f837ab2d271aaec16/docs/tools.md) · [Freezer](https://github.com/AprilCrystal/HacknetPathfinderBridge/tree/db52e9ad5b38805d595b277f837ab2d271aaec16/AuxiliaryMods/Freezer)
- 感谢风珝的 HacknetHotReplace 提供资源热替换和回执设计的参考。[项目](https://github.com/fengxu-30338/HacknetHotReplace/tree/bc7464c04890482cf66a31d9f56bde39481cdef5) · [MIT 许可证](https://github.com/fengxu-30338/HacknetHotReplace/blob/bc7464c04890482cf66a31d9f56bde39481cdef5/LICENSE)
- 感谢 LDTchara 及 Hacknet-Connected 贡献者提供游戏事件日志和多视角设计的参考。上游对其有权许可的原创代码采用 PolyForm Noncommercial 1.0.0。[事件日志示例](https://github.com/LDTchara/Hacknet-Connected/tree/3b0119a909936aa9c501dcefb2dcdd619b16a11f/ServerClientEventsMod) · [上游许可证](https://github.com/LDTchara/Hacknet-Connected/blob/3b0119a909936aa9c501dcefb2dcdd619b16a11f/LICENSE)
