# WSLC Desktop

WSLC Desktop 是 Windows 11 x64 上的容器管理工具。你可以在一个窗口里启停容器、查看日志和资源占用、部署 Compose 项目，也可以直接在电脑和容器之间传输文件。

[下载 Windows x64 版](https://github.com/wvfeng/WslcDesktop/releases) · [快速使用](#快速使用) · [Compose 项目](#compose-项目) · [容器文件](#容器文件)

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/screenshots/containers-dark.png">
  <img src="docs/screenshots/containers.png" alt="容器列表按 Compose 项目分组，下方显示选中容器的 CPU、内存趋势、网络流量和磁盘读写量">
</picture>

*截图使用示例数据。选中 `web` 容器后，点击「资源统计」即可查看 CPU 和内存趋势。*

## 快速使用

1. 安装包含 WSLC 的 WSL。通过 `wslc --version` 检查，本项目使用 3.0.5.0 验证。参阅 [微软 WSLC 文档](https://learn.microsoft.com/en-us/windows/wsl/wsl-container)。
2. 只需复制 `WslcDesktop.exe` 并双击运行。使用 ZIP 时先解压其中的 EXE。语言、界面和许可均已内嵌，不需要同目录 DLL 或单独安装 VC++ 运行库。通常使用与命令行相同的普通用户权限，提升权限可能进入另一个会话。
3. 在镜像页选择「拉取」，输入镜像引用。选中镜像后点击「从镜像新建」，也可以在容器页直接点「新建容器…」。启动命令示例为 `sleep 3600`，端口示例为 `8080:80/tcp`，多项映射、环境变量或挂载用英文分号分隔。「仅创建」保留停止状态，「创建并启动」会直接运行容器。命令预览遮蔽环境变量值和附加命令参数。
4. 单击资源行打开详情，Ctrl 单击多选，右键打开菜单，双击容器进入文件页。上下拖动列表和详情之间的圆角手柄可调整详情高度，拖动时按 Esc 取消。右上角的斜箭头可最大化或还原详情。F5 刷新当前列表或文件夹，Esc 收起详情或退出表单。在「概览」可查看完整端口、创建时间、ID 和原始 JSON。创建时间和 ID 列可从「更多」中打开。删除前请先停止所选容器。清理会影响整个当前会话，搜索条件不会缩小清理范围。
5. 应用日志和容器日志默认自动滚到底部。可分别关闭自动滚动以阅读旧记录，新日志仍会接收。再次开启会直接定位到末尾。容器日志可暂停、按行筛选，恢复时重新获取最近 500 行。终端使用 /bin/sh。资源统计显示 CPU 和内存最近 60 次采样的独立缩放趋势图，以及网络收发、磁盘读写和进程数。
6. 设置可查看第三方许可，切换中英文、系统/浅色/深色主题及自动刷新。设置保存在 `%LOCALAPPDATA%\WslcDesktop.Sunfleck\settings.json`。主窗口启动时直接恢复上次关闭时的位置和大小。首次启动或原显示器不可用时使用系统默认位置。
7. 左侧「应用日志」实时显示应用事件、WSLC 命令摘要、耗时和退出码。Compose 命令带项目名和操作名。可搜索、仅看错误、复制当前筛选结果或清空。最近 500 条记录只保存在内存，退出后清空。环境变量值、构建参数、容器启动脚本、文件内容和原始命令输出不写入运行日志。要查看服务输出，请使用项目或容器内的「日志」。
8. 部署前在项目页核对配置摘要。应用内弹窗显示项目名、服务数量和操作风险，按 Esc 可取消。操作失败时底部状态栏以红色提示，完整的项目错误信息可在项目页查看。

## Compose 项目

展开项目就能看到每个服务的运行状态。图中的 `web-stack` 有两个已启用的服务，Redis 已启动，`web` 尚未部署。`metrics` 所需的 `debug` Profile 未启用。下方的配置摘要列出了端口映射和服务依赖，方便部署前核对。

![Compose 项目页，展示 Redis 和 Nginx 的运行状态、镜像及配置摘要](docs/screenshots/projects.png)

1. 打开「项目 → 导入项目」，选择本地 `compose.yaml`、`compose.yml` 或 `docker-compose.yml`。可使用 [Redis 双服务示例](examples/redis/compose.yaml)。导入只读取配置，部署前先核对镜像、端口、挂载和构建目录。只使用可信项目。
2. 需要叠加配置时，点「更多 → 管理叠加配置…」按顺序添加 Compose 文件。再次打开同一菜单可继续添加或清空叠加配置列表。相对路径以第一个文件的目录为基准。项目列表和配置摘要会显示未启用 Profile 的服务。要将它们纳入部署，在 Profiles 填写逗号分隔的名称或 `*`，点击「校验配置」应用。留空仅启用未指定 Profile 的服务。修改配置后按 F5 重新载入。
3. 点击「部署」按依赖顺序创建并启动。重复部署会复用未变的容器。配置或本地镜像 ID 变化时会删除并重建相应容器，其可写层会丢失。需要持久化的数据请使用命名卷或目录挂载。部署失败或取消后可能保留部分资源，修复后可重新部署。
4. 点击项目行展开或折叠。项目页的按钮作用于选中项目，单个服务的终端、文件、详情等操作在「容器」页的项目分组中。项目日志汇总每个容器最近 120 行，默认自动滚到底部。关闭「自动滚到底部」可在继续接收日志时阅读旧记录，重新开启会跳到最新一行。点击「暂停」或「取消」可停止接收。日志可能包含应用输出的敏感内容。
5. 「停止」保留容器。「更多 → 拆除项目资源」经确认后删除该项目所有受管容器和自建网络，包括旧服务和未启用的服务，保留数据卷、镜像及外部资源。「更多 → 仅移出列表」只删除本机项目登记。项目路径和名称用于识别归属，移动文件或改名前建议先拆除。已有 Docker 数据需要另行迁移。

实现基于 yaml-cpp 和 WSLC CLI，无需 Docker Desktop。设置只记录文件路径、项目名和 Profiles。项目摘要仅列出环境变量名称。项目名优先读取同目录 `.env` 中的 `COMPOSE_PROJECT_NAME`，其次是顶层 `name` 和所在目录名。遇到重名且不属于当前项目的资源会中止，可使用 `external: true` 显式引用已有卷或网络。

兼容范围为单机常用配置，包括 image、本地 build（context、dockerfile、args、target）、command、entrypoint、ports、environment、env_file、volumes、networks 及 aliases、restart、healthcheck、depends_on、profiles 和基本变量替换。支持依赖条件 service_started、service_healthy、service_completed_successfully，后两者最多等待 120 秒。覆盖文件按映射递归合并，列表追加去重，命令及健康检查命令整体替换。每个服务一个实例，暂不支持 Swarm、deploy、多副本、secrets、configs、include、extends、完整覆盖合并语义和复杂嵌套变量。不会自动清理不再声明的服务。配置校验不检查所有运行时条件。

离线测试包含 `compose` 和项目页交互。使用本机已有的 `redis:8.8.0` 时可运行 `out/release/composeTests.exe --integration` 验证实际网络、卷、日志、服务发现和选择性重建。该命令创建独立临时项目并清理测试资源。

## 容器文件

双击容器打开「文件」页，再双击文本文件即可在右侧只读预览。下图中，左侧列出 `/etc/nginx` 下的文件和权限，右侧显示 `nginx.conf` 的内容。

![容器文件浏览器，展示目录、符号链接、上传下载工具栏和 Nginx 配置预览](docs/screenshots/files.png)

- 双击进入目录或预览文本。可直接输入 Linux 绝对路径并点「前往」，右侧路径菜单可跳转到祖先目录。支持拖放文件或目录到文件表格。拖放需要资源管理器和应用处于相同权限级别。
- 同一容器内切换详情页签会保留目录位置和前进、后退记录。返回「文件」时立即显示上次的列表，实时目录超过 2 秒会在后台更新。重复点击当前页签不会重新加载。按 F5 或文件工具栏的刷新按钮可立即重新读取。切换容器、运行状态变化或关闭详情时会清除缓存。
- 上传目标为当前目录，下载时选择本地目录。Ctrl 多选后批量传输。遇到冲突可覆盖、合并目录、跳过、重命名或取消。队列按项目展示进度和耗时，取消操作可能留下部分数据。传输时不要在外部同时修改目标路径。
- 已停止容器及缺少目录工具的镜像使用只读 TAR 快照。刷新会重新导出，挂载卷内容不包含在快照内。导出和下载需在临时目录预留足够空间。快照不会启动容器。符号链接只展示目标，归档中的链接、特殊文件及危险路径会阻止对应提取。
- 预览上限 2 MiB，最多展示前 256 KiB。支持 UTF-8 和带 BOM 的 UTF-16。搜索按行筛选。文件名含换行、特殊设备、Windows 不允许的名称及非 UTF-8 文件名不在支持范围。部分精简镜像没有终端或目录工具。
- 主窗口和日志可能显示敏感内容。复制 Inspect、命令输出或截图前请自行核对。

## 开发

应用使用 C++20、Sunfleck 1.2.3 安装式 SDK、Fleck 和内置 Fluent 2 主题，通过系统 `wslc.exe` 管理当前 Windows 用户的默认会话。

使用 VS Code 打开 `WslcDesktop.code-workspace`。按 `Ctrl+Shift+B` 构建 Debug 并生成 IntelliSense 编译数据库，按 `F5` 在构建后启动调试。任务菜单还提供 Release 构建、Debug 测试和单文件 EXE 发布。Fleck 语言服务默认使用相邻 SunfleckWorkspace 中的开发工具，工作区仅打开本工程。

安装 Visual Studio 的桌面 C++ 工具、Windows SDK、CMake 3.25+、Ninja、PowerShell 7 和 vcpkg，确保 vcpkg 位于 PATH。默认 SDK 根目录为相邻的 SunfleckWorkspace/sdk/local，也可设置 SUNFLECK_SDK_ROOT，下面应有 windows-x64 和 windows-x64-debug。SDK 需含 CMake 导出、静态库、fleckc 和许可。应用只通过 find_package 使用安装式 SDK。

Release 和 RelWithDebInfo 均使用 [Sunfleck 1.2.3 正式版](https://github.com/wvfeng/sunfleck-core/releases/tag/v1.2.3) 的 Windows x64 SDK。`sunfleck_link_msvc` 为 Release 选择 /MT 静态库，为 RelWithDebInfo 选择 /MD 静态库。未指定 `SUNFLECK_SDK_ROOT` 时，也可将官方压缩包解压到 `out/sdk-1.2.3/windows-x64` 作为备用 SDK。只构建发布版时，可将 `SUNFLECK_MT_SDK` 指向 `Sunfleck-SDK-windows-x64.zip` 的解压目录。若默认目录的 Debug SDK 与 `cmake/Sunfleck.version` 不匹配，首次 Debug 构建会通过 `scripts/prepare-sdk.ps1` 从相邻的 `SunfleckWorkspace/core`（需检出对应版本，也可通过 `SUNFLECK_CORE_ROOT` 指定同版本源码）独立安装 Debug SDK 到 `out/sdk-1.2.3/windows-x64-debug`，不会修改框架目录。

主窗口保留系统标题栏，左侧导航可以折叠。搜索栏、命令栏和状态栏共用一个内容区，列表与详情之间可拖动调整高度。普通命令由 [CommandStyle.h](src/Views/CommandStyle.h) 按本地化文字与图标的实际宽度排版，详情页签用下划线标记当前页。

```powershell
./scripts/build.ps1 debug
./scripts/test.ps1 release
./scripts/test.ps1 relwithdebinfo
./scripts/publish.ps1
```

首次构建由 vcpkg 清单安装依赖，Release 使用 x64-windows-static，其他配置使用 x64-windows-static-md。离线构建需预先缓存依赖。`fleckc` 将主窗口和子视图编译为嵌入式页面，语言包和许可通过 Windows 资源编译器嵌入。发布脚本运行 Release 测试，检查 DLL 依赖，生成 `out/publish/WslcDesktop/WslcDesktop.exe` 和只含该 EXE 的 `out/publish/WslcDesktop-win-x64.zip`，再解压到空目录运行自测。

- `src/App` 管理窗口、输入事件与程序生命周期。[MainWindow.fleck](src/Views/MainWindow.fleck) 组合各个子视图。构建时 `fleckc` 递归分析 `UserControl` 和模板，一次生成页面资源与 `main_page.hpp`。[DesktopView.cpp](src/Views/DesktopView.cpp) 加载页面，并按命名作用域查找、缓存静态节点。
- src/ViewModels 负责页面和任务状态。每个资源类型分别维护查询序号，强制请求合并到下一次查询。空结果清空集合，查询失败保留旧数据。文件页按容器及目录请求序号丢弃过期结果。
- src/Engine 和 src/Services 负责 CLI、TAR 和传输。IProcessRunner 是进程测试替身的注入点。可通过 WslcDesktop_WSLC_PATH 指向自定义 wslc.exe。普通列表查询超时 30 秒。
- CTest 默认只运行离线测试。运行 `out/release/tests.exe --integration` 前需准备 busybox:1.37.0。此项会在当前默认会话创建并删除专用资源。桌面程序 `--smoke` 会实际只读查询容器和镜像后退出，需至少一个本地镜像。
- `--test-capture` 在工作目录输出离线回归截图和布局信息。`--test-gallery` 用示例数据输出浅色和深色容器页及文件预览。`--test-startup` 在 `startup-us.csv` 追加两列微秒值，分别为进入应用初始化到首帧、到首批两条示例数据渲染完成的耗时。计时使用离线软件渲染，不包含进程创建和 WSLC 查询。

## 从 Fleck 找到对应的 C++ 代码

以 [ActionForm.fleck](src/Views/ActionForm.fleck) 和 [ContainerGrid.fleck](src/Views/Grids/ContainerGrid.fleck) 为例，先看绑定路径的第一段。

| Fleck 写法 | 数据来源和更新方式 |
|---|---|
| `{Binding view.commandPreview}` | [ViewState.h](src/ViewModels/ViewState.h) 中的 `ObservableProperty`。直接赋值即可通知页面。 |
| `{Binding draft.ports, Mode=TwoWay}` | [Core.h](src/Models/Core.h) 中的 `ActionFields::ports`。打开表单时创建草稿，关闭时释放。SDK 自动把输入框重新绑定到新草稿。 |
| `{Binding commands.create}` | [Desktop.h](src/ViewModels/Desktop.h) 中的 `Commands::create()`。普通命令经 `invoke` 延迟到 UI 线程处理，对话框命令单独处理应答。 |
| `{Binding commands.start}` | `Commands::start` 通过 `RelayCommand` 绑定操作和可用条件。选中项或任务状态变化时，`refreshAvailability()` 同步按钮状态和图标颜色。 |
| `{Binding draft.target, Mode=TwoWay}` | `ActionDraft::setTarget` 在输入时校验目标，通过 `ObservableValidator` 报告错误。命令行构造和表单共用 `ActionFields::validTarget()`。 |
| `{Binding containers.source}` | [Table.h](src/ViewModels/Table.h) 中的可观察集合。列上的 `{Binding image}` 读取当前 `ContainerRow` 的字段。 |
| `{DynamicResource Text_name}` | [Desktop.cpp](src/ViewModels/Desktop.cpp) 的 `loadLanguage()` 在创建页面前或语言切换时加载界面文案。`Icon_` 为图标留出间距。构建时 [FleckPages.cmake](cmake/FleckPages.cmake) 从 Fleck 文件中提取需要发布的文案键。主题色由 `appearance()` 发布。 |

## 数据表与绑定

六张表的表头和单元格按单行显示，长文本以省略号结尾。把鼠标移到表头竖线，指针变为左右箭头时拖动即可调宽。点击标题排序。容器的端口列和镜像的创建时间列默认会利用剩余空间，手动调整后优先沿用用户指定的宽度。

每张表在 `src/Views/Grids` 下有独立的 Fleck 文件。打开 [ContainerGrid.fleck](src/Views/Grids/ContainerGrid.fleck) 即可查看容器表的列顺序、宽度、表头、单元格模板和行样式。对应的数据类型定义在 [GridRows.h](src/Models/GridRows.h)。

| 界面 | 视图 | 行类型 |
|---|---|---|
| 容器 | [ContainerGrid](src/Views/Grids/ContainerGrid.fleck) | `ContainerRow` |
| 镜像 | [ImageGrid](src/Views/Grids/ImageGrid.fleck) | `ImageRow` |
| 数据卷 | [VolumeGrid](src/Views/Grids/VolumeGrid.fleck) | `VolumeRow` |
| 网络 | [NetworkGrid](src/Views/Grids/NetworkGrid.fleck) | `NetworkRow` |
| 文件 | [FileGrid](src/Views/Grids/FileGrid.fleck) | `FileRow` |
| 项目 | [ProjectGrid](src/Views/Grids/ProjectGrid.fleck) | `ProjectRow` |

- `ItemsSource` 和 `SelectedItems` 分别绑定到各表的 `source` 和 `selection`。行模板里的 `TemplateBinding` 从 SDK 生成的 `DataGridRow` 读取选中和悬停状态。容器和项目按先序排列，`RowDepthPath` 指向行模型的 `depth`，SDK 负责展开箭头和同级排序。
- 列和单元格模板直接绑定行类型的字段或 getter。各表使用 `ItemModel` 声明行模型，`fleckc` 根据列、行模板、单元格模板和选择器的作用域生成对应的 `bind` 重载。`Table.cpp` 把业务键和行数据投影传给 `ObservableCollection<GridRow>::reconcile`。SDK 根据键和实际行类型复用绑定，在安全时点自动释放移除的行。`SelectionCollection<GridRow>` 复用数据集合中的行，自动同步控件选择并清除已移除的行。应用保留焦点、折叠和选择策略。新增字段时修改行类型、数据来源和 Fleck 即可，无需手写属性注册。
- 可翻译的列头使用 `{DynamicResource Text_键名}`，键名对应 `resources/i18n` 中的语言项。主题色、容器端口和镜像创建时间的自适应列宽也通过动态资源更新。`GridInput.cpp` 接收 SDK 的排序、列宽变化和指针事件。已有的排序和列宽配置按每张表的数据列顺序保存，调整列顺序时注意兼容已有设置。

## GitHub 自动发布

推送任意标签都会触发 [发布工作流](.github/workflows/release.yml)。例如，提交工作流和应用代码后，执行以下命令发布 `v1.0.0`。

```powershell
git tag v1.0.0
git push origin v1.0.0
```

构建脚本、CMake、SDK 探针和发布工作流共用 `cmake/Sunfleck.version`。升级 SDK 时，同步更新发布工作流中的 `SDK_SHA256`。工作流从 GitHub Releases 下载该版本的 Windows x64 SDK，校验通过后使用包内的 `/MT` 静态库和 `fleckc.exe`。本地构建直接使用已安装的 SDK。

Windows 构建任务按 `vcpkg.json` 的基线安装依赖并执行 `scripts/publish.ps1`。测试和打包通过后，发布任务使用 GitHub 内置令牌创建 Release，自动生成说明并上传 `WslcDesktop.exe` 和 `WslcDesktop-win-x64.zip`。同一标签重跑时保留已有说明和已成功上传的附件，补齐缺失的产物并发布该标签的草稿。

## 边界

首版不提供文件编辑、删除、权限修改、独立镜像构建页面、镜像推送、内嵌终端或多会话管理。运行库及依赖许可见「设置 → 第三方许可」。
