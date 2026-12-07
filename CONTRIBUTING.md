# Contributing to VTS Texture Gradient Studio

Thank you for your interest in contributing! We welcome bug reports, feature suggestions, UI/UX enhancements, and pull requests.

## Artist Rights & Ethical Use Policy

This tool modifies Live2D model texture atlas PNG files on disk. All contributions **must** preserve:
1. The mandatory pre-edit disclaimer confirming user awareness of file overwrite consequences, original illustrator/artist permission, and source file backup recommendations;
2. Safe atomic file writes and original texture backup/restore workflows;
3. Loopback-only (`127.0.0.1`) local server binding with zero telemetry or unauthorized network transmissions.

## Development Setup

1. Install **Visual Studio 2022** (with C++20 desktop workload) and **CMake 3.20+**.
2. Download the official **Live2D Cubism SDK for Native** from https://www.live2d.com/en/sdk/download/native/ and extract it locally (do **not** commit it to Git).
3. Configure and build:
   ```powershell
   cmake -S . -B build -A x64 -DCUBISM_CORE_DIR="C:/path/to/CubismSdkForNative/Core"
   cmake --build build --config Release
   ```

## Pull Request Guidelines

- Keep PRs focused and well-scoped.
- Ensure Release builds compile cleanly under MSVC `/W3` with zero warnings.
- Never commit proprietary SDK files, personal Live2D models, `.vts_auth_token.json`, or build artifacts.
- Follow existing C++20 formatting and keep the Web UI (`web/index.html`) zero-CDN / offline-ready.
