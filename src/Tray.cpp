#include "Tray.h"
#include <shellapi.h>
#include <string>
#include "Log.h"

namespace {
constexpr UINT_PTR kMenuOpenId = 1;
constexpr UINT_PTR kMenuExitId = 2;
}  // namespace

TrayIcon::TrayIcon(HWND window, UINT callbackMessage, std::function<void()> onOpen,
                    std::function<void()> onExit)
    : window_(window),
      callbackMessage_(callbackMessage),
      onOpen_(std::move(onOpen)),
      onExit_(std::move(onExit)) {
    icon_ = static_cast<HICON>(
        LoadImageW(GetModuleHandle(nullptr), MAKEINTRESOURCEW(101), IMAGE_ICON, 16, 16, LR_DEFAULTCOLOR));
    if (!icon_) icon_ = LoadIcon(nullptr, IDI_APPLICATION);

    data_.cbSize = sizeof(data_);
    data_.hWnd = window_;
    data_.uID = 1;
    data_.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    data_.uCallbackMessage = callbackMessage_;
    data_.hIcon = icon_;
    wcscpy_s(data_.szTip, L"AD Capture");
    Add(L"avvio");
}

TrayIcon::~TrayIcon() {
    Shell_NotifyIconW(NIM_DELETE, &data_);
    if (icon_) DestroyIcon(icon_);
}

// The outcome of every Shell_NotifyIconW call is logged: without it, from outside
// "not called", "failed" and "suppressed by Windows" cannot be told apart.
bool TrayIcon::Add(const wchar_t* motivo) {
    SetLastError(0);
    BOOL ok = Shell_NotifyIconW(NIM_ADD, &data_);
    DWORD err = ok ? 0 : GetLastError();
    added_ = ok != FALSE;
    LogEvent(std::wstring(L"icona_notifica_aggiunta motivo=") + motivo + L" ritorno=" + std::to_wstring(ok) +
             L" errore=" + std::to_wstring(err));
    return added_;
}

// Explorer restarted (or not ready yet at Windows startup): the icon
// disappears and every later balloon fails. It is re-added automatically.
void TrayIcon::EnsurePresent() {
    NOTIFYICONDATAW probe = data_;
    probe.uFlags = NIF_TIP;
    if (Shell_NotifyIconW(NIM_MODIFY, &probe)) {
        added_ = true;
        return;
    }
    // Icon missing: NIM_DELETE first to avoid duplicates, then NIM_ADD.
    Shell_NotifyIconW(NIM_DELETE, &data_);
    Add(L"icona_scomparsa_o_mai_aggiunta");
}

bool TrayIcon::Notify(const wchar_t* title, const wchar_t* text) {
    NOTIFYICONDATAW n = data_;
    n.uFlags = NIF_INFO;
    n.dwInfoFlags = NIIF_WARNING;
    wcscpy_s(n.szInfoTitle, title);
    wcscpy_s(n.szInfo, text);

    QUERY_USER_NOTIFICATION_STATE state = QUNS_ACCEPTS_NOTIFICATIONS;
    HRESULT stateHr = SHQueryUserNotificationState(&state);

    SetLastError(0);
    BOOL ok = Shell_NotifyIconW(NIM_MODIFY, &n);
    DWORD err = ok ? 0 : GetLastError();
    std::wstring retried;
    if (!ok) {
        // Icon lost: re-add it and retry once.
        if (Add(L"notifica_fallita")) {
            SetLastError(0);
            ok = Shell_NotifyIconW(NIM_MODIFY, &n);
            err = ok ? 0 : GetLastError();
            retried = L" dopo_riaggiunta=1";
        }
    }
    // user state: 1=none, 2=full screen/busy (Windows DEFERS or
    // discards balloons), 3=full-screen Direct3D, 4=presentation mode,
    // 5=accepts notifications, 6=Do Not Disturb/Focus Assist, 7=UWP app.
    LogEvent(L"fumetto_esito ritorno=" + std::to_wstring(ok) + L" errore=" + std::to_wstring(err) +
             L" stato_utente=" + std::to_wstring(static_cast<int>(state)) + L" hr_stato=" +
             std::to_wstring(static_cast<long>(stateHr)) + L" icona_aggiunta=" + std::to_wstring(added_) + retried +
             L" titolo=" + title);
    return ok != FALSE;
}

void TrayIcon::HandleMessage(WPARAM, LPARAM lParam) {
    if (lParam == WM_LBUTTONUP) {
        onOpen_();
        return;
    }
    if (lParam == WM_RBUTTONUP) {
        POINT p;
        GetCursorPos(&p);
        HMENU menu = CreatePopupMenu();
        AppendMenuW(menu, MF_STRING, kMenuOpenId, L"Apri impostazioni");
        AppendMenuW(menu, MF_STRING, kMenuExitId, L"Esci");
        SetForegroundWindow(window_);
        int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY, p.x, p.y, 0, window_, nullptr);
        DestroyMenu(menu);
        if (cmd == kMenuOpenId) onOpen_();
        else if (cmd == kMenuExitId) onExit_();
    }
}
