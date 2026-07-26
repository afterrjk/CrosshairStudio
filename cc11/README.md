# Crosshair Studio

Crosshair Studio 是一个面向 Windows 的原生屏幕准心工具。程序使用 C++17、Win32 和 GDI+ 实现，无需额外运行时或 DLL，支持多图层准心、独立参数、资源库、预设、托盘与全局快捷键。

## 界面

主窗口采用固定宽度图标侧栏，编辑、校准、资源库、预设和设置均在主窗口内切换：

![主编辑器](images/modern-main.png)

资源库与预设面板：

| 资源库 | 预设管理器 |
| --- | --- |
| ![资源库](images/modern-library.png) | ![预设管理器](images/modern-presets.png) |

## 主要功能

- 原生可缩放主窗口，支持最小化、最大化/还原；关闭按钮直接最小化到托盘。
- 固定宽度线条图标侧栏，编辑、校准、资源库、预设和设置全部使用主窗口内部面板。
- 内置科技风、深色、浅色以及红、橙、黄、绿、青、蓝、紫共十套主题；科技风使用蓝紫渐变与青色高光。
- 可分别自定义顶部窗口、左侧边栏、中间主体和文字颜色，并将配置作为“自定义”主题持久化。
- 支持 PNG、JPG、BMP、GIF、TIFF、ICO 等位图作为全窗口背景，可实时调节透明度和模糊度；文字与控件始终绘制在背景之上。
- `Ctrl + Shift + C` 全局显示或隐藏准心。
- 独立屏幕中心红点开关，红点固定在主显示器正中心并始终位于准心上层，便于校准自定义图片。
- PNG、JPG、BMP、GIF、TIFF、ICO 准心资源与两级分类。
- 简单纯色资源会在载入时自动分析并启用颜色替换；多色或复杂图片保持原始颜色和形态。
- 多图层组合，每层独立设置缩放、水平/垂直偏移、旋转、透明度、层级和显隐。
- 每层独立水平压缩与垂直压缩，范围 `0.0` 至 `200.0`、步进 `0.1`：`0` 为原图，`100` 压缩成线，`200` 完整镜像。
- 自然融合与层级覆盖两种合成模式。
- 内置主窗口校准工作台；进入校准后真实屏幕准星和真实中心点会被强制隐藏，退出后才按原显示状态恢复。
- 校准窗口提供参考图片勾选、多图层选择，以及大小、水平/垂直偏移、旋转、水平/垂直压缩、透明度和层级八项完整参数。
- 校准画布复用最终 Alpha 合成表面，以主显示器分辨率进行 `100%`、`1 px = 1 px` 映射，不缩放、不变形。
- 支持 `F11` 或 `Alt + Enter` 将主窗口切换为全屏校准；全屏画布尺寸与主显示器完全一致，`Esc` 返回窗口模式。
- 完整预设管理：保存当前、应用、重命名、删除。
- 透明置顶准心窗口，不拦截鼠标事件。
- 配置和预设自动持久化。
- 参数拖动采用快速交互帧，松开后自动补绘高质量最终帧；窗口和准心绘图缓冲会复用，减少拖动与缩放卡顿。
- 拖动过程中只重绘当前参数行，数值框实时同步；准心交互帧按 30 FPS 延迟调度，避免阻塞鼠标消息。
- 交互渲染使用独立工作线程和最大 512 像素内容代理图，中间状态自动合并，UI 不等待大图上传。
- `100.0` 成线状态使用透明像素投影缓存，保证超大透明图片压缩后仍能形成可见线条。
- 渲染前缓存图片非透明内容边界，跳过无效透明画布，降低 CPU、内存带宽与分层窗口表面尺寸。
- 分层窗口表面裁剪到主屏幕可见范围，放大或旋转超大图片时不再上传屏幕外像素。

## 系统要求

- Windows 10 或 Windows 11。
- 运行已编译版本不需要安装开发环境。
- 项目已包含 `build_tools\mingw64`，从源码构建也不需要另行下载 MinGW。

## 安装包

已生成单文件安装程序：

```text
dist\CrosshairStudio_Setup.exe
```

![安装程序](images/installer.png)

安装器允许指定安装目录，并可选择创建桌面快捷方式、开始菜单快捷方式及安装后启动。默认安装到：

```text
%LOCALAPPDATA%\Programs\Crosshair Studio
```

安装器会注册到 Windows“已安装的应用”，安装目录内的 `uninstall.exe` 可完成卸载。覆盖安装不会删除已有的 `crosshair_config.ini` 和 `presets`。

## 快速开始

1. 运行 `crosshair.exe`。
2. 点击左侧“校准”图标；程序会立即隐藏真实屏幕准星和真实中心点。
3. 在校准工作台左侧勾选需要对比的参考图片，并选中要调整的图层。
4. 使用右侧八项参数滑块或 `- / +` 按钮进行调整，数值和画布实时刷新。
5. 按 `F11` 或 `Alt + Enter` 进入主显示器全屏校准，按 `Esc` 返回。
6. 点击侧栏“资源库”添加参考图片，点击“预设”保存、应用、重命名或删除整套校准配置。
7. 返回“准心编辑”后，真实准星按目标显示状态恢复。
8. 点击标题栏关闭按钮可最小化到托盘；双击托盘图标恢复主窗口。

窗口化校准画布始终保持 `100%` 像素比例。窗口小于屏幕分辨率时显示屏幕中心裁切区域；全屏模式下画布与主显示器逐像素对应。

