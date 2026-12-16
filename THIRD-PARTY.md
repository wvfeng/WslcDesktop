# 第三方软件

以下组件的许可原文已内嵌到 WslcDesktop.exe，可在「设置 → 第三方许可」中查看。

| 组件 | 用途 | 资源名 |
|---|---|---|
| Sunfleck 1.0.1 | C++ 静态 UI 框架、Fleck | SUNFLECK_MIT |
| nlohmann/json 3.12.0 | JSON 解析 | JSON_MIT |
| yaml-cpp 0.9.0 | Compose YAML 解析 | YAML_MIT |
| libarchive 3.8.7 | TAR 快照 | ARCHIVE_COPY |
| zlib 1.3.2 | libarchive 依赖 | ZLIB_COPY |

Microsoft Visual C++ 运行库静态链接到 Release 可执行文件，依照 [Visual Studio 再分发条款](https://learn.microsoft.com/cpp/windows/redistributing-visual-cpp-files) 使用。Windows、WSL、Windows Terminal 和系统字体由系统提供。

功能和交互参考 MPL 2.0 的 WslcDesktop 项目。此处使用独立编写的 C++ 和 Fleck 实现，发布包不包含原版二进制、源码或图标。
