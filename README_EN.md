<div align="center">

# VTS Texture Gradient Studio

**Standalone Live2D Texture Atlas Gradient Map Plugin for VTube Studio**

`C++20` · `Live2D Cubism Core` · `VTube Studio Public API 1.0` · `Zero Runtime Dependencies`

**English** | [简体中文](README.md)

[![Platform](https://img.shields.io/badge/Platform-Windows%20x64-4A7787?style=flat-square)](#quick-start-windows-release)
[![Release](https://img.shields.io/badge/Release-v1.1.0-58856F?style=flat-square)](https://github.com/KAL0st/vts-texture-gradient-studio/releases/tag/v1.1.0)
[![License](https://img.shields.io/badge/License-MIT-776996?style=flat-square)](LICENSE)
[![VTS API](https://img.shields.io/badge/VTube%20Studio%20API-v1.0-BC8341?style=flat-square)](https://github.com/DenchiSoft/VTubeStudio)

[Important Notice](#important-notice-before-use) · [Features](#features) · [Quick Start](#quick-start-windows-release) · [Seamless Hot-Reload](#seamless-zero-flicker-hot-reload-in-vtube-studio) · [Build from Source](#building-from-source-windows-x64) · [CLI Options](#command-line-options)

</div>

---

**VTS Texture Gradient Studio** is a lightweight, zero-runtime-dependency **standalone VTube Studio plugin** (also compatible with [PiyLive](https://github.com/KAL0st/piylive)) that lets you apply **Photoshop / Clip Studio Paint–style Gradient Map layers** to specific Live2D **ArtMeshes**, atomically overwrite the model's texture atlas PNG files, and automatically hot-reload the updated textures inside VTube Studio.

---

## Important Notice Before Use

> **Please read and confirm before modifying any Live2D model texture atlas:**
> 1. **Overwrite Consequences**: Clicking Save directly overwrites the texture atlas PNG files inside the active model folder (e.g., `texture_00.png`). Overwritten pixels are permanently replaced on disk unless backed up.
> 2. **Illustrator / Artist Consent**: Make sure you have explicit permission from the model's **original illustrator, rigger, or copyright holder** before editing its textures. Never modify third-party copyrighted model assets without permission.
> 3. **Back Up Source Files First**: Strongly recommended to keep a manual backup copy of your original model folder. The studio also includes one-click backup, automatic first-save backup into `<modelDir>/piylive_texture_backup/`, and one-click restore.

A mandatory 3-point acknowledgement modal locks editing and disk writes whenever a new model is loaded.

---

## Features

| Area | Capabilities |
| --- | --- |
| **Unified Desktop App & System Tray** | Native dark-mode desktop window powered by Windows built-in Edge WebView2 (with automatic fallback to classic Win32 console + browser), integrating the full gradient editor, collapsible live console/log drawer, interactive bilingual **User Guide**, and minimize-to-tray quick-switch menu |
| **Custom Color Presets** | 9 built-in artistic presets plus persistent user custom color presets (`vts_grad_color_presets.json`) with optional blend mode/level capture, one-click apply, delete, and JSON import/export |
| **Saved Texture Sets** | Save multiple full-resolution adjusted texture snapshots per model (`<modelDir>/piylive_texture_presets/`) with thumbnails and full layer recipes; reload any set back into the editor non-destructively on top of the original backup |
| **VTS One-Click Hotkey Switching** | Dual-mode switching inside VTube Studio: **Windows Global Hotkeys** (`RegisterHotKey`, e.g., `Ctrl+Alt+1` / `F8` / `Num1`, works while VTS/games/OBS are focused, including Restore Original and Cycle Next) + optional **VTS Hotkey Event Sync** (`HotkeyTriggeredEvent`) |
| **VTube Studio Integration** | Native VTS Public API 1.0 (`ws://127.0.0.1:8001`) over WinHTTP WebSocket, automatic token caching (`.vts_auth_token.json`), automatic `.model3.json` discovery & `ModelLoadedEvent` auto-sync, plus manual file browser |
| **Interactive Mesh Picking** | Native VTS avatar picking via `ArtMeshSelectionRequest`, live hover highlight on your VTS model via `ColorTintRequest`, direct click-to-pick on the Texture Atlas canvas, Part-group batch add (`.cdi3.json`), and searchable mesh list |
| **Gradient Map Engine** | Pure C++20 engine powered by Live2D Cubism Core `.moc3` UV geometry: multi-layer stack, 2–8 draggable gradient stops, reverse gradient, shadow/highlight input clipping, and 7 blend modes |
| **Edge-Safe UV Masking** | Neighbor-protected edge dilation (`0–8 px`) and Gaussian feathering (`0–8 px`) that cover mipmap bleed margins without bleeding color into adjacent unselected ArtMeshes |
| **Preview & Atomic Save** | Zoomable/pannable HTML5 `<canvas>` with checkerboard backdrop, UV wireframe overlay, live non-destructive preview, **Hold to Compare** original view, atomic full-resolution PNG writes (tested up to 8192×8192), and automatic VTS hot-reload |
| **Portable & Private** | Loopback-only (`127.0.0.1`), zero telemetry, native Windows x64 executable with zero Python/Node runtime requirements |

### Supported Blend Modes
- **Normal** — direct luminance-to-gradient replacement
- **Color (Preserve Luminance)** — W3C/Photoshop `SetLum` color blend that adopts the gradient's hue & saturation while preserving the original illustration's lighting and shading luminance
- **Overlay** / **Soft Light** / **Multiply** / **Screen** / **Hard Light**

---

## Quick Start (Windows Release)

1. Download the Windows x64 release archive from [Releases](https://github.com/KAL0st/vts-texture-gradient-studio/releases) and extract it anywhere.
2. Launch **VTube Studio**, open Settings (gear icon), enable **Start API** (default port `8001`; custom ports are supported and automatically remembered), and load your Live2D model.
3. Double-click `VtsTextureGradientStudio.exe` to open the **unified desktop studio window** (click **English** at the top-right to switch language; click **📖 User Guide** anytime for an interactive walkthrough), and click **Allow** in VTube Studio's plugin authorization popup.
4. Review and confirm the 3 pre-edit safety notices, then edit your model directly inside the window:
   - Save reusable gradient palettes via **+ Save Colors** (Custom Color Presets);
   - Save full adjusted texture looks via **Save as Texture Set Preset (Hotkey Switchable)**;
   - Open **⌨ Hotkeys** to bind Windows global shortcuts or VTS native hotkeys to each saved texture set, Restore Original, or Cycle Next;
   - Click **🖥 Console** (or the bottom status bar) to inspect live logs and tray/hotkey toggles.
5. Close the window (or click **To Tray**) to minimize to the system tray and switch textures inside VTube Studio with a single keypress!

---

## Seamless Zero-Flicker Hot-Reload in VTube Studio

After atomically replacing the texture PNG file(s), the plugin automatically refreshes VTube Studio using a smart dual-mode strategy:

1. **Recommended — Seamless `ReloadTextures` Hotkey**:
   - In VTube Studio, open your model's **Hotkeys** tab (film icon) and add a new hotkey with action **Reload current model textures** (`ReloadTextures`) — you do **not** need to bind any keyboard shortcut to it, just keep the hotkey enabled.
   - Click **Sync Model** in the studio; the left panel turns green (`✓ Detected VTS "ReloadTextures" hotkey`). The plugin triggers this hotkey via `HotkeyTriggerRequest`, reloading textures in-place without resetting expressions, physics, or model position.
2. **Automatic Fallback — `ModelLoadRequest`**:
   - If no `ReloadTextures` hotkey is configured on the model, the plugin automatically calls `ModelLoadRequest` with the current `modelID` so VTube Studio immediately loads the newly saved textures (note: a full model reload causes the avatar to briefly disappear and fade back in).

---

## Command-Line Options

```text
VtsTextureGradientStudio.exe [--port 18088] [--vts-host 127.0.0.1] [--vts-port 8001] [--open-browser | --no-browser] [--minimized] [--classic-gui] [--no-gui] [--devtools] [--model path/to/model.model3.json]
```

| Flag | Default | Description |
| --- | --- | --- |
| `--port <N>` | `18088` | Local loopback HTTP port for the Studio Web UI (`127.0.0.1`) |
| `--vts-host <IP>` | `127.0.0.1` | VTube Studio WebSocket API host (saved automatically on connect) |
| `--vts-port <N>` | `8001` | VTube Studio WebSocket API port (saved automatically on connect) |
| `--open-browser` | off | Also open the Web Studio editor in the default browser on startup |
| `--no-browser` | off | Do not automatically open an external browser on startup |
| `--minimized` | off | Start directly minimized to the system tray |
| `--classic-gui` | off | Force the classic Win32 console window instead of embedded Edge WebView2 |
| `--no-gui` | off | Run in headless mode without the desktop window |
| `--devtools` | off | Allow WebView2 DevTools (F12) inside the desktop window |
| `--model <path>` | *(none)* | Pre-load a specific `.model3.json` file immediately on startup |

---

## Building from Source (Windows x64)

### Prerequisites
- Windows 10 / 11 (x64)
- Visual Studio 2022 (with **Desktop development with C++**)
- CMake 3.20+
- Official **Live2D Cubism SDK for Native** (proprietary SDK owned by Live2D Inc.; not committed to this repository)

### Build Commands

1. Download [Live2D Cubism SDK for Native](https://www.live2d.com/en/sdk/download/native/) from Live2D's official website and extract it.
2. Place `Core/` under `third_party/CubismSdkForNative/Core/` or pass `-DCUBISM_CORE_DIR` to CMake:

```powershell
cmake -S . -B build -A x64 -DCUBISM_CORE_DIR="C:/path/to/CubismSdkForNative/Core"
cmake --build build --config Release
```

The built executable is placed at `build/Release/VtsTextureGradientStudio.exe` with `web/index.html` copied automatically.

---

## Project Layout

```text
vts-texture-gradient-studio/
├── CMakeLists.txt
├── plugin.json                 # Compatible with PiyLive plugin manifest
├── src/
│   ├── AtlasEngine.hpp/.cpp    # Cubism Core .moc3 UV parser, rasterizer, blend engine, atomic PNG I/O
│   ├── VtsWsClient.hpp/.cpp    # Native WinHTTP WebSocket VTS Public API 1.0 client & event subscriber
│   ├── HotkeyUtils.hpp/.cpp    # Keycode conversion, validation & Win32 RegisterHotKey registry
│   ├── PresetManager.hpp/.cpp  # Custom color presets, saved texture sets & hotkey persistence
│   ├── AppController.hpp/.cpp  # Thread-safe controller unifying Web API, Desktop GUI, VTS events & hotkeys
│   ├── DesktopGui.hpp/.cpp     # Native Win32 desktop console window, system tray & hotkey capture dialog
│   ├── app.manifest            # Common Controls v6 visual styles & Per-Monitor DPI v2 manifest
│   └── main.cpp                # Loopback HTTP/1.1 server, REST API & application entry point
├── web/
│   └── index.html              # Self-contained offline Studio Web UI (HTML5 Canvas, bilingual EN/ZH)
└── third_party/
    ├── nlohmann/json.hpp       # MIT
    └── stb/                    # Public Domain / MIT (stb_image.h, stb_image_write.h)
```

---

## Troubleshooting

- **Cannot connect to VTube Studio**: Confirm VTube Studio is running, **Start API** is turned ON in VTS Settings, and the port in the top bar matches VTS (default `8001`; custom ports are remembered automatically).
- **Model briefly disappears and reappears during hot-reload**: Add a **Reload current model textures** (`ReloadTextures`) hotkey in VTube Studio (no key bind needed) and click **Sync Model** so the plugin avoids full model reloads. Even with the hotkey, reloading large 4K/8K PNGs in VTS may cause a brief flicker — this is normal VTS behavior.
- **Model file not auto-detected**: If your model lives outside VTS's default `StreamingAssets/Live2DModels` folder, click **Open `.model3.json`** in the top bar to load it directly.
- **Want to revert edits**: Click **Restore Originals** in the left panel to restore the original PNGs from `<modelDir>/piylive_texture_backup/` and automatically hot-reload VTS.

---

## License & Notices

- Source code is licensed under the [MIT License](LICENSE).
- See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for third-party open-source licenses and Live2D Cubism SDK EULA notices.
- Contributions are welcome — please read [CONTRIBUTING.md](CONTRIBUTING.md), [CODE_OF_CONDUCT.md](CODE_OF_CONDUCT.md), and [SECURITY.md](SECURITY.md).
