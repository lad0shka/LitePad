<h1 align="center">LitePad</h1>

<p align="center">
  <img src="docs/icon.svg" width="64" height="64" alt="LitePad icon" />
</p>

<p align="center">
  A fast, lightweight native text and code editor for Windows written in <strong>C++20</strong> (Win32 + Direct2D + DirectWrite).<br/>
  Compiles into a single ~535 KB standalone executable with zero external dependencies — designed as a clean replacement for Notepad and heavy editors.
</p>

<p align="center">
  <img src="docs/screenshot.png" alt="LitePad screenshot" width="760" />
</p>

## Features

- **Custom GPU Text Engine**: hardware-accelerated Direct2D/DirectWrite rendering with smooth sub-pixel scrolling.
- **Themes & Layout**: dark, light, and system themes, draggable tabs, split view, and a live minimap.
- **Syntax Highlighting**: 19 modes including Plain Text, XML/HTML/SVG, Python, C/C++, C#, Java, JS/TS, JSON, Lua, Batch, PowerShell, INI/TOML, Markdown, CSS, SQL, YAML, Shell, Go, and Rust.
- **Smart Editing**: multi-cursor (`Alt+Click`, `Alt+D`), line tools (sort, dedup, trim whitespace, case), indent guides, modified-line gutter indicators, matching bracket and word-occurrence highlighting, auto-closing brackets/quotes, auto-indent, `Ctrl+Click` URLs, and quick line actions (`Ctrl+D`, `Ctrl+L`, `Ctrl+Shift+K`, `Alt+Up/Down`).
- **Inline Color Swatches & Picker**: clickable color squares inline before `#hex`, `rgb(...)`, `rgba(...)`, and `g(r; g; b; a)` literals, with a native Direct2D popup featuring S/V/Hue/Alpha controls, an instant screen eyedropper, and a toggle under **View → Color Swatches**.
- **Search & Navigation**: Command Palette (`Ctrl+Shift+P`), embedded find/replace bar (`Ctrl+F` / `Ctrl+H` toggle) with RegEx support, Find in Open Tabs (`Ctrl+Shift+F`), Split View Diff, Go to Line (`Ctrl+G`), and Go to Symbol (`Ctrl+Shift+O`).
- **Windows Integration**: Portable mode via `LitePad.ini` (or HKCU registry), crash-recovery autosave, single-instance tab opening, memory-mapped large file loading (up to 512 MB), external file change detection, per-user file associations (`--register` / `--unregister` or via menu), and UTF-8 / UTF-16 / Windows-1251 encoding support.

## Benchmarks

Cold-start comparison on Windows (from 0 running processes).  
**Disk Footprint:** LitePad **0.52 MB** (1 `.exe`) · Zed 270.4 MB · VS Code 965.2 MB

### Small File

| Editor | Startup | RAM (WorkingSet) | Private Bytes | Processes |
| :--- | :---: | :---: | :---: | :---: |
| **LitePad** | **85 ms** | **51.2 MB** | **66.7 MB** | **1** |
| **Zed** | 336 ms | 216.6 MB | 219.1 MB | 2 |
| **VS Code** | 240 ms | 1,578.4 MB | 1,377.5 MB | 9 |

### Large File (4.08 MB / 50,000 lines)

| Editor | Startup | RAM (WorkingSet) | Private Bytes | Processes |
| :--- | :---: | :---: | :---: | :---: |
| **LitePad** | **52 ms** | **70.0 MB** | **96.1 MB** | **1** |
| **Zed** | 350 ms | 417.5 MB | 458.0 MB | 2 |
| **VS Code** | 238 ms | 1,725.4 MB | 1,558.7 MB | 9 |

## Build

Requires Visual Studio 2022 (or C++ Build Tools with Windows SDK):

```cmd
build.cmd
```

The standalone binary is output to `build\LitePad.exe`.

## License

MIT License — see [LICENSE](LICENSE).
