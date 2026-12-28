// ta_main.cpp - the window: a frame of its own as in ELFiles, one window for all files, the message loop.
#include "ta.h"
#include <dwmapi.h>
#include <imm.h>
#include <shellapi.h>
#include <windowsx.h>
#include <algorithm>

namespace {

#ifdef TA_CHECK
const wchar_t kClass[] = TA_NAME L".Check";
#else
const wchar_t kClass[] = TA_NAME L".Window";
#endif
constexpr ULONG_PTR kOpen = 0x454C5458u;   // WM_COPYDATA: a path to open (UTF-16), or nothing: only come to the front
bool g_ready = false, g_shown = false, g_track = false;

void insets(HWND h, int& fx, int& fy) {
    const UINT dpi = GetDpiForWindow(h);
    fx = GetSystemMetricsForDpi(SM_CXFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
    fy = GetSystemMetricsForDpi(SM_CYFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
}

HMONITOR monitor_of(HWND h) {
    WINDOWPLACEMENT wp = {};
    wp.length = sizeof(wp);
    if (IsIconic(h) && GetWindowPlacement(h, &wp)) return MonitorFromRect(&wp.rcNormalPosition, MONITOR_DEFAULTTONEAREST);
    return MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST);
}

void keep_place(HWND h) {
    WINDOWPLACEMENT wp = {};
    wp.length = sizeof(wp);
    if (!g_app.store || !GetWindowPlacement(h, &wp)) return;
    const bool big = wp.showCmd == SW_SHOWMAXIMIZED || (wp.showCmd == SW_SHOWMINIMIZED && (wp.flags & WPF_RESTORETOMAXIMIZED));
    wp.showCmd = big ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL;
    wp.flags = 0;
    RegSetKeyValueW(HKEY_CURRENT_USER, g_app.reg.c_str(), L"WindowPlacement", REG_BINARY, &wp, sizeof(wp));
}

int take_place(HWND h, bool second) {
    WINDOWPLACEMENT wp = {};
    DWORD n = sizeof(wp);
    if (RegGetValueW(HKEY_CURRENT_USER, g_app.reg.c_str(), L"WindowPlacement", RRF_RT_REG_BINARY, nullptr, &wp, &n) != ERROR_SUCCESS || n != sizeof(wp) || wp.length != sizeof(wp)) return SW_SHOW;
    RECT& rc = wp.rcNormalPosition;
    if (rc.right - rc.left < 200 || rc.bottom - rc.top < 150) return SW_SHOW;
    if (!MonitorFromPoint({rc.left + (rc.right - rc.left) / 2, rc.top + 16}, MONITOR_DEFAULTTONULL)) return SW_SHOW;
    if (second) OffsetRect(&rc, 30, 30);   // not exactly over the first window
    const int show = wp.showCmd == SW_SHOWMAXIMIZED && !second ? SW_SHOWMAXIMIZED : SW_SHOW;
    wp.showCmd = SW_HIDE;
    wp.flags = 0;
    return SetWindowPlacement(h, &wp) ? show : SW_SHOW;
}

bool caption(WPARAM w) { return w == HTMINBUTTON || w == HTMAXBUTTON || w == HTCLOSE; }

void cap_hover(LRESULT to) {
    if (g_app.cap_hot == to) return;
    g_app.cap_hot = to;
    g_app.redraw();
}

// A key that did something must not arrive as a character as well.
bool on_key(HWND h, WPARAM vk, bool sys) {
    if (!g_app.key(vk, GetKeyState(VK_CONTROL) < 0, GetKeyState(VK_SHIFT) < 0, GetKeyState(VK_MENU) < 0)) return false;
    MSG m;
    PeekMessageW(&m, h, sys ? WM_SYSCHAR : WM_CHAR, sys ? WM_SYSCHAR : WM_CHAR, PM_REMOVE | PM_NOYIELD);
    return true;
}

LRESULT CALLBACK proc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    const int px = GET_X_LPARAM(l), py = GET_Y_LPARAM(l);
    switch (msg) {
    case WM_NCCALCSIZE:
        if (!w) break;
        if (IsZoomed(h)) {
            NCCALCSIZE_PARAMS* p = reinterpret_cast<NCCALCSIZE_PARAMS*>(l);
            MONITORINFO mi = {};
            mi.cbSize = sizeof(mi);
            if (GetMonitorInfoW(MonitorFromRect(&p->rgrc[0], MONITOR_DEFAULTTONEAREST), &mi)) p->rgrc[0] = mi.rcWork;
        }
        return 0;
    case WM_NCHITTEST: {
        if (!g_ready) return HTCLIENT;
        POINT p = {px, py};
        ScreenToClient(h, &p);
        if (!IsZoomed(h)) {
            RECT rc;
            GetClientRect(h, &rc);
            int fx = 0, fy = 0;
            insets(h, fx, fy);
            const bool lt = p.x < fx, rt = p.x >= rc.right - fx, top = p.y < fy, low = p.y >= rc.bottom - fy;
            if (top) return lt ? HTTOPLEFT : rt ? HTTOPRIGHT : HTTOP;
            if (low) return lt ? HTBOTTOMLEFT : rt ? HTBOTTOMRIGHT : HTBOTTOM;
            if (lt || rt) return lt ? HTLEFT : HTRIGHT;
        }
        return g_app.hit_test(p.x, p.y);
    }
    case WM_NCMOUSEMOVE:
        if (g_ready) {
            cap_hover(caption(w) ? static_cast<LRESULT>(w) : HTNOWHERE);
            if (caption(w)) {
                TRACKMOUSEEVENT t = {sizeof(t), TME_LEAVE | TME_NONCLIENT, h, 0};
                TrackMouseEvent(&t);
            }
        }
        break;
    case WM_NCMOUSELEAVE: cap_hover(HTNOWHERE); break;
    case WM_NCLBUTTONDOWN:
    case WM_NCLBUTTONDBLCLK:
        if (g_ready && !g_app.menu.empty()) g_app.close_menu();
        if (caption(w)) {
            g_app.cap_down = static_cast<LRESULT>(w);
            return 0;
        }
        break;
    case WM_NCLBUTTONUP:
        if (caption(w)) {
            const bool same = g_app.cap_down == static_cast<LRESULT>(w);
            g_app.cap_down = HTNOWHERE;
            if (same && w == HTMINBUTTON) ShowWindow(h, SW_MINIMIZE);
            else if (same && w == HTMAXBUTTON) ShowWindow(h, IsZoomed(h) ? SW_RESTORE : SW_MAXIMIZE);
            else if (same) PostMessageW(h, WM_CLOSE, 0, 0);
            return 0;
        }
        break;
    case WM_NCRBUTTONUP:
        if (g_ready && w == HTCAPTION) {
            POINT p = {px, py};
            ScreenToClient(h, &p);
            g_app.right_up(p.x, p.y);
            return 0;
        }
        break;
    case WM_SETTINGCHANGE:
        if (g_ready && l && lstrcmpiW(reinterpret_cast<const wchar_t*>(l), L"ImmersiveColorSet") == 0) {
            g_app.apply_theme();
            g_app.redraw();
        }
        break;
    case WM_MOUSEMOVE:
        if (g_ready) {
            if (!g_track) {
                TRACKMOUSEEVENT t = {sizeof(t), TME_LEAVE, h, 0};
                TrackMouseEvent(&t);
                g_track = true;
            }
            cap_hover(HTNOWHERE);
            g_app.mouse_move(px, py);
        }
        return 0;
    case WM_MOUSELEAVE:
        g_track = false;
        if (g_ready && !g_app.drag) g_app.mouse_leave();
        return 0;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK: if (g_ready) g_app.mouse_down(px, py, msg == WM_LBUTTONDBLCLK); return 0;
    case WM_LBUTTONUP: if (g_ready) g_app.mouse_up(px, py); return 0;
    case WM_RBUTTONUP: if (g_ready) g_app.right_up(px, py); return 0;
    case WM_MBUTTONUP: if (g_ready) g_app.middle_up(px, py); return 0;
    case WM_CAPTURECHANGED:
        if (g_ready && reinterpret_cast<HWND>(l) != h) {
            g_app.drag = g_app.down_id = 0;
            g_app.redraw();
        }
        return 0;
    case WM_MOUSEWHEEL:
    case WM_MOUSEHWHEEL:
        if (g_ready) {
            POINT p = {px, py};
            ScreenToClient(h, &p);
            g_app.wheel(static_cast<float>(GET_WHEEL_DELTA_WPARAM(w)) / WHEEL_DELTA, p.x, p.y, (GET_KEYSTATE_WPARAM(w) & MK_CONTROL) != 0, msg == WM_MOUSEHWHEEL);
        }
        return 0;
    case WM_KEYDOWN: if (g_ready && on_key(h, w, false)) return 0; break;
    case WM_SYSKEYDOWN: if (g_ready && w != VK_F4 && w != VK_SPACE && on_key(h, w, true)) return 0; break;
    case WM_CHAR: if (g_ready) g_app.chr(static_cast<wchar_t>(w)); return 0;
    case WM_IME_STARTCOMPOSITION:
        if (const HIMC c = ImmGetContext(h)) {   // the window of the input method stands at the caret
            COMPOSITIONFORM f = {};
            f.dwStyle = CFS_POINT;
            f.ptCurrentPos = {static_cast<LONG>(g_app.caret_x * g_app.scale), static_cast<LONG>(g_app.caret_y * g_app.scale)};
            ImmSetCompositionWindow(c, &f);
            ImmReleaseContext(h, c);
        }
        break;
    case WM_SETFOCUS:
        if (g_ready) {
            g_app.caret_on = true;
            SetTimer(h, TM_CARET, std::max(200u, std::min(2000u, GetCaretBlinkTime())), nullptr);
            g_app.redraw();
        }
        return 0;
    case WM_ACTIVATE:
        if (g_ready) {
            g_app.on_top = LOWORD(w) != WA_INACTIVE;
            if (g_app.on_top) g_app.check_disk();
            else g_app.close_menu();
            g_app.redraw();
        }
        break;
    case WM_SETCURSOR:
        if (g_ready && LOWORD(l) == HTCLIENT) {
            SetCursor(LoadCursorW(nullptr, g_app.cursor()));
            return TRUE;
        }
        break;
    case WM_SIZE:
        if (g_ready && w == SIZE_MINIMIZED) {
            g_app.r.trim();
        } else if (g_ready) {
            g_app.r.resize(LOWORD(l), HIWORD(l));
            g_app.redraw();
            if (g_shown) g_app.frame();
        }
        return 0;
    case WM_DPICHANGED: {
        const RECT* rc = reinterpret_cast<const RECT*>(l);
        if (g_ready) {
            g_app.scale = static_cast<float>(HIWORD(w)) / 96.0f;
            g_app.make_fonts();
            g_app.make_pics();
            g_app.apply_theme();
        }
        SetWindowPos(h, nullptr, rc->left, rc->top, rc->right - rc->left, rc->bottom - rc->top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_GETMINMAXINFO: {
        MINMAXINFO* m = reinterpret_cast<MINMAXINFO*>(l);
        const int dpi = static_cast<int>(GetDpiForWindow(h));
        m->ptMinTrackSize = {MulDiv(static_cast<int>(kMinW), dpi, 96), MulDiv(static_cast<int>(kMinH), dpi, 96)};
        MONITORINFO mi = {};
        mi.cbSize = sizeof(mi);
        if (GetMonitorInfoW(monitor_of(h), &mi)) {
            m->ptMaxPosition = {mi.rcWork.left - mi.rcMonitor.left, mi.rcWork.top - mi.rcMonitor.top};
            m->ptMaxSize = {mi.rcWork.right - mi.rcWork.left, mi.rcWork.bottom - mi.rcWork.top};
        }
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_PAINT:
        g_app.redraw();
        ValidateRect(h, nullptr);
        return 0;
    case WM_TIMER: if (g_ready) g_app.timer(w); return 0;
    case WM_DROPFILES: {
        const HDROP d = reinterpret_cast<HDROP>(w);
        wchar_t path[2048];
        for (UINT i = 0, n = DragQueryFileW(d, 0xFFFFFFFFu, nullptr, 0); i < n; ++i) {
            if (DragQueryFileW(d, i, path, 2048) && !(GetFileAttributesW(path) & FILE_ATTRIBUTE_DIRECTORY)) g_app.open(path);
        }
        DragFinish(d);
        return 0;
    }
    case WM_COPYDATA: {
        const COPYDATASTRUCT* c = reinterpret_cast<const COPYDATASTRUCT*>(l);
        if (!g_ready || c->dwData != kOpen) return FALSE;
        const std::wstring path(static_cast<const wchar_t*>(c->lpData), c->lpData ? c->cbData / sizeof(wchar_t) : 0);
        if (IsIconic(h)) ShowWindow(h, SW_RESTORE);
        if (IsWindowVisible(h)) SetForegroundWindow(h);
        if (!path.empty()) g_app.open(path);
        g_app.redraw();
        return TRUE;
    }
    case WM_APP_HW:
        if (g_ready) g_app.device(reinterpret_cast<ID3D11Device*>(w), reinterpret_cast<ID3D11DeviceContext*>(l));
        else {
            if (l) reinterpret_cast<ID3D11DeviceContext*>(l)->Release();
            if (w) reinterpret_cast<ID3D11Device*>(w)->Release();
        }
        return 0;
    case WM_APP_CON: if (g_ready) g_app.con_message(w, l); return 0;
    case WM_CLOSE: if (g_ready && !g_app.may_close()) return 0; break;
    case WM_ENDSESSION:
        if (g_ready && w) {   // Windows ends the program right after this
            g_app.draft_wait();
            g_app.save_drafts();
            g_app.draft_wait();
        }
        return 0;
    case WM_DESTROY:
        keep_place(h);
        PostQuitMessage(0);
        return 0;
    default: break;
    }
    return DefWindowProcW(h, msg, w, l);
}

}  // namespace

void window_ready(bool on) { g_ready = on; }

HWND make_window(HINSTANCE hi) {
    WNDCLASSEXW c = {};
    c.cbSize = sizeof(c);
    c.style = CS_DBLCLKS;
    c.lpfnWndProc = proc;
    c.hInstance = hi;
    c.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    c.hIcon = static_cast<HICON>(LoadImageW(hi, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR));
    c.hIconSm = static_cast<HICON>(LoadImageW(hi, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
    c.lpszClassName = kClass;
    if (!RegisterClassExW(&c)) return nullptr;
    const HWND h = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP, kClass, TA_NAME, WS_POPUP | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU,
                                   CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, nullptr, nullptr, hi, nullptr);
    if (!h) return nullptr;
    const int dpi = static_cast<int>(GetDpiForWindow(h)), w = MulDiv(960, dpi, 96), hh = MulDiv(680, dpi, 96);
    MONITORINFO mi = {};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi);
    SetWindowPos(h, nullptr, (mi.rcWork.left + mi.rcWork.right - w) / 2, (mi.rcWork.top + mi.rcWork.bottom - hh) / 2, w, hh, SWP_NOZORDER | SWP_NOACTIVATE);
    const int corner = DWMWCP_ROUND;
    DwmSetWindowAttribute(h, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
    SetWindowPos(h, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    return h;
}

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE, PWSTR, int) {
    LARGE_INTEGER t0;
    QueryPerformanceCounter(&t0);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::vector<std::wstring> files;
    for (int i = 1; i < argc; ++i) files.emplace_back(argv[i]);
    LocalFree(argv);
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))) return 1;

#ifdef TA_CHECK
    if (files.size() == 2 && files[0] == L"--selftest") return run_checks(hi, files[1]);
    if (files.size() == 3 && files[0] == L"--shot") return run_shot(hi, files[1], files[2]);
    if (files.size() == 3 && files[0] == L"--session") return run_session(hi, files[1], files[2]);
    if (files.size() == 3 && files[0] == L"--measure") return run_measure(hi, files[1], files[2]);
    return 2;
#else
    for (std::wstring& f : files) {
        wchar_t buf[2048];
        const DWORD n = GetFullPathNameW(f.c_str(), 2048, buf, nullptr);
        if (n && n < 2048) f.assign(buf, n);
    }
    App& a = g_app;
    a.store = true;
    a.load_settings();
    // One window: the file goes to the one that is open. The mutex keeps two that start together apart.
    const HANDLE one = CreateMutexW(nullptr, FALSE, L"Local\\" TA_NAME L".Start");
    if (one) WaitForSingleObject(one, 5000);
    const HWND other = FindWindowW(kClass, nullptr);
    if (other && a.set.one) {
        DWORD pid = 0;
        GetWindowThreadProcessId(other, &pid);
        AllowSetForegroundWindow(pid);
        bool ok = true;
        if (files.empty()) files.emplace_back();
        for (const std::wstring& f : files) {
            COPYDATASTRUCT c = {kOpen, static_cast<DWORD>(f.size() * sizeof(wchar_t)), const_cast<wchar_t*>(f.c_str())};
            DWORD_PTR res = 0;
            ok = SendMessageTimeoutW(other, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&c), SMTO_ABORTIFHUNG, 5000, &res) && res && ok;
        }
        if (ok) {
            if (one) ReleaseMutex(one);
            return 0;
        }
        files.erase(std::remove(files.begin(), files.end(), std::wstring()), files.end());
    }
    a.second = other != nullptr;
    Renderer::prepare_warp_device();
    wchar_t local[MAX_PATH] = L"";
    GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);
    a.drafts = std::wstring(local) + L"\\" TA_NAME L"\\Unsaved";
    const HWND h = make_window(hi);
    if (one) {
        ReleaseMutex(one);
        CloseHandle(one);
    }
    if (!h) return 1;
    const int show = take_place(h, a.second);
    RECT rc;
    GetClientRect(h, &rc);
    if (!a.init(h, static_cast<float>(GetDpiForWindow(h)) / 96.0f, rc.right, rc.bottom)) return 1;
    g_ready = true;
    a.restore_session();
    for (const std::wstring& f : files) a.open(f);
    Renderer::create_hw_device_async(h, WM_APP_HW);
    DragAcceptFiles(h, TRUE);
    SetTimer(h, TM_DISK, 1000, nullptr);
    BOOL cloak = TRUE;   // nothing is seen before the first picture is there
    DwmSetWindowAttribute(h, DWMWA_CLOAK, &cloak, sizeof(cloak));
    ShowWindow(h, show);
    a.frame();
    MSG m;
    for (int i = 0; i < 20 && a.lk.see && !a.r.backdrop_shown(); ++i) {
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 5, QS_ALLINPUT);
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
    }
    DwmFlush();
    cloak = FALSE;
    DwmSetWindowAttribute(h, DWMWA_CLOAK, &cloak, sizeof(cloak));
    SetForegroundWindow(h);
    g_shown = true;
    std::wstring title;
    for (;;) {
        if (a.need_frame && !IsIconic(h)) {
            a.frame();
            std::wstring now = a.doc() ? a.doc()->name + L" - " TA_NAME : TA_NAME;
            if (now != title) SetWindowTextW(h, (title = now).c_str());
            bool quit = false;
            while (!quit && PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
                quit = m.message == WM_QUIT;
                TranslateMessage(&m);
                DispatchMessageW(&m);
            }
            if (quit) break;
            continue;
        }
        if (GetMessageW(&m, nullptr, 0, 0) <= 0) break;
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    g_ready = g_shown = false;
    a.shells.clear();
    a.r.shutdown();
    return 0;
#endif
}
