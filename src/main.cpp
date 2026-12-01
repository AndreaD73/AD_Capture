#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "Alert.h"
#include "Animation.h"
#include "Capture.h"
#include "ClipboardImage.h"
#include "Config.h"
#include "Floating.h"
#include "HotKey.h"
#include "Log.h"
#include "Monitors.h"
#include "Overlay.h"
#include "PngWriter.h"
#include "Settings.h"
#include "Tray.h"

namespace {
constexpr wchar_t kMainClassName[] = L"AD_Capture_Main";
constexpr UINT WM_TRAYICON = WM_APP + 1;
constexpr UINT WM_SHOW_ALERT = WM_APP + 2;  // alert deferred until the selection window is closed
// Local\ (not Global\): enough for a single user.
constexpr wchar_t kMutexName[] = L"Local\\AD_Capture_istanza_unica";

AppConfig g_config;
constexpr UINT_PTR kTrayTimer = 99;  // periodic check that the notification icon is still present
HWND g_mainWindow = nullptr;
HotKeyManager* g_hotKey = nullptr;
TrayIcon* g_tray = nullptr;
SettingsWindow* g_settings = nullptr;
OverlaySession* g_overlay = nullptr;

std::wstring TimestampedFileName() {
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t buffer[64];
    swprintf_s(buffer, L"AD_Capture_%04d%02d%02d_%02d%02d%02d_%03d.png", t.wYear, t.wMonth, t.wDay,
               t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    return buffer;
}

void SetOperationStatus(const std::wstring& text) {
    if (g_settings) g_settings->SetOperationStatus(text);
}

// DEBUG/TEST ONLY: if %APPDATA%\AD_Capture\prova_guasto.txt exists, its first
// line (nessuno_schermo | scatti_vuoti | png_non_scritto) makes that step of
// the capture path really fail, so the alert can be seen without breaking
// real folders or screens. Without the file nothing changes.
#ifdef _DEBUG
std::wstring TestFault() {
    std::wifstream f{std::filesystem::path(AppConfig::ConfigDir() + L"\\prova_guasto.txt")};
    std::wstring line;
    if (f && std::getline(f, line)) {
        size_t a = line.find_first_not_of(L" \t\r\n\xFEFF");
        size_t b = line.find_last_not_of(L" \t\r\n");
        if (a != std::wstring::npos) return line.substr(a, b - a + 1);
    }
    return L"";
}
#else
inline std::wstring TestFault() { return L""; }
#endif

// Session header: reading the log from outside, it must be immediately clear
// WHICH version wrote the following lines, when, with which config and how
// many screens it saw.
void LogSessionHeader() {
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t date[32];
    swprintf_s(date, L"%04d-%02d-%02d", t.wYear, t.wMonth, t.wDay);
    LogEvent(std::wstring(L"=== SESSIONE versione=") + AD_CAPTURE_VERSION + L" data=" + date);
}

void LogConfigAndScreens() {
    LogEvent(L"config_letto stato=" + g_config.loadState + L" valori_corretti=" +
             std::to_wstring(g_config.invalidValues));
    auto screens = EnumerateScreens();
    std::vector<std::wstring> names;
    for (auto& s : screens) names.push_back(s.deviceName);
    std::wstring sel;
    if (screens.empty()) sel = L"nessuno_schermo_rilevato";
    else if (g_config.HasSavedSelectionAmong(names)) sel = L"valida";
    else sel = g_config.selectedMonitors.empty() ? L"vuota_uso_tutti" : L"non_corrisponde_uso_tutti";
    LogEvent(L"schermi_presenti count=" + std::to_wstring(screens.size()) + L" selezione=" + sel +
             L" cartella_salvataggio=" + (g_config.saveFolder == AppConfig::DefaultFolder() ? L"predefinita" : L"personalizzata"));
}

// Any reason why a capture does not start or is not saved must be VISIBLE:
// the status line of the Settings window is not enough, it is almost always
// hidden. Three independent signals: an on-screen alert near the cursor
// (our own, independent of Windows: this is what guarantees visibility),
// a system balloon from the tray icon (outcome logged) and a sound. None of
// them opens active windows or steals focus.
//
// The alert and balloon are NOT shown immediately: FinishCapture runs inside
// the mouse handler of the full-screen selection window, which is still alive.
// To Windows that is "full screen busy" (user state 2): the balloon was
// discarded, and the alert, created while focus was about to be given back,
// left the user with no active window. A message is posted instead: it
// arrives once the selection is closed and focus is back to its previous owner.
struct DeferredAlert {
    std::wstring title;
    std::wstring text;
};

void PostAlert(const std::wstring& title, const std::wstring& text) {
    auto* payload = new DeferredAlert{title, text};
    if (!g_mainWindow || !PostMessageW(g_mainWindow, WM_SHOW_ALERT, 0, reinterpret_cast<LPARAM>(payload))) {
        delete payload;
        ScreenAlert::Show(title, text);  // fallback: better now than never
    }
}

void ShowDeferredAlert(DeferredAlert* payload) {
    HWND before = GetForegroundWindow();
    ScreenAlert::Show(payload->title, payload->text);
    if (g_tray) g_tray->Notify(payload->title.c_str(), payload->text.c_str());
    HWND after = GetForegroundWindow();
    wchar_t b[96];
    swprintf_s(b, L"fuoco_dopo_avviso prima=0x%llX dopo=0x%llX %s", static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(before)),
               static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(after)),
               (before == after ? (before ? L"esito=ok" : L"ESITO=FUOCO_ASSENTE_nessuna_finestra_in_primo_piano") : L"ESITO=CAMBIATO"));
    LogEvent(b);
    delete payload;
}

