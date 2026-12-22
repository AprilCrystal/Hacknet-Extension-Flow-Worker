# 致谢

感谢以下开源项目对 HEFW 的启发和支持。

## 交互设计参考

- [QuickLook](https://github.com/QL-Win/QuickLook) 启发了在目录树中用空格键快速查看文件，以及根据文件类型切换预览方式的设计。
- [Visual Studio Code（VS Code）](https://github.com/microsoft/vscode) 启发了多文件标签、未保存标记和从问题列表跳转到源码的交互。

## 编辑器与解析器

- [Scintilla 5.5.5](https://www.scintilla.org/) 提供源码编辑器和 Qt 端口。[许可证](third_party/scintilla/License.txt)
- [Tree-sitter](https://github.com/tree-sitter/tree-sitter) 提供增量语法树。C 运行库取自 npm 包 tree-sitter 0.22.4。[MIT 许可证](third_party/tree-sitter/LICENSE)
- [tree-sitter-xml 0.7.0](https://github.com/tree-sitter-grammars/tree-sitter-xml) 提供 XML 语法和扫描器。[MIT 许可证](third_party/tree-sitter-xml/LICENSE)

## 应用框架与开发工具

感谢 [Qt](https://www.qt.io/)、[MSYS2](https://www.msys2.org/)、[GCC](https://gcc.gnu.org/)、[CMake](https://cmake.org/) 和 [Ninja](https://ninja-build.org/) 的开发者与维护者。


## 音视频

感谢 [FFmpeg](https://ffmpeg.org/) 和 [Qt Multimedia](https://www.qt.io/) 项目。Windows x64 便携测试版使用 MSYS2 的 FFmpeg 9.1-3（GPL-3.0-or-later 构建）和 Qt 6.12.1 的 FFmpeg 媒体插件。随包提供动态库，组件来源与已收集的许可文本见 licenses 目录。对外发布前还需按最终构建核对授权及对应源码的提供方式。

## Pathfinder 与插件扫描

感谢 [Hacknet Pathfinder](https://github.com/Arkhist/Hacknet-Pathfinder) 的插件注册与 XML 解析实现提供参考。PfReader 使用 [Mono.Cecil 0.11.4](https://github.com/jbevain/cecil/tree/0.11.4) 只读分析托管 DLL。二进制来自本机 Pathfinder 源码的 libs/Mono.Cecil.dll，许可证见 third_party/cecil/LICENSE.txt。