水平压缩的关键状态：

| 原图 `0.0` | 成线 `100.0` | 镜像 `200.0` |
| --- | --- | --- |
| ![原图](images/compression-original.png) | ![成线](images/compression-line.png) | ![镜像](images/compression-mirror.png) |

详细操作见 [使用说明.md](使用说明.md)。

## 构建

### 使用内置 MinGW

直接运行：

```batch
build.bat
```

脚本会：

1. 关闭正在运行的旧版本。
2. 编译 `crosshair.rc` 图标资源。
3. 使用内置 MinGW 进行静态 Release 构建。
4. 清理中间文件并启动新版本。

等价的核心编译选项：

```text
-std=c++17 -O2 -ffunction-sections -fdata-sections
-static -static-libgcc -static-libstdc++ -mwindows
-Wl,--gc-sections
```

### 使用 CMake

在已配置 C++ 编译器的终端中执行：

```batch
cmake -S . -B build
cmake --build build --config Release
```

程序链接 `gdiplus`、`msimg32`、`shell32`、`user32`、`gdi32`、`comctl32`、`dwmapi` 和 `shlwapi`。

## 打包

先完成编译，然后运行：

```powershell
.\package.ps1
```

打包目录为 `crosshair_release`，包含程序、资源库、空预设目录、图标和文档。脚本可选生成 ZIP。

### 构建安装程序

```batch
build_installer.bat
```

该脚本使用内置 MinGW 编译卸载器，将程序、29 个资源、图标、文档和许可证嵌入单文件安装包，输出到 `dist`。

安装器也支持自动化部署：

```batch
CrosshairStudio_Setup.exe /S /D="D:\Apps\Crosshair Studio" /NODESKTOP /NOSTARTMENU /NOLAUNCH
```

测试环境可额外传入 `/NOREGISTRY`，跳过卸载注册信息。

## 项目结构

```text
crosshair-crosshair/
|-- crosshair.cpp          准星、校准、图层与预设业务逻辑
|-- ui_shell.h/.cpp        侧栏布局、主题与矢量线条图标
|-- image_analysis.h/.cpp  简单纯色图片的可变色分析
|-- preset_store.h/.cpp    预设路径、枚举、删除与重命名
|-- crosshair.rc           Windows 图标资源
|-- crosshair.exe          已编译程序
|-- crosshair_config.ini   当前用户配置
|-- build.bat              内置 MinGW 构建入口
|-- build_installer.bat    安装包构建入口
|-- build_installer.ps1    安装包构建逻辑
|-- CMakeLists.txt         CMake 配置
|-- package.ps1            发布打包脚本
|-- installer.cpp          安装器源码
|-- uninstaller.cpp        卸载器源码
|-- installer_payload.rc   安装载荷资源表
|-- dist/                  生成的单文件安装包
|-- build_tools/
|   `-- mingw64/           内置构建工具链，请勿删除
|-- resource/              准心图片资源
|   |-- 默认/              内置准星
|   `-- 自定义/            用户添加的位图资源
|-- presets/               用户预设
|-- images/                文档截图
|-- logo.ico               可执行文件图标
|-- logo.png               托盘图标
|-- 使用说明.md            用户操作说明
|-- README.md              项目说明
|-- CHANGELOG.md           完整版本更新日志
`-- LICENSE
```

## 数据与扩展

- `crosshair_config.ini` 保存当前图层、准心显隐、中心红点、主题、自定义区域颜色和背景图片参数。
- `presets/*.ini` 每个文件对应一个预设，包含各图层的压缩与镜像参数，可备份和迁移。
- 内置素材位于 `resource/默认`，并在“默认准星”一级分类下按丁字、十字、圆点、战术、指示圈显示。
- 将用户图片放入 `resource/自定义` 后重启程序即可加载；旧版平铺在 `resource` 根目录的素材仍可读取。
- 自定义资源可在资源库中右键删除。
- 程序仅在启动扫描时分析自定义图片的颜色复杂度，渲染时直接使用缓存结果，不增加滑块拖动负担。

建议准心图片使用透明 PNG，并尽量控制在 `20x20` 到 `400x400`。超大图片仍可使用，但缩放、旋转和多图层合成会消耗更多 CPU；单图层位置偏移已使用透明表面复用优化。

完整历史变更见 [CHANGELOG.md](CHANGELOG.md)。

## 游戏兼容性

推荐使用无边框窗口或窗口化全屏。独占全屏会绕过 Windows 桌面合成，外部准心窗口通常无法显示，这是系统限制。

## 技术概要

- C++17 / Win32 / GDI+
- `UpdateLayeredWindow` 每像素 Alpha 准心渲染
- `WS_EX_TRANSPARENT` 鼠标穿透
- `Shell_NotifyIcon` 系统托盘
- `RegisterHotKey` 全局快捷键
- 准心包围盒渲染、增长式位图缓冲、缩略图缓存、增量 UI 绘制和单图层位移复用
- 交互快速采样与高质量最终帧分离，缩放最小步进 `0.1%`、旋转与压缩最小步进 `0.1`
- 屏幕中心轴各向异性变换：`0 → 原图`、`100 → 线`、`200 → 完整镜像`
- 128×128 上限采样的单色相/中性蒙版分析，使简单自定义图片可安全变色
- 非透明内容边界裁剪、屏幕范围裁剪、512 像素交互代理、工作线程和 30 FPS 合并调度降低交互期间的 CPU 与内存占用

## 许可证

见 [LICENSE](LICENSE)。
