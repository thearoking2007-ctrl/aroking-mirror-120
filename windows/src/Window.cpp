#include "Window.h"
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")

#include <cassert>

// InitCommonControlsEx requires the manifest or pragma
#pragma comment(linker, "/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' \
version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

constexpr wchar_t Window::kClassName[];

// ============================================================
//  Constructor / Destructor
// ============================================================

Window::Window()  = default;
Window::~Window() { Destroy(); }

// ============================================================
//  Create
// ============================================================

bool Window::Create(HINSTANCE hinstance, int show_cmd) {
    hinstance_ = hinstance;

    INITCOMMONCONTROLSEX ice{ sizeof(ice), ICC_BAR_CLASSES };
    InitCommonControlsEx(&ice);

    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = hinstance;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
    wc.lpszClassName = kClassName;
    wc.hIcon         = LoadIconW(nullptr, IDI_APPLICATION);
    wc.hIconSm       = LoadIconW(nullptr, IDI_APPLICATION);

    if (!RegisterClassExW(&wc)) {
        // Allow re-registration on second call
        if (GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
    }

    hwnd_ = CreateWindowExW(
        0,
        kClassName,
        L"AROKING MIRROR 120",
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT,
        1280, 720,
        nullptr, nullptr,
        hinstance, this);

    if (!hwnd_) return false;

    ApplyDarkTitleBar(hwnd_);
    CreateMenuBar();
    CreateStatusBar();

    ShowWindow(hwnd_, show_cmd);
    UpdateWindow(hwnd_);
    return true;
}

void Window::Destroy() {
    if (hwnd_) { DestroyWindow(hwnd_); hwnd_ = nullptr; }
}

// ============================================================
//  Menu & Status bar
// ============================================================

void Window::CreateMenuBar() {
    HMENU menu_bar  = CreateMenu();
    HMENU file_menu = CreatePopupMenu();
    HMENU view_menu = CreatePopupMenu();
    HMENU tools_menu= CreatePopupMenu();

    AppendMenuW(file_menu, MF_STRING, IDM_FILE_EXIT,       L"E&xit\tAlt+F4");
    AppendMenuW(view_menu, MF_STRING, IDM_VIEW_FULLSCREEN, L"&Fullscreen\tF11");
    AppendMenuW(tools_menu,MF_STRING, IDM_TOOLS_STATS,     L"&Stats Overlay\tCtrl+D");
    AppendMenuW(tools_menu,MF_STRING, IDM_TOOLS_RECONNECT, L"&Reconnect\tF5");

    AppendMenuW(menu_bar, MF_POPUP, reinterpret_cast<UINT_PTR>(file_menu),  L"&File");
    AppendMenuW(menu_bar, MF_POPUP, reinterpret_cast<UINT_PTR>(view_menu),  L"&View");
    AppendMenuW(menu_bar, MF_POPUP, reinterpret_cast<UINT_PTR>(tools_menu), L"&Tools");

    SetMenu(hwnd_, menu_bar);
}

void Window::CreateStatusBar() {
    status_bar_ = CreateWindowExW(
        0, STATUSCLASSNAMEW, nullptr,
        WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP,
        0, 0, 0, 0,
        hwnd_, reinterpret_cast<HMENU>(IDC_STATUS_BAR),
        hinstance_, nullptr);

    if (!status_bar_) return;

    INT parts[3] = { 300, 500, -1 };
    SendMessageW(status_bar_, SB_SETPARTS, 3, reinterpret_cast<LPARAM>(parts));
    SetStatus(L"Disconnected");
}

void Window::SetStatus(const std::wstring& text) {
    if (!status_bar_) return;
    SendMessageW(status_bar_, SB_SETTEXTW, 0,
                 reinterpret_cast<LPARAM>(text.c_str()));
}

// ============================================================
//  Dark title bar
// ============================================================

void Window::ApplyDarkTitleBar(HWND hwnd) {
    // DWMWA_USE_IMMERSIVE_DARK_MODE = 20 (Windows 10 2004+)
    BOOL dark = TRUE;
    DwmSetWindowAttribute(hwnd, 20, &dark, sizeof(dark));
}

// ============================================================
//  Message loop
// ============================================================

int Window::RunMessageLoop() {
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return static_cast<int>(msg.wParam);
}

// ============================================================
//  WndProc (static trampoline)
// ============================================================

LRESULT CALLBACK Window::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    Window* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = reinterpret_cast<Window*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) return self->HandleMessage(hwnd, msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT Window::HandleMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_SIZE: {
        if (status_bar_) SendMessageW(status_bar_, WM_SIZE, wp, lp);
        RECT rc{};
        GetClientRect(hwnd, &rc);
        // Subtract status bar height
        RECT sb_rc{};
        if (status_bar_) GetWindowRect(status_bar_, &sb_rc);
        UINT sb_h = sb_rc.bottom - sb_rc.top;
        UINT w = static_cast<UINT>(rc.right);
        UINT h = static_cast<UINT>(rc.bottom) > sb_h
               ? static_cast<UINT>(rc.bottom) - sb_h : 0;
        if (callbacks_.OnResize && w > 0 && h > 0) callbacks_.OnResize(w, h);
        return 0;
    }

    case WM_KEYDOWN:
        switch (wp) {
        case VK_F11:
            if (callbacks_.OnFullscreenToggle) callbacks_.OnFullscreenToggle();
            break;
        case VK_F5:
            if (callbacks_.OnReconnect) callbacks_.OnReconnect();
            break;
        case VK_ESCAPE:
            if (callbacks_.OnStop) callbacks_.OnStop();
            break;
        }
        return 0;

    case WM_SYSKEYDOWN:
        // Alt+Enter = fullscreen
        if (wp == VK_RETURN && (lp & (1 << 29))) {
            if (callbacks_.OnFullscreenToggle) callbacks_.OnFullscreenToggle();
            return 0;
        }
        break;

    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDM_FILE_EXIT:
            PostQuitMessage(0);
            break;
        case IDM_VIEW_FULLSCREEN:
            if (callbacks_.OnFullscreenToggle) callbacks_.OnFullscreenToggle();
            break;
        case IDM_TOOLS_STATS:
            stats_visible_ = !stats_visible_;
            if (callbacks_.OnStatsToggle) callbacks_.OnStatsToggle(stats_visible_);
            break;
        case IDM_TOOLS_RECONNECT:
            if (callbacks_.OnReconnect) callbacks_.OnReconnect();
            break;
        }
        return 0;

    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }

    return DefWindowProcW(hwnd, msg, wp, lp);
}