void NotifyCaptureFailed(const wchar_t* reason) {
    SetOperationStatus(reason);
    MessageBeep(MB_ICONEXCLAMATION);
    PostAlert(L"AD Capture: cattura non riuscita", reason);
}

void FinishCapture(RECT selection, std::vector<FrozenShot> shots) {
    LogEvent(L"cattura_completata larghezza=" + std::to_wstring(selection.right - selection.left) +
             L" altezza=" + std::to_wstring(selection.bottom - selection.top));
    HBITMAP composed = ComposeSelection(shots, selection);
    FreeShots(shots);
    if (!composed) {
        LogEvent(L"composizione_fallita");
        NotifyCaptureFailed(L"Non sono riuscito a comporre l'immagine catturata.");
        return;
    }

    // The PNG must never be lost silently: if the chosen folder is not
    // writable (e.g. OneDrive not running on this PC) fall back to
    // Pictures, then to %TEMP%, and report where the file ended up.
    std::wstring folder = g_config.WritableSaveFolder();
    std::wstring path = folder + L"\\" + TimestampedFileName();
    bool pngSaved = TestFault() != L"png_non_scritto" && SaveBitmapAsPng(composed, path);
    if (!pngSaved) {
        LogEvent(L"png_non_scritto");
        NotifyCaptureFailed(L"Non sono riuscito a salvare il file PNG (l'immagine e' comunque negli appunti).");
    } else if (folder != g_config.saveFolder) {
        std::wstring info = L"La cartella scelta non e' scrivibile: il PNG e' stato salvato in " + folder;
        PostAlert(L"AD Capture: cartella di salvataggio non disponibile", info);
    }

    bool copied = CopyBitmapToClipboard(g_mainWindow, composed);
    if (!copied) LogEvent(L"appunti_falliti");
    DeleteObject(composed);
    SetOperationStatus(copied ? L"Cattura completata: immagine copiata e file PNG scritto."
                              : L"Cattura salvata nel file PNG. Gli appunti erano occupati da un altro "
                                L"programma: non e' stata copiata.");

    // The sphere launch is purely decorative: it starts after the file is already
    // saved and the sheet is already on the clipboard, never before (same rule
    // as the previous version). The draggable sheet appears only once the effect
    // is over, never in the middle of the animation.
    HMONITOR monitor = MonitorFromRect(&selection, MONITOR_DEFAULTTONEAREST);
    MONITORINFO monitorInfo{};
    monitorInfo.cbSize = sizeof(monitorInfo);
    RECT monitorRect = selection;
    if (GetMonitorInfoW(monitor, &monitorInfo)) monitorRect = monitorInfo.rcMonitor;
    auto showSheet = [path, selection, monitorRect] {
        if (g_config.showFloatingCapture) {
            FloatingSheet::Show(path, selection, monitorRect, g_config.animateFloatingCapture, g_config.sheetSize,
                                g_config.sheetFlutterSpeed);
        }
    };
    if (GetMonitorInfoW(monitor, &monitorInfo)) {
        EnergyBlast::Play(selection, monitorInfo.rcMonitor, g_config.showCharacter, g_config.characterSpeed,
                           g_config.audioCharacter, g_config.audioOffsetMs, g_config.explosionSpeed, showSheet);
    } else {
        showSheet();
    }
}

