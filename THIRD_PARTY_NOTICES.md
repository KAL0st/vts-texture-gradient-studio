# Third-Party Notices

This project incorporates or interfaces with the following third-party software components:

---

## 1. nlohmann/json (Vendored)
- **File**: `third_party/nlohmann/json.hpp`
- **Project**: https://github.com/nlohmann/json
- **License**: MIT License
- **Copyright**: Copyright (c) 2013-2025 Niels Lohmann

---

## 2. stb_image & stb_image_write (Vendored)
- **Files**: `third_party/stb/stb_image.h`, `third_party/stb/stb_image_write.h`
- **Project**: https://github.com/nothings/stb
- **License**: Dual-licensed under Public Domain (Unlicense) and MIT License
- **Author**: Sean Barrett and contributors

---

## 3. Live2D Cubism SDK for Native — Core (NOT included in source repository)
- **Website**: https://www.live2d.com/en/sdk/download/native/
- **License**: Live2D Proprietary Software License Agreement (https://www.live2d.com/eula/live2d-proprietary-software-license-agreement_en.html)
- **Notice**: `Live2DCubismCore.h` and `Live2DCubismCore_MD.lib` are proprietary software owned by Live2D Inc. and are **not redistributed in this source repository**. Developers building from source must download the official Live2D Cubism SDK for Native directly from Live2D Inc. and agree to Live2D's license terms. Pre-built Windows binary releases include Live2D Cubism Core linked into the executable solely for running the application in accordance with Live2D's EULA.

---

## 4. VTube Studio Public API
- **Website**: https://github.com/DenchiSoft/VTubeStudio
- **Notice**: This is an independent community plugin that communicates with VTube Studio over its official local WebSocket Public API (`ws://127.0.0.1:8001`). It is not affiliated with or endorsed by DenchiSoft.

---

## 5. Microsoft Edge WebView2 SDK (Optional, NOT included in source repository)
- **Website**: https://developer.microsoft.com/en-us/microsoft-edge/webview2/
- **License**: Microsoft Edge WebView2 SDK License (BSD-style / Microsoft Redistributable Terms)
- **Notice**: Pre-built Windows binary packages optionally include Microsoft's `WebView2Loader.dll` to embed the Studio Web UI directly inside the native desktop window using the system-installed Edge WebView2 Runtime.
