#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <dwmapi.h>
#include <commctrl.h>

#include <string>
#include <functional>
#include <atomic>

// ============================================================
//  Window – Win32 host window for AROKING MIRROR 120
// ============================================================

struct WindowCallbacks {
    std::function<void()>              OnFullscreenToggle;
    std::function<void()>              OnReconnect;
    std::function<void()>              OnStop;
    std::function<void(UINT w, UINT h)> OnResize;
    std::function<void(bool show)>     OnStatsToggle;
};

class Window {
public:
    Window();
    ~Window();

    bool Create(HINSTANCE hinstance, int show_cmd);
    void Destroy();

    HWND GetHWND() const { return hwnd_; }

    // Update status bar text
    void SetStatus(const std::wstring& text);

    void SetCallbacks(WindowCallbacks cbs) { callbacks_ = std::move(cbs); }

    // Set dark title bar (requires Windows 10 1903+)
    static void ApplyDarkTitleBar(HWND hwnd);

    // Run message loop; returns when WM_QUIT is received
    static int RunMessageLoop();

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT HandleMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

    void CreateMenuBar();
    void CreateStatusBar();

    HWND             hwnd_{ nullptr };
    HWND             status_bar_{ nullptr };
    HINSTANCE        hinstance_{ nullptr };
    WindowCallbacks  callbacks_{};
    bool             stats_visible_{ true };

    // Menu IDs
    static constexpr UINT IDM_FILE_EXIT       = 1001;
    static constexpr UINT IDM_VIEW_FULLSCREEN = 1002;
    static constexpr UINT IDM_TOOLS_STATS     = 1003;
    static constexpr UINT IDM_TOOLS_RECONNECT = 1004;

    static constexpr UINT IDC_STATUS_BAR      = 2001;

    static constexpr wchar_t kClassName[] = L"AROKING MIRROR 120";
};
