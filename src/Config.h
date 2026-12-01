#pragma once
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00  // Windows 10+: needed by SHGetKnownFolderPath
#endif
#include <windows.h>
#include <string>
#include <vector>

// Configuration stored as plain text (key=value), not JSON: no
// third-party library to carry along just to read four numbers.
struct AppConfig {
    std::vector<std::wstring> selectedMonitors;  // device names, e.g. \\.\DISPLAY1
    std::wstring saveFolder;
    int freezeVeilPercent = 35;
    bool startWithWindows = false;
    bool showCharacter = true;
    bool audioCharacter = true;
    double characterSpeed = 1.0;
    double explosionSpeed = 1.0;  // playback speed of the explosion sound
    double sheetSize = 1.0;
    double sheetFlutterSpeed = 1.0;
    double audioOffsetMs = 250.0;
    bool showFloatingCapture = true;     // captured sheet draggable at the end of the capture
    bool animateFloatingCapture = true;  // sheet that flutters as if in the wind

    static std::wstring ConfigDir();
    static std::wstring ConfigPath();
    static std::wstring DefaultFolder();
    // How the config was read at startup: missing / empty / valid; and how many
    // damaged values were reset to default (for the session header).
    std::wstring loadState = L"assente";
    int invalidValues = 0;

    static AppConfig Load();
    void Save() const;
    bool IsSelected(const std::wstring& deviceName) const;

    // ACTIVE-DEFAULTS RULE: if no saved name matches a present
    // screen (new or empty config, or screens/drivers changed) the
    // selection is "all screens", not "none". config.ini is not
    // touched: this holds until the user presses Apply.
    bool HasSavedSelectionAmong(const std::vector<std::wstring>& presentNames) const;
    bool IsSelectedAmong(const std::wstring& deviceName, const std::vector<std::wstring>& presentNames) const;

    // Folder where the PNG can REALLY be written: the chosen one, if
    // writable; otherwise Pictures\AD_Capture, then %TEMP%\AD_Capture. The
    // file must never be lost silently (e.g. OneDrive missing).
    std::wstring WritableSaveFolder() const;
};