void BeginCapture() {
    LogEvent(L"cattura_avvio");
    if (g_overlay) {
        LogEvent(L"cattura_gia_in_corso");
        return;
    }
    auto screens = EnumerateScreens();
    std::vector<std::wstring> presentNames;
    for (auto& s : screens) presentNames.push_back(s.deviceName);
    // Active-defaults rule: no saved name matches a present screen
    // (new/empty config, or screens and drivers changed) => ALL
    // screens. A program that captures nothing on first launch is a defect,
    // not a missing configuration. config.ini is not touched.
    if (!screens.empty() && !g_config.HasSavedSelectionAmong(presentNames)) {
        std::wstring saved;
        for (auto& n : g_config.selectedMonitors) saved += (saved.empty() ? L"" : L";") + n;
        LogEvent(g_config.selectedMonitors.empty()
                     ? std::wstring(L"schermi_selezione_vuota_uso_tutti")
                     : L"schermi_selezione_non_corrisponde_uso_tutti salvati=" + saved);
    }
    std::vector<ScreenInfo> selected;
    for (auto& s : screens) {
        if (g_config.IsSelectedAmong(s.deviceName, presentNames)) selected.push_back(s);
    }
    if (TestFault() == L"nessuno_schermo") selected.clear();
    LogEvent(L"schermi_selezionati count=" + std::to_wstring(selected.size()));
    if (selected.empty()) {
        LogEvent(L"cattura_non_partita motivo=nessuno_schermo_rilevato");
        // (with at least one screen present we never get here: see above)
        NotifyCaptureFailed(L"Nessuno schermo rilevato da Windows.");
        return;
    }

    // Esc belongs to the capture overlay, not to the previous capture's sheet.
    FloatingSheet::SetEscapeEnabled(false);
    auto shots = CaptureScreens(selected);
    if (TestFault() == L"scatti_vuoti") FreeShots(shots);
    if (shots.empty()) {
        // Without shots the session would have no windows and would stay "in progress"
        // forever, silently blocking every later capture.
        LogEvent(L"cattura_non_partita motivo=scatti_vuoti");
        FloatingSheet::SetEscapeEnabled(true);
        NotifyCaptureFailed(L"Non sono riuscito a fotografare lo schermo.");
        return;
    }
    // Lightweight copy (GDI handles, not pixels): one copy stays with
    // OverlaySession for drawing, the other is used to compose the final
    // result when the session closes. Freed only once.
    auto shotsForCompose = shots;

    g_overlay = new OverlaySession(
        std::move(shots), g_config.freezeVeilPercent,
        [shotsForCompose](RECT selection) mutable {
            FinishCapture(selection, std::move(shotsForCompose));
            OverlaySession* toDelete = g_overlay;
            g_overlay = nullptr;
            delete toDelete;
            FloatingSheet::SetEscapeEnabled(true);
        },
        [shotsForCompose]() mutable {
            FreeShots(shotsForCompose);
            OverlaySession* toDelete = g_overlay;
            g_overlay = nullptr;
            delete toDelete;
            FloatingSheet::SetEscapeEnabled(true);
        });
}

void OpenSettings() {
    if (!g_settings) {
        g_settings = new SettingsWindow(GetModuleHandle(nullptr), g_config, [] {}, [] {
            return g_hotKey ? g_hotKey->Status() : std::wstring(L"Scorciatoia non disponibile.");
        });
    }
    g_settings->Show();
}

LRESULT CALLBACK MainWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_HOTKEY:
            if (g_hotKey) g_hotKey->HandleHotKeyMessage(wParam);
            return 0;
        case WM_TIMER:
            // A message-only window does not receive TaskbarCreated: if Explorer
            // restarts (or was not ready at startup) the icon disappears and every
            // balloon fails silently. So it is checked at intervals.
            if (wParam == kTrayTimer) {
                if (g_tray) g_tray->EnsurePresent();
                return 0;
            }
            if (g_hotKey) g_hotKey->HandleTimer(wParam);
            return 0;
        case WM_TRAYICON:
            if (g_tray) g_tray->HandleMessage(wParam, lParam);
            return 0;
        case WM_SHOW_ALERT:
            ShowDeferredAlert(reinterpret_cast<DeferredAlert*>(lParam));
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}
}  // namespace

