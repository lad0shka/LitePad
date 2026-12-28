// app_backdrop.h - the desktop behind the window, blurred as strongly as asked (the Transparent theme).
#pragma once
#include <windows.h>
#include <dxgi1_2.h>

// The picture of the window (a swapchain with alpha) over a brush that takes what is under the window. Documented parts of
// Windows only: Windows.UI.Composition with a backdrop brush and the blur and saturation effects of Direct2D.
// The window must have no redirection bitmap, no extended frame and no DirectComposition target of its own.
// Commits run from the message loop of the thread that made it.
class WindowBackdrop {
public:
    static WindowBackdrop* create(HWND hwnd);   // null: Windows refused
    ~WindowBackdrop();
    WindowBackdrop(const WindowBackdrop&) = delete;
    WindowBackdrop& operator=(const WindowBackdrop&) = delete;

    bool set_content(IDXGISwapChain1* swap);
    void set_blur(float px);    // standard deviation in pixels; below 0: nothing is taken from behind the window
    bool shown() const;         // the last set_content is on screen (needs messages to be pumped)

private:
    struct Parts;
    WindowBackdrop() = default;
    Parts* p_ = nullptr;
};
