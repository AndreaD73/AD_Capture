#pragma once
#include <windows.h>
#include <string>
#include <vector>

struct ScreenInfo {
    std::wstring deviceName;
    RECT bounds{};
    bool isPrimary = false;

    // "\\.\DISPLAY5" -> "5" (the number Windows shows in Settings).
    std::wstring DeviceNumber() const;
};

// Sorted top to bottom and left to right.
std::vector<ScreenInfo> EnumerateScreens();

// "Schermo 3 - in alto a destra - 1920x1080 (X 3840; Y -1080)": a
// human-readable description of the screen.
std::wstring ReadableScreenName(const ScreenInfo& screen, const std::vector<ScreenInfo>& screens);
