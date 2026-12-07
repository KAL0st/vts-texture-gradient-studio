# VTS Texture Gradient Studio

English | [简体中文](README.md)

A lightweight, zero-runtime-dependency **standalone VTube Studio plugin** (also compatible with [PiyLive](https://github.com/KAL0st/piylive)) for applying **Photoshop / Clip Studio Paint–style Gradient Map layers** to specific Live2D **ArtMeshes**, atomically overwriting texture atlas PNGs, and automatically hot-reloading textures in VTube Studio.

---

## Important Notice Before Use (Artist Rights, Risks & Backups)

> **Please read and confirm before modifying any model texture atlas:**
> 1. **Overwrite Consequences**: Saving directly overwrites the model's texture atlas PNG files on disk (e.g., `texture_00.png`). Overwritten pixels are permanently replaced unless backed up.
> 2. **Illustrator / Artist Consent**: Please make sure you have explicit permission from the model's **original illustrator, rigger, or copyright holder** to modify its textures.
> 3. **Back Up Source Files First**: Strongly recommended to back up your original model folder first. This plugin also provides one-click backup and automatic first-save backup into `<modelDir>/piylive_texture_backup/` with one-click restore.

A mandatory 3-point acknowledgement modal locks editing and disk writes whenever a model is loaded.

---

## Features

- **Native VTube Studio Public API 1.0 Integration (`ws://127.0.0.1:8001`)**
  - Automatic VTube Studio token authentication (`.vts_auth_token.json`) and automatic `.model3.json` discovery from the running `VTube Studio.exe` process (plus manual `.model3.json` browser fallback).
  - **Native VTS Mesh Picking (`ArtMeshSelectionRequest`)**: Pick target ArtMeshes directly on your live avatar inside VTube Studio.
  - **Live Hover Highlight (`ColorTintRequest`)**: Hovering a mesh in the studio UI highlights it in VTube Studio.
  - **Automatic Texture Hot-Reload**:
    - Automatically triggers your model's `ReloadTextures` hotkey (`HotkeyTriggerRequest`) for zero-flicker seamless hot-reload (no keybind required on the hotkey!);
    - Falls back to `ModelLoadRequest` when no `ReloadTextures` hotkey is configured.
- **Native C++20 Gradient Map & UV Mask Engine**
  - Parses `.moc3` UV triangles via Live2D Cubism Core and Part display names from `.cdi3.json`.
  - **Neighbor-safe edge dilation & feathering (`0–8 px`)**: Covers mipmap bleed pixels while protecting adjacent unselected meshes from color bleeding.
  - Multi-layer stack, 9 built-in presets, interactive multi-stop gradient ramp (2–8 stops), reverse, shadow/highlight levels, and 7 blend modes (**Normal**, **Color (Preserve Luminance)**, **Overlay**, **Soft Light**, **Multiply**, **Screen**, **Hard Light**).
  - Interactive zoomable/pannable texture atlas canvas with click-to-pick UV hit-testing, UV wireframe overlay, live non-destructive preview, and **Hold to Compare** original view.
  - Atomic full-resolution straight-RGBA PNG writes (tested up to 8192×8192 atlases).
- **Portable & Offline-First**
  - Loopback-only (`127.0.0.1`), zero telemetry, ~625 KB native Windows x64 executable with zero Python/Node runtime requirements.

---

## Quick Start (Pre-built Windows Release)

1. Download `VtsTextureGradientStudio-Windows-x64-v1.0.0.zip` from [Releases](https://github.com/KAL0st/vts-texture-gradient-studio/releases) and extract it.
2. Open **VTube Studio**, enable **Start API (port `8001`)** in settings, and load a model.
3. Run `VtsTextureGradientStudio.exe` (opens `http://127.0.0.1:18088` automatically).
4. Click **Allow** in VTube Studio's plugin authorization popup, confirm the 3 pre-edit safety items, and start editing.
5. **Tip for seamless zero-flicker hot-reload**: Add a hotkey with action **Reload Textures** to your model in VTube Studio (no keybind needed). The plugin detects and triggers it automatically on save.

---

## Building from Source (Windows x64)

### Prerequisites
- Windows 10 / 11 (x64)
- Visual Studio 2022 (Desktop development with C++)
- CMake 3.20+
- Official **Live2D Cubism SDK for Native** (proprietary SDK, not committed to this repository)

### Build Commands

1. Download [Live2D Cubism SDK for Native](https://www.live2d.com/en/sdk/download/native/).
2. Extract it to `third_party/CubismSdkForNative/` or pass `-DCUBISM_CORE_DIR` to CMake:

```powershell
cmake -S . -B build -A x64 -DCUBISM_CORE_DIR="C:/path/to/CubismSdkForNative/Core"
cmake --build build --config Release
```

---

## License & Notices

- Source code is licensed under the [MIT License](LICENSE).
- See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for third-party licenses and Live2D Cubism SDK EULA notices.
- Contributions welcome — see [CONTRIBUTING.md](CONTRIBUTING.md), [CODE_OF_CONDUCT.md](CODE_OF_CONDUCT.md), and [SECURITY.md](SECURITY.md).
