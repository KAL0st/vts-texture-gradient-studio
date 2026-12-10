<div align="center">

# VTS Texture Gradient Studio

**VTube Studio 独立 Live2D 模型纹理集渐变映射插件**

`C++20` · `Live2D Cubism Core` · `VTube Studio Public API 1.0` · `零运行库依赖`

**简体中文** | [English](README_EN.md)

[![Platform](https://img.shields.io/badge/Platform-Windows%20x64-4A7787?style=flat-square)](#快速使用推荐下载-release-绿色版)
[![Release](https://img.shields.io/badge/Release-v1.1.0-58856F?style=flat-square)](https://github.com/KAL0st/vts-texture-gradient-studio/releases/tag/v1.1.0)
[![License](https://img.shields.io/badge/License-MIT-776996?style=flat-square)](LICENSE)
[![Language](https://img.shields.io/badge/README-%E7%AE%80%E4%BD%93%E4%B8%AD%E6%96%87%20%2F%20English-BC8341?style=flat-square)](README_EN.md)

</div>

---

一款轻量、零运行库依赖的 **VTube Studio 独立插件**（同时兼容 [PiyLive](https://github.com/KAL0st/piylive) 插件系统），用于为 Live2D 模型的指定 **ArtMesh** 添加 **Photoshop / CSP 风格渐变映射图层（Gradient Map）**，覆盖保存全分辨率纹理集 PNG 并自动触发 VTube Studio 热读取新纹理。

---

## 使用前重要须知（版权、风险与备份）

> **请务必在修改任何模型纹理集前阅读并确认：**
> 1. **修改纹理集的后果**：本工具保存时会直接覆盖写入当前模型目录中的纹理贴图 PNG 文件（如 `texture_00.png`），属于破坏性磁盘操作，可能不可逆地改变原始贴图。
> 2. **原画师/版权方授权**：请务必确认您已获得模型**原画师 / 建模师 / 版权方**的明确同意，允许对模型纹理贴图进行二次修改；请尊重画师劳动成果，禁止未经授权修改他人商用/非商用模型。
> 3. **强烈建议先备份源文件**：建议在修改前手动复制保存一份完整的模型源文件目录。本工具亦内置「一键备份原始纹理」与「首次覆盖前自动备份至 `<模型目录>/piylive_texture_backup/`」机制，并支持随时一键还原。

插件在每次加载新模型时都会弹出强制确认界面，勾选全部 3 项须知后才可解锁编辑与保存功能。

---

## 核心特性

- **一体化桌面工作台与系统托盘（零运行库依赖）**
  - 基于 Windows 自带 Edge WebView2 将完整渐变调色工作台与控制台融合成一个深色原生大窗口（旧系统自动降级回经典控制台 + 浏览器），内置可折叠**底部控制台与实时日志抽屉**、完整中英双语界面与交互式**📖 使用指引**。
  - 支持**关闭最小化到系统托盘**，后台静默驻留监听快捷键；托盘右键菜单支持一键切换已保存纹理集、循环轮换或随时呼出主窗口。
- **自定义颜色预设（Color Presets）**
  - 除内置 **9 套艺术渐变预设**外，支持将当前图层的色带、混合模式与明暗截断保存为**个人自定义颜色预设**（持久化至 `vts_grad_color_presets.json`），支持一键复用、删除及 JSON 导入导出分享。
- **保存多套调整后纹理集（Texture Set Presets）**
  - 支持将多图层调色结果保存为独立的**命名纹理集预设**（保存至 `<模型目录>/piylive_texture_presets/`，含预渲染全分辨率 PNG、缩略图及完整图层配方 JSON）。
  - 基于 `<模型目录>/piylive_texture_backup/` 原始贴图进行非破坏性编辑，可随时把任意已保存纹理集重新载入编辑器继续微调，或一键还原原始纹理。
- **VTS 内快捷键一键切换纹理（双模式支持）**
  - **Windows 全局快捷键**：在控制台或 Web 编辑器中录制组合键（如 `Ctrl+Alt+1` / `F8` / 小键盘 `Num1`），即使焦点在 **VTube Studio / 游戏 / OBS** 窗口中也能一键毫秒级切换纹理集、循环轮换或一键还原原图，并实时检测系统快捷键冲突。
  - **VTS 内部热键事件联动**：自动订阅 VTube Studio Public API `HotkeyTriggeredEvent`，可将已保存纹理集绑定至 VTS 模型热键/表情/手势触发，实现联动换色。
- **原生接入 VTube Studio Public API 1.0 (`ws://127.0.0.1:8001`)**
  - 自动发现运行中的 `VTube Studio.exe` 模型目录并同步当前加载的 `.model3.json` / `.moc3` 与纹理集（切换 VTS 模型时自动同步，亦支持手动选择 `.model3.json`）。
  - **VTS 模型画面原生点选 Mesh**：调用 `ArtMeshSelectionRequest` 直接在 VTS 角色窗口中勾选目标 ArtMesh。
  - **VTS 悬停高亮定位**：悬停插件中的 Mesh 列表时，通过 `ColorTintRequest` 在 VTS 角色上实时高亮对应部位。
  - **保存 / 快捷键切换后自动热读取新纹理**：
    - 检测到 VTS 模型中配置了 `ReloadTextures` 热键（无需绑定键盘快捷键）时，自动调用 `HotkeyTriggerRequest` 实现**零闪烁无缝热重载**；
    - 未配置该热键时，自动回退调用 `ModelLoadRequest` 刷新模型纹理。
- **专业级渐变映射引擎（C++20 原生实现）**
  - 基于 Live2D Cubism Core 精确解析 `.moc3` UV 三角形与 `.cdi3.json` Part 部位分组。
  - **邻接 Mesh 防串色外扩与羽化**（`0–8 px`）：外扩覆盖贴图抗锯齿/留边像素时自动避开相邻未选中的 Mesh。
  - 支持 **多图层叠加**、**可拖拽多色标渐变色带（2–8 色标）**、反转渐变、暗部/亮部截断，以及 **7 种混合模式**（正常 / 颜色保留原明度 / 叠加 / 柔光 / 正片叠底 / 滤色 / 强光）。
  - 交互式可缩放纹理集画布：支持 **直接点击贴图点选 Mesh**、UV 线框叠加显示、实时非破坏性预览与 **「按住对比原图」**。
  - 原子替换写入直通道全分辨率 PNG（支持 2K / 4K / 8K 贴图），保留原图 Alpha 通道不变。
- **单文件绿色运行、纯本地离线**
  - 仅绑定 `127.0.0.1`，无任何外网请求或遥测；纯 Win32 原生单 `.exe`，无需安装 Python / Node.js。

---

## 快速使用（推荐下载 Release 绿色版）

1. 前往本仓库 [Releases](https://github.com/KAL0st/vts-texture-gradient-studio/releases) 页面下载绿色压缩包并解压。
2. 打开 **VTube Studio**，在设置中开启 **启动 API（默认端口 `8001`，自定义端口修改后会自动记住）** 并加载你的模型。
3. 双击 `VtsTextureGradientStudio.exe` 直接打开**一体化桌面工作台**（右上角支持一键切换中英文，随时可点 **「📖 使用指引」** 查看图文步骤），在 VTube Studio 弹窗中点击 **「允许」** 完成授权。
4. 勾选 3 项使用前须知后即可直接在窗口内调色：
   - 调好渐变色带后可点击 **「+ 保存当前配色」** 保存为个人颜色预设；
   - 完成多图层调色后点击 **「保存为纹理集预设（支持快捷键切换）」** 保存为独立纹理集方案；
   - 点击顶部 **「⌨ 快捷键设置」** 绑定 Windows 全局快捷键或 VTS 内部热键；点击 **「🖥 控制台」** 或底栏可随时查看运行日志。
5. 关闭窗口（或点底栏 **「缩进托盘」**）最小化至系统托盘，即可在 **VTube Studio** 中随时按快捷键一键切换不同配色纹理集！
6. **避免重读模型闪烁的小技巧**：在 VTube Studio 模型热键设置里添加一个动作类型为 **「重新加载当前模型的纹理 (Reload current model textures)」** 的热键（无需绑按键，保持开关开启），再点插件顶部 **「同步当前模型」**，保存与快捷键切换时就会原地热重载贴图（否则会回退为重载整个模型）。

---

## 从源码构建（Windows x64）

### 环境要求
- Windows 10 / 11 (x64)
- Visual Studio 2022（包含 C++ 桌面开发组件）
- CMake 3.20+
- 官方 **Live2D Cubism SDK for Native**（因 Live2D 专有协议限制，本开源仓库**不包含** Live2D SDK 文件）

### 构建步骤

1. 前往 Live2D 官网下载 [Cubism SDK for Native](https://www.live2d.com/en/sdk/download/native/) 并解压。
2. 将 `Core` 目录放到 `third_party/CubismSdkForNative/Core`，或在 CMake 命令中通过 `-DCUBISM_CORE_DIR` 指定路径：

```powershell
cmake -S . -B build -A x64 -DCUBISM_CORE_DIR="C:/path/to/CubismSdkForNative/Core"
cmake --build build --config Release
```

编译产物输出至 `build/Release/VtsTextureGradientStudio.exe`（会自动复制 `web/` 目录）。

### 命令行参数

```text
VtsTextureGradientStudio.exe [--port 18088] [--vts-host 127.0.0.1] [--vts-port 8001] [--open-browser | --no-browser] [--minimized] [--classic-gui] [--no-gui] [--devtools] [--model path/to/model.model3.json]
```

---

## 开源协议与第三方声明

- 本项目源代码基于 [MIT License](LICENSE) 开源。
- 第三方依赖许可与 Live2D Cubism SDK 专有协议说明请参阅 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。
- 欢迎通过 Issue / PR 参与贡献，详见 [CONTRIBUTING.md](CONTRIBUTING.md) 与 [CODE_OF_CONDUCT.md](CODE_OF_CONDUCT.md)。
