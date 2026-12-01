#pragma once
#include <windows.h>
#include <functional>
#include <string>

// Tries Stamp; if taken, uses
// Ctrl+Shift+S; and if that is taken too, retries on its own at intervals -
// the hotkey is never left dead for the whole life of the program.
class HotKeyManager {
public:
    static constexpr int Id = 1;
    static constexpr int RetryTimerId = 2;

    HotKeyManager(HWND window, std::function<void()> onPressed);
    ~HotKeyManager();

    void HandleHotKeyMessage(WPARAM id);
    void HandleTimer(WPARAM id);
    const std::wstring& Status() const { return status_; }

private:
    // Always-on watch timer (even when the hotkey is registered):
    // Stamp stays ours, but Windows does NOT deliver WM_HOTKEY while an
    // elevated window has focus and we are not elevated - this is not a defect
    // fixable from here, but it must be logged when it happens and when
    // it ends, otherwise silence cannot be told apart from a malfunction.
    static constexpr int WatchTimerId = 3;
    static constexpr UINT WatchMs = 3000;

    void RegisterBestAvailable(bool firstAttempt);
    bool TryRegister(UINT modifiers, UINT key);
    void SetStatus(const std::wstring& text);
    void CheckForegroundElevation();

    HWND window_;
    std::function<void()> onPressed_;
    bool usingFallback_ = false;
    bool registered_ = false;
    std::wstring status_;

    bool ownElevated_ = false;
    // -1 = not yet known, 0 = focus not elevated, 1 = focus elevated.
    int foregroundElevatedState_ = -1;
};