#ifdef _DEBUG
// Debug/test only: "AD_Capture.exe --mostra-foglio file.png" immediately opens the
// draggable sheet on that file, at the center of the primary screen, without
// needing a capture (and without synthetic keystrokes on the user's computer).
void ShowSheetForTest() {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv && argc >= 3 && std::wstring(argv[1]) == L"--mostra-foglio") {
        RECT screen{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
        RECT selection{screen.right / 2 - 200, screen.bottom / 2 - 150, screen.right / 2 + 200,
                       screen.bottom / 2 + 150};
        FloatingSheet::Show(argv[2], selection, screen, g_config.animateFloatingCapture, g_config.sheetSize,
                            g_config.sheetFlutterSpeed);
    }
    // "--suono file.wav velocita anticipoMs": writes the sound as the effect
    // would play it, to measure its duration without listening.
    if (argv && argc >= 5 && std::wstring(argv[1]) == L"--suono") {
        EnergyBlast::WriteSoundForTest(argv[2], _wtof(argv[3]), _wtof(argv[4]));
    }
    // "--prova-cattura file.png": same thing, but the file is produced by a real
    // capture of the primary screen (tests Capture + PngWriter).
    if (argv && argc >= 3 && std::wstring(argv[1]) == L"--prova-cattura") {
        std::vector<ScreenInfo> primary;
        for (auto& s : EnumerateScreens()) {
            if (s.isPrimary) primary.push_back(s);
        }
        if (!primary.empty()) {
            RECT screen = primary[0].bounds;
            int cx = (screen.left + screen.right) / 2, cy = (screen.top + screen.bottom) / 2;
            RECT selection{cx - 300, cy - 200, cx + 300, cy + 200};
            auto shots = CaptureScreens(primary);
            if (HBITMAP composed = ComposeSelection(shots, selection)) {
                SaveBitmapAsPng(composed, argv[2]);
                DeleteObject(composed);
                FloatingSheet::Show(argv[2], selection, screen, g_config.animateFloatingCapture, g_config.sheetSize,
                                    g_config.sheetFlutterSpeed);
            }
            FreeShots(shots);
        }
    }
    if (argv) LocalFree(argv);
}
#else
inline void ShowSheetForTest() {}
#endif

// If "Start with Windows" is already on, the registry holds the old entry, without
// --avvio: it is rewritten once, so that at the next logon only the icon shows.
void AggiornaAvvioAutomatico() {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0,
                      KEY_SET_VALUE, &key) != ERROR_SUCCESS)
        return;
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring value = L"\"" + std::wstring(exe) + L"\" --avvio";
    RegSetValueExW(key, L"AD_Capture", 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
                   static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(key);
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, LPWSTR cmdLine, int) {
    const bool avvioAutomatico = cmdLine && wcsstr(cmdLine, L"--avvio") != nullptr;
    HANDLE mutex = CreateMutexW(nullptr, TRUE, kMutexName);
    bool alreadyRunning = mutex != nullptr && GetLastError() == ERROR_ALREADY_EXISTS;
    if (alreadyRunning) {
        // Another instance is already running: ask it to open its settings
        // (one program at a time) and exit. FindWindowEx with HWND_MESSAGE because
        // the main window is invisible (message-only).
        // finestra principale e' invisibile (solo per messaggi).
        HWND existing = FindWindowExW(HWND_MESSAGE, nullptr, kMainClassName, nullptr);
        if (existing) PostMessage(existing, WM_TRAYICON, 0, WM_LBUTTONUP);
        if (mutex) CloseHandle(mutex);
        return 0;
    }

    OleInitialize(nullptr);  // needed for dragging the sheet (DoDragDrop); also starts COM
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&icc);

    LogSessionHeader();
    g_config = AppConfig::Load();
    LogConfigAndScreens();

    WNDCLASSW wc{};
    wc.lpfnWndProc = MainWndProc;
    wc.hInstance = instance;
    wc.lpszClassName = kMainClassName;
    RegisterClassW(&wc);
    g_mainWindow = CreateWindowW(kMainClassName, L"AD Capture", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr,
                                  instance, nullptr);

    g_hotKey = new HotKeyManager(g_mainWindow, BeginCapture);
    g_tray = new TrayIcon(g_mainWindow, WM_TRAYICON, OpenSettings, [] { PostQuitMessage(0); });
    SetTimer(g_mainWindow, kTrayTimer, 10000, nullptr);
    if (g_config.startWithWindows) AggiornaAvvioAutomatico();
    // The app ALWAYS starts in the notification area only, even when launched
    // by hand or after an update. The window opens only by clicking the icon
    // (OpenSettings is its command).
    (void)avvioAutomatico;
    ShowSheetForTest();

    MSG msg;
    while (GetMessage(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }

    FloatingSheet::Close();
    delete g_settings;
    delete g_tray;
    delete g_hotKey;
    if (mutex) {
        ReleaseMutex(mutex);
        CloseHandle(mutex);
    }
    OleUninitialize();
    return 0;
}
