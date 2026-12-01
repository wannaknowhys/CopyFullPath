[English](README.md) | [简体中文](README.zh-CN.md)

# CopyFullPath

极简、零依赖、纯 C 编写的 Windows 右键菜单小工具，用于复制文件、文件夹或当前文件夹空白处的完整路径与文件名。

## 特性

- **纯 C 零 CRT**：使用 `-O2` 优化并剥离 C 运行时与调试信息，可执行文件体积控制在数 KB 级别。
- **完全无黑框闪烁**：`copypath.exe` 与 `setup.exe` 均编译为原生 Win32 GUI 子系统程序。
- **完整支持多选**：文件（`*`）和文件夹（`Directory`）采用进程外 COM `IDropTarget`（`LocalServer32`），文件夹空白处（`Directory\Background`）采用 `command`，无视 Explorer 多选限制且不向 `explorer.exe` 注入 DLL。
- **跨 Shell 智能加引号**：
  - 单选与多选采用同一规则：路径中只要包含空白字符或 CMD / PowerShell / Bash 任意终端下可能触发转义或拆词的 ASCII 特殊符号，即自动包裹 `"..."`；纯安全字符路径（含无空格/特殊符号的中文路径）不加引号。
  - 多选路径按**同一行、单个空格分隔**拼接，**末尾无换行符**。
- **图形化安装与卸载（`setup.exe`）**：
  - **安装到当前用户**（`HKCU` -> `%LocalAppData%\CopyFullPath`）：无需 UAC 提权。
  - **安装到系统（所有用户）**（`HKLM` -> `%ProgramFiles%\CopyFullPath`）：仅在点击时触发 UAC 提权，按钮附带系统盾牌图标。
  - 安装时将 `copypath.exe`、`setup.exe` 与 `lang.ini` 一并复制到安装目录并写入 Windows「应用和功能」卸载项；在安装目录内卸载时支持无黑框自动清理自身与目录。
- **多语言自动适配（`lang.ini`）**：通过 `GetUserDefaultUILanguage()` / `GetUserDefaultLocaleName()` 自动匹配界面与右键菜单语言（内置 `zh-CN`、`zh-TW`、`en`），未匹配时自动回退到英语（`en`）。

## 使用方法

1. 前往 [Releases](../../releases) 下载对应架构的压缩包（`win-x64`、`win-x86` 或 `win-arm64`）并解压。
2. 运行 `setup.exe`。
3. 点击 **安装到当前用户**（免 UAC）或 **安装到系统（所有用户）**（触发 UAC）。
4. 在任意文件、文件夹或文件夹空白处右键点击 **复制完整的路径和文件名** 即可。

## 从源码构建

需要 MSVC（`cl.exe` / `rc.exe`）或 LLVM（`clang.exe` / `llvm-rc.exe`）：

```powershell
./build.ps1 -Arch x64
```

打包发布压缩包至 `dist/`：

```powershell
./build.ps1 -Arch x64 -Package
```

## 开源协议

[MIT](LICENSE)
