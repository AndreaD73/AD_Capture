#pragma once
#include <windows.h>
#include <functional>

class TrayIcon {
public:
    TrayIcon(HWND window, UINT callbackMessage, std::function<void()> onOpen,
              std::function<void()> onExit);
    ~TrayIcon();
    void HandleMessage(WPARAM wParam, LPARAM lParam);
    // Visible Windows notification (balloon from the icon): tells the user
    // that a capture did not start, without opening windows or stealing focus.
    bool Notify(const wchar_t* title, const wchar_t* text);
    // Periodic check: if the icon is gone (Explorer restarted, or not
    // ready yet at startup) it is re-added and logged (only on changes).
    void EnsurePresent();

private:
    bool Add(const wchar_t* motivo);
    bool added_ = false;
    HWND window_;
    UINT callbackMessage_;
    NOTIFYICONDATAW data_{};
    HICON icon_ = nullptr;
    std::function<void()> onOpen_;
    std::function<void()> onExit_;
};
