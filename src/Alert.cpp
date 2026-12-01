#include "Alert.h"
#include <windows.h>
#include <algorithm>
#include <string>
#include "Log.h"

namespace {
const wchar_t kAlertClass[] = L"AD_Capture_Avviso";
constexpr UINT_PTR kCloseTimer = 1;
constexpr UINT kVisibleMs = 8000;
constexpr int kPad = 14;
constexpr int kMaxTextWidth = 380;

HWND g_alert = nullptr;
HFONT g_fontTitle = nullptr;
HFONT g_fontText = nullptr;
std::wstring g_title;
std::wstring g_text;

void EnsureFonts() {
    if (g_fontTitle) return;
    g_fontTitle = CreateFontW(-17, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                              CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    g_fontText = CreateFontW(-15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                             CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
}

LRESULT CALLBACK AlertProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc;
            GetClientRect(hwnd, &rc);
            HBRUSH bg = CreateSolidBrush(RGB(0x22, 0x24, 0x28));
            FillRect(hdc, &rc, bg);
            DeleteObject(bg);
            // Orange border, the program's accent color.
            HBRUSH accent = CreateSolidBrush(RGB(0xF5, 0x9E, 0x0B));
            FrameRect(hdc, &rc, accent);
            RECT inner = {rc.left + 1, rc.top + 1, rc.right - 1, rc.bottom - 1};
            FrameRect(hdc, &inner, accent);
            DeleteObject(accent);

            SetBkMode(hdc, TRANSPARENT);
            RECT tr = {kPad, kPad, rc.right - kPad, rc.bottom - kPad};
            HFONT old = static_cast<HFONT>(SelectObject(hdc, g_fontTitle));
            SetTextColor(hdc, RGB(0xF5, 0x9E, 0x0B));
            RECT measure = tr;
            DrawTextW(hdc, g_title.c_str(), -1, &measure, DT_CALCRECT | DT_WORDBREAK);
            DrawTextW(hdc, g_title.c_str(), -1, &tr, DT_WORDBREAK);
            tr.top += (measure.bottom - measure.top) + 6;
            SelectObject(hdc, g_fontText);
            SetTextColor(hdc, RGB(0xF2, 0xF2, 0xF2));
            DrawTextW(hdc, g_text.c_str(), -1, &tr, DT_WORDBREAK);
            SelectObject(hdc, old);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_LBUTTONDOWN:
            LogEvent(L"avviso_schermo_chiuso motivo=clic");
            DestroyWindow(hwnd);
            return 0;
        case WM_TIMER:
            LogEvent(L"avviso_schermo_chiuso motivo=timer");
            DestroyWindow(hwnd);
            return 0;
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
        case WM_DESTROY:
            if (hwnd == g_alert) g_alert = nullptr;
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void EnsureClass() {
    static bool registered = false;
    if (registered) return;
    WNDCLASSW wc{};
    wc.lpfnWndProc = AlertProc;
    wc.hInstance = GetModuleHandle(nullptr);
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = kAlertClass;
    RegisterClassW(&wc);
    registered = true;
}
}  // namespace

void ScreenAlert::Show(const std::wstring& title, const std::wstring& text) {
    EnsureClass();
    EnsureFonts();
    if (g_alert) {
        LogEvent(L"avviso_schermo_chiuso motivo=sostituito");
        DestroyWindow(g_alert);
    }
    g_title = title;
    g_text = text;

    // Measure the text to size the window.
    HDC dc = GetDC(nullptr);
    RECT t = {0, 0, kMaxTextWidth, 0};
    RECT x = {0, 0, kMaxTextWidth, 0};
    HFONT old = static_cast<HFONT>(SelectObject(dc, g_fontTitle));
    DrawTextW(dc, title.c_str(), -1, &t, DT_CALCRECT | DT_WORDBREAK);
    SelectObject(dc, g_fontText);
    DrawTextW(dc, text.c_str(), -1, &x, DT_CALCRECT | DT_WORDBREAK);
    SelectObject(dc, old);
    ReleaseDC(nullptr, dc);
    int width = (std::max<LONG>)(t.right, x.right) + 2 * kPad;
    int height = (t.bottom - t.top) + 6 + (x.bottom - x.top) + 2 * kPad;

    // Near the cursor, but always inside the work area of the screen it is on.
    POINT p;
    GetCursorPos(&p);
    HMONITOR monitor = MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    RECT area{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    if (GetMonitorInfoW(monitor, &mi)) area = mi.rcWork;
    int left = p.x + 20;
    int top = p.y + 24;
    if (left + width > area.right) left = p.x - 20 - width;
    if (top + height > area.bottom) top = p.y - 24 - height;
    if (left < area.left) left = area.left;
    if (top < area.top) top = area.top;

    g_alert = CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, kAlertClass, L"AD Capture avviso",
                              WS_POPUP, left, top, width, height, nullptr, nullptr, GetModuleHandle(nullptr), nullptr);
    if (!g_alert) {
        LogEvent(L"avviso_schermo_non_creato errore=" + std::to_wstring(GetLastError()));
        return;
    }
    SetTimer(g_alert, kCloseTimer, kVisibleMs, nullptr);
    ShowWindow(g_alert, SW_SHOWNOACTIVATE);
    // On top of everything even if a full-screen window (the selection
    // overlay) is still alive.
    SetWindowPos(g_alert, HWND_TOPMOST, left, top, width, height, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    UpdateWindow(g_alert);
    LogEvent(L"avviso_schermo_mostrato visibile=" + std::to_wstring(IsWindowVisible(g_alert) ? 1 : 0) + L" x=" +
             std::to_wstring(left) + L" y=" + std::to_wstring(top) + L" testo=" + title);
}
