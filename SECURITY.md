# Security Policy

## Security Design Principles

- **Local-only network binding**: The built-in HTTP server binds strictly to `127.0.0.1` (loopback) and does not expose any LAN or public network interface.
- **Zero telemetry**: No analytics, cloud uploads, or outbound network connections are made; the only WebSocket connection is to your local VTube Studio API (`ws://127.0.0.1:8001` by default).
- **Safe disk writes**: Modified texture atlas PNG files are written via temporary files and atomic replacement (`MoveFileExW`), with built-in original texture backup (`piylive_texture_backup/`) and one-click restore.
- **Token storage**: VTube Studio authentication tokens are saved locally in `.vts_auth_token.json` next to the executable and are ignored by Git.

## Reporting a Vulnerability

If you discover a security issue, please report it privately via GitHub Security Advisories or contact the maintainer before opening a public issue.
