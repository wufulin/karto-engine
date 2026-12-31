# karto-engine

**Four-platform native execution and packaging engine for [Karto](https://github.com/wufulin/Karto) (MIT License).**

`karto-engine` provides the unified runtime, Horizon HLE, shader translation, and packaging scripts used by [wufulin/Karto](https://github.com/wufulin/Karto) across **macOS, iOS, Android, and Windows 11 x64** (`app.karto.*` namespace).

> [!IMPORTANT]
> **Bring Your Own Software (BYOG) & Personal Use Only**
> - This repository contains **no games, firmware, cryptographic keys (`prod.keys`), or proprietary binaries**.
> - Locally built `.app` / `.apk` / `.exe` packages contain your own extracted program files and are **strictly for personal use only — never share or redistribute them**.
> - This project is pure open-source, non-commercial, and **not affiliated with Nintendo or any console manufacturer**.

Apple 平台构建最低要求为 Xcode 27.0。建议使用与引擎 CI 一致的 [Xcode](https://developer.apple.com/xcode/) 27.2 和对应的 Xcode 27.2 Metal 工具链。

## Branch Strategy

- `main` — Karto's unified four-platform engine tree (MIT), integrating Karto's brand isolation, standalone JDK-free Android APK packaging, iOS shared shell (`DMMSLTR1` + GPU BC1–3→ASTC 4×4), and Windows 11 x64 `dynarmic` JIT host (`dm/windows_x64/`).
- `upstream-droidplay` — Read-only tracking branch for [`enjoyerofslop/droidplay-core`](https://github.com/enjoyerofslop/droidplay-core) (pinned at `f9c4792d9a86`).
- `upstream-nxnative` — Read-only tracking branch for [`seedds/nxnative`](https://github.com/seedds/nxnative) (MIT), merged in verified batches per Karto [Decision D-016](https://github.com/wufulin/Karto/blob/main/docs/05-decision-log.md) and [`08-karto-engine-spec.md`](https://github.com/wufulin/Karto/blob/main/docs/08-karto-engine-spec.md).

本次同步的 nxnative 快照为 [28ae8bf](https://github.com/seedds/nxnative/commit/28ae8bfb8f25fba755610e05afed5ce3153fcd48)，基线为 `61b000a`。下次三方合并请使用此快照，详见[四端同步说明](docs/development.md)。

## License & Upstream Attribution

Licensed under the [MIT License](LICENSE). Built on permissive upstream open-source projects:

- [`seedds/nxnative`](https://github.com/seedds/nxnative) (MIT)
- [`enjoyerofslop/droidplay-core`](https://github.com/enjoyerofslop/droidplay-core) (MIT)
- [`LNPANDY/NX2Apple`](https://github.com/LNPANDY/NX2Apple) (MIT)
- [`iOrange/bcdec`](https://github.com/iOrange/bcdec) (MIT / Unlicense)
- [`bylaws/libadrenotools`](https://github.com/bylaws/libadrenotools) & [`liblinkernsbypass`](https://github.com/bylaws/liblinkernsbypass) (BSD-2-Clause)
- [`lioncash/dynarmic`](https://github.com/lioncash/dynarmic) (0BSD)
