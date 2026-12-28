<p align="center"><img src="litepad.svg" width="112" alt="LitePad icon"></p>

<h1 align="center">LitePad</h1>

<p align="center">A light text and code editor for Windows 11.<br>One exe of 1 MB, nothing to install. A small file is open in under 0.1 s.</p>

<p align="center"><a href="https://github.com/Lad0shka/LitePad/releases/latest/download/LitePad.exe"><b>Download LitePad.exe</b></a> · <a href="https://github.com/Lad0shka/LitePad/releases">All versions</a></p>

<p align="center"><img src="docs/dark.png" width="860" alt="LitePad with a C++ file: tabs on top, minimap on the right, the bar of line tools below"></p>

LitePad is written in C++ on plain Win32 and draws its window itself with Direct3D 11: no web view, no runtime, no libraries beside
the exe. Version 2 is a new program under the old name, with a new look and a console of its own.

## What it does

**Editing**
- Syntax colors for some 30 languages and formats, from C++, C#, Rust, Go, Python and JavaScript to JSON, YAML, HTML and SQL
- Several carets, matching brackets, minimap, wrapping of long lines
- A bar of line tools: comment, indent, move, duplicate, delete, sort, remove duplicates, trim, upper and lower case
- Find and replace with case and whole word, go to line

**Files**
- Tabs on top or at the side; after a restart the files come back, with the text that was not saved
- UTF-8, UTF-16 and older encodings, CRLF and LF, changed with a click in the bottom row
- When another program changes the file: keep yours, load it or compare the two. A growing log can be followed
- Asks before it overwrites a read-only file or one with bytes that are not text

**Around the text**
- A console below it, with PowerShell or another shell, tabs and the symbols of Nerd Fonts
- Markdown opens as a page to read; one click shows its source
- Light, Dark and Transparent themes, nine color schemes (One, Catppuccin, Dracula, Monokai, Tokyo Night, Gruvbox and others),
  any fixed-width font

## How it looks

| Console | Transparent theme and search |
|---|---|
| <img src="docs/console.png" alt="Console below the text"> | <img src="docs/transparent.webp" alt="Transparent theme with the search field"> |
| **Light theme, tabs at the side** | **Markdown to read** |
| <img src="docs/light.png" alt="Light theme with the list of files at the side"> | <img src="docs/markdown.png" alt="A Markdown file as a page"> |

<p align="center"><img src="docs/settings.png" width="640" alt="Settings, color scheme Tokyo Night"><br>All settings in one panel, here with Tokyo Night</p>

## Keys

| | | | |
|---|---|---|---|
| New file | `Ctrl+N` | Find / replace | `Ctrl+F` / `Ctrl+H` |
| Next file | `Ctrl+Tab` | Go to line | `Ctrl+G` |
| Reopen closed file | `Ctrl+Shift+T` | Select next same word | `Ctrl+Shift+D` |
| Console | `` Ctrl+` `` | Comment | `Ctrl+/` |
| Tabs at the side | `Ctrl+B` | Move line | `Alt+Up` / `Alt+Down` |
| Wrap long lines | `Alt+Z` | Duplicate / delete line | `Ctrl+D` / `Ctrl+Shift+K` |

`F1` shows them all.

## Speed

Time until the window title names the file, and memory of all processes. Medians of 5 starts, measured with LitePad 2.0.0.

| File | | LitePad | Zed 1.33 | VS Code 1.151 |
|---|---|--:|--:|--:|
| 21 KB | open | **82 ms** | 332 ms | 838 ms |
| | memory | 56 MB | **50 MB** | 908 MB |
| 4.4 MB of code | open | **195 ms** | 485 ms | 1.3 s |
| | memory | **58 MB** | 207 MB | 853 MB |
| 52 MB log | open | **344 ms** | 447 ms | 1.5 s |
| | memory | 184 MB | **172 MB** | 905 MB |
| On the disk | | **1 MB** | 285 MB | 980 MB |

i5-13600KF, RTX 5070 Ti, Windows 11 24H2, 2026-12-28; Zed and VS Code with clean profiles, no extensions, no language servers. Other
programs were running, so single starts varied a lot. The title is not proof that the text is already drawn. Typing and scrolling were
not compared with them. Repeat it: [`bench/bench.py`](bench/bench.py).

## Coming from LitePad 1.x

Not in version 2: command palette, regular expressions and search in all tabs, go to symbol, color swatches and picker, closing of
brackets, indent guides, portable mode with `LitePad.ini`, `--register`. If you need them, stay with
[1.1.0](https://github.com/Lad0shka/LitePad/releases/tag/v1.1.0). Both can be used side by side: settings are kept apart.

## Limits

- Windows 11, x64
- The most is a file of 1 GB, read whole into memory. No colors from 32 MB, no wrapping from 48 MB, no recovery copy from 16 MB
- The exe is not signed, so Windows may warn at the first start

Settings: `HKCU\Software\LitePad\App`. Texts that were not saved: `%LOCALAPPDATA%\LitePad\Unsaved`, encrypted for your account.

## Build

Visual Studio 2022 or its Build Tools with the Windows SDK:

    build.bat          build\LitePad.exe
    build.bat test     also the checks, in a hidden window

`app/` is the editor; `src/` is the renderer, text, syntax and terminal code it shares with ELFiles, a file manager by the same author.

## License

[MIT](LICENSE)
