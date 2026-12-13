# Custom GPU Text Engine (C++20 + Direct2D + DirectWrite)

## Why RichEdit Was Replaced

LitePad originally used the standard Windows `RichEdit` control (`Msftedit.dll`, 3.14 MB), which created several bottlenecks for a modern code editor:

- **Slow syntax highlighting**: `RichEdit` required selecting every token via `EM_EXSETSEL` + `EM_SETCHARFORMAT`, causing noticeable UI stalls even on medium-sized files.
- **No GPU sub-pixel scrolling**: scrolling was tied to legacy GDI line jumps rather than smooth hardware-accelerated frames.
- **Unnecessary overhead**: `RichEdit` carries full RTF/OLE machinery (`ITextDocument`) that a lightweight plain-text and code editor does not need.

To eliminate these limits, `RichEdit` was replaced with a custom C++20 engine built directly on **Direct2D** and **DirectWrite**:

- **`TextBuffer`**: UTF-16 gap buffer with an incremental line index and grouped undo/redo.
- **`GpuEditorView`**: caches `IDWriteTextLayout` per visible line, applies syntax colors incrementally on the active line, and renders natively on the GPU.

## Benchmark (`RichEdit` vs `GpuEditorView`)

Measured on a visible `1280×720` window (`/O2 /std:c++20`):

| Metric | `RichEdit` (`Msftedit.dll`) | `GpuEditorView` (D2D/DWrite) |
| :--- | :--- | :--- |
| Load + highlight (2,000 Python lines) | 659.58 ms | **186.56 ms** |
| Load 100,000 Python lines (9.9 MB) | 280.90 ms *(no highlight)* | **45.34 ms** *(with highlight)* |
| 500 sequential edits (10,000 lines) | 74.95 ms | **2.90 ms** |
| Scroll (60 frames, 1280×720) | 1.130 ms/frame (~885 FPS, 10k lines) | **0.491 ms/frame** (~2036 FPS, 100k lines) |
