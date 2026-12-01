#include "HotKey.h"
#include "Log.h"

namespace {
constexpr UINT VkSnapshot = VK_SNAPSHOT;
constexpr UINT VkS = 'S';
constexpr UINT RetryMs = 2000;

bool ProcessIsElevated(HANDLE process, bool& out) {
    HANDLE token = nullptr;
    if (!OpenProcessToken(process, TOKEN_QUERY, &token)) return false;
    TOKEN_ELEVATION elevation{};
    DWORD size = sizeof(elevation);
    bool ok = GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size) != 0;
    if (ok) out = elevation.TokenIsElevated != 0;
    CloseHandle(token);
    return ok;
}
}  // namespace

HotKeyManager::HotKeyManager(HWND window, std::function<void()> onPressed)
    : window_(window), onPressed_(std::move(onPressed)) {
    ProcessIsElevated(GetCurrentProcess(), ownElevated_);
    RegisterBestAvailable(true);
    // Always active, regardless of the hotkey state: it is the only
    // way to notice (and log) that the key does not arrive because
    // focus is on an elevated window, not because we lost it.
    SetTimer(window_, WatchTimerId, WatchMs, nullptr);
}

HotKeyManager::~HotKeyManager() {
    KillTimer(window_, RetryTimerId);
    KillTimer(window_, WatchTimerId);
    if (registered_) UnregisterHotKey(window_, Id);
}

bool HotKeyManager::TryRegister(UINT modifiers, UINT key) {
    registered_ = RegisterHotKey(window_, Id, modifiers, key) != 0;
    return registered_;
}

void HotKeyManager::RegisterBestAvailable(bool firstAttempt) {
    if (usingFallback_) {
        UnregisterHotKey(window_, Id);
        registered_ = false;
        if (TryRegister(0, VkSnapshot)) {
            usingFallback_ = false;
            KillTimer(window_, RetryTimerId);
            SetStatus(L"Scorciatoia attiva: Stamp");
            LogEvent(L"scorciatoia_ripristinata_stamp");
            return;
        }
        registered_ = TryRegister(MOD_CONTROL | MOD_SHIFT, VkS);
        if (!registered_) {
            SetStatus(L"Stamp e Ctrl+Shift+S sono occupate da un altro programma: riprovo da solo");
            LogEvent(L"scorciatoia_persa_totalmente");
        }
        SetTimer(window_, RetryTimerId, RetryMs, nullptr);
        return;
    }

    if (TryRegister(0, VkSnapshot)) {
        KillTimer(window_, RetryTimerId);
        SetStatus(L"Scorciatoia attiva: Stamp");
        LogEvent(L"scorciatoia_registrata_stamp");
        return;
    }

    if (TryRegister(MOD_CONTROL | MOD_SHIFT, VkS)) {
        usingFallback_ = true;
        SetStatus(L"Stamp e' occupata da un altro programma: uso Ctrl+Shift+S (riprovo Stamp da solo)");
        LogEvent(L"scorciatoia_fallback_ctrl_shift_s");
        SetTimer(window_, RetryTimerId, RetryMs, nullptr);
        return;
    }

    SetStatus(L"Stamp e Ctrl+Shift+S sono occupate da un altro programma: riprovo da solo");
    LogEvent(L"scorciatoia_fallita_registrazione");
    if (firstAttempt) { /* no extra event: the state is enough */ }
    SetTimer(window_, RetryTimerId, RetryMs, nullptr);
}

void HotKeyManager::HandleHotKeyMessage(WPARAM id) {
    if (static_cast<int>(id) == Id) {
        LogEvent(L"scorciatoia_ricevuta");
        onPressed_();
    }
}

void HotKeyManager::HandleTimer(WPARAM id) {
    if (static_cast<int>(id) == RetryTimerId) RegisterBestAvailable(false);
    if (static_cast<int>(id) == WatchTimerId) CheckForegroundElevation();
}

void HotKeyManager::SetStatus(const std::wstring& text) {
    status_ = text;
}

void HotKeyManager::CheckForegroundElevation() {
    // If we are already elevated ourselves, the UIPI barrier does not apply.
    if (ownElevated_) return;

    HWND fg = GetForegroundWindow();
    if (!fg) return;

    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    if (pid == 0) return;

    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return;  // often a protected system process: inconclusive, nothing is logged

    bool elevated = false;
    bool ok = ProcessIsElevated(process, elevated);
    CloseHandle(process);
    if (!ok) return;

    int newState = elevated ? 1 : 0;
    if (newState == foregroundElevatedState_) return;  // no change: nothing to log

    if (newState == 1) {
        LogEvent(L"finestra_elevata_in_primo_piano: Stamp resta registrata ma Windows puo' non "
                 L"consegnarla finche' il fuoco resta su una finestra amministratore");
    } else if (foregroundElevatedState_ == 1) {
        LogEvent(L"finestra_elevata_terminata");
    }
    foregroundElevatedState_ = newState;
}
