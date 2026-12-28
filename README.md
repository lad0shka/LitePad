<h1 align="center"><img src="litepad.svg" width="72" alt=""><br>LitePad</h1>

<p align="center">A light text and code editor for Windows. One exe of 1 MB, nothing to install.</p>

<p align="center"><img src="docs/dark.png" width="820" alt="LitePad, dark theme"></p>

Version 2 is a new program under the same name: its own renderer on Direct3D 11, a new look, a console.

## What it does

- Tabs on top or at the side, the last session and texts that were not saved come back after a restart
- Light, Dark and Transparent themes, several color schemes, any fixed-width font, Nerd Fonts included
- Syntax colors, minimap, several carets, matching brackets, line tools: comment, move, duplicate, sort, remove duplicates, trim
- Find and replace, go to line
- A real console below the text (PowerShell or another shell), with the symbols of Nerd Fonts
- Markdown to read, comparison of texts
- UTF-8, UTF-16 and other encodings; tells when another program changed the file; follows a growing log
- Asks before it overwrites a read-only file, one with bytes that are not text, or one another program changed

<p align="center"><img src="docs/console.png" width="410" alt="Console"> <img src="docs/light.png" width="410" alt="Light theme"></p>

## Speed

Time until the window title names the file, and memory of all processes. Medians of 5 starts.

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
not measured. Repeat it: [`bench/bench.py`](bench/bench.py).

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
