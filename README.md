# Macro

A lightweight, GPU-rendered console and code editor built with **C++20**, **Vulkan 1.3**, **GLFW**, **GLM**, and **stb_truetype**.

Macro combines a clean terminal workflow with a fast multi-tab code editor in a single native Windows app—no Electron, no webviews, just direct Vulkan rendering.

## What's Inside

- **Built-in Terminal**: Runs Windows commands asynchronously with ANSI SGR color support, automatic UTF-8 / OEM (CP866) decoding, live command syntax highlighting, and command history (`Up` / `Down`).
- **Multi-Tab Code Editor**: Per-tab Undo history (`Ctrl+Z`), line numbers, `Ctrl+Tab` and MRU `Alt+Tab` switching, drag-and-drop tab reordering, and `macro <file>` to open files right from the terminal.
- **Modular Language Support**: Syntax highlighting, contextual bracket/quote/tag auto-closing, smart auto-indent, and `Ctrl+/` commenting for **C/C++** (with `#include` symbol caching), **Python**, **JavaScript / Node.js**, **HTML / XML**, **CSS**, **JSON**, **YAML / TOML**, **Markdown**, **GLSL / HLSL**, **Shell / Bash / PowerShell / CMake**, **SQL**, and **Assembly**.
- **Search & Multi-Editing**: Fast linear-time NFA regex Find & Replace (`Ctrl+F` / `Ctrl+H`), `Ctrl+D` multi-cursor across matching tokens, and `Shift+Alt` rectangular block selection.
- **File Explorer**: Tree view with inline create/rename, drag-and-drop moving, and native Windows clipboard copy/cut/paste (`CF_HDROP`) that works directly with Windows Explorer.

## Screenshot

![base window]( ./img/1.png )

## Requirements

- **OS**: Windows 10 / 11 (x64)
- **IDE / Compiler**: Visual Studio 2022 (`v143` toolset, C++20)
- **Vulkan SDK**: Installed at `C:\VulkanSDK\1.4.304.0` (if you use a different version, update the Include/Lib paths in `macro/macro.vcxproj`)
- **Dependencies**: GLFW 3.4, GLM, and `stb_truetype.h` are already included in `macro/`

## How to Build & Run

1. Clone the repository and open `macro.sln` in **Visual Studio 2022**.
2. Select **`Release | x64`** (or `Debug | x64`).
3. Press **`Ctrl+F5`** to build and launch.

Or build from the command line using MSBuild:

```powershell
msbuild macro.sln /p:Configuration=Release /p:Platform=x64 /m
```

## Quick Shortcuts

| Shortcut | Action |
| :--- | :--- |
| `Ctrl+S` / `Ctrl+Shift+S` | Save current file / Save all tabs |
| `Ctrl+W` / `Ctrl+Shift+W` | Save & close tab / Save & close all |
| `Ctrl+X` / `Ctrl+Shift+X` | Close tab / Close all without saving |
| `Ctrl+Tab` / `Alt+Tab` | Next tab / MRU recent tab |
| `Ctrl+F` / `Ctrl+H` | Find / Replace |
| `Ctrl+D` | Select all matching occurrences (multi-cursor) |
| `Ctrl+/` | Toggle line or inline comment |
| `Shift+Alt` + Arrows / Drag | Block (rectangular) selection |
| `Ctrl+Z` | Undo (up to 64 steps) |
