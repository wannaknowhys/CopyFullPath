[English](README.md) | [简体中文](README.zh-CN.md)

# CopyFullPath

A tiny, zero-dependency, pure C Windows context menu utility that copies the full path and filename of selected files, folders, or the current folder background.

## Features

- **Pure C & Zero-CRT**: Optimized with `-O2` and stripped of CRT/debug bloat for minimal binary size (a few KB per executable).
- **Zero Console Flash**: Both `copypath.exe` and `setup.exe` run as native Win32 GUI-subsystem binaries.
- **Full Multi-Select Support**: Uses an out-of-process COM `IDropTarget` server (`LocalServer32`) for files (`*`) and folders (`Directory`), plus direct `command` support for folder background (`Directory\Background`).
- **Shell-Safe Smart Quoting**:
  - Single selection and multi-selection follow one consistent rule: paths containing whitespace or ASCII shell metacharacters across CMD, PowerShell, and Bash are wrapped in `"..."`; clean paths (including non-ASCII paths without spaces/special symbols) remain unquoted.
  - Multiple selected items are joined on **one line** separated by a single space, with **no trailing newline**.
- **GUI Installer & Uninstaller (`setup.exe`)**:
  - Install/uninstall for **Current User** (`HKCU` -> `%LocalAppData%\CopyFullPath`) without UAC.
  - Install/uninstall for **System / All Users** (`HKLM` -> `%ProgramFiles%\CopyFullPath`) with on-demand UAC elevation (`BCM_SETSHIELD`).
  - Registers in Windows **Apps & Features** (`Uninstall` key) and copies `setup.exe`, `copypath.exe`, and `lang.ini` to the target directory with invisible self-cleanup on uninstall.
- **Automatic Localization (`lang.ini`)**: Detects Windows UI language via `GetUserDefaultUILanguage()` / `GetUserDefaultLocaleName()` (`zh-CN`, `zh-TW`, `en`), with fallback to English (`en`).

## Usage

1. Download the archive for your architecture (`win-x64`, `win-x86`, or `win-arm64`) from [Releases](../../releases) and extract it.
2. Run `setup.exe`.
3. Click **Install for Current User** (no UAC) or **Install for System (All Users)** (triggers UAC).
4. Right-click any file, folder, or folder background and choose **Copy full path and filename** (or its localized label).

## Building from Source

Requires MSVC Build Tools (`cl.exe` / `rc.exe`) or LLVM (`clang.exe` / `llvm-rc.exe`):

```powershell
./build.ps1 -Arch x64
```

To package a release archive into `dist/`:

```powershell
./build.ps1 -Arch x64 -Package
```

## License

[MIT](LICENSE)
