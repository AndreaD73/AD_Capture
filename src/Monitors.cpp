#include "Monitors.h"
#include <algorithm>
#include <cwctype>

namespace {
BOOL CALLBACK MonitorEnumProc(HMONITOR hMonitor, HDC, LPRECT, LPARAM lParam) {
    auto* screens = reinterpret_cast<std::vector<ScreenInfo>*>(lParam);
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    if (GetMonitorInfoW(hMonitor, &info)) {
        ScreenInfo screen;
        screen.deviceName = info.szDevice;
        screen.bounds = info.rcMonitor;
        screen.isPrimary = (info.dwFlags & MONITORINFOF_PRIMARY) != 0;
        screens->push_back(screen);
    }
    return TRUE;
}

std::wstring DescribePosition(const ScreenInfo& screen, const ScreenInfo& primary) {
    if (screen.isPrimary) return L"principale";

    const RECT& b = screen.bounds;
    const RECT& p = primary.bounds;
    long centerX = b.left + (b.right - b.left) / 2;
    long centerY = b.top + (b.bottom - b.top) / 2;
    long primaryCenterX = p.left + (p.right - p.left) / 2;
    std::wstring vertical = centerY < p.top ? L"in alto" : centerY > p.bottom ? L"in basso" : L"";
    std::wstring horizontal = centerX < primaryCenterX ? L"a sinistra" : centerX > primaryCenterX ? L"a destra" : L"";

    if (!vertical.empty() && !horizontal.empty()) return vertical + L" " + horizontal;
    if (!vertical.empty()) return vertical;
    if (!horizontal.empty()) return horizontal;
    return L"allineato allo schermo principale";
}
}  // namespace

std::wstring ScreenInfo::DeviceNumber() const {
    size_t end = deviceName.size();
    size_t start = end;
    while (start > 0 && std::iswdigit(deviceName[start - 1])) --start;
    return start < end ? deviceName.substr(start, end - start) : deviceName;
}

std::vector<ScreenInfo> EnumerateScreens() {
    std::vector<ScreenInfo> screens;
    EnumDisplayMonitors(nullptr, nullptr, MonitorEnumProc, reinterpret_cast<LPARAM>(&screens));
    std::sort(screens.begin(), screens.end(), [](const ScreenInfo& a, const ScreenInfo& b) {
        if (a.bounds.top != b.bounds.top) return a.bounds.top < b.bounds.top;
        return a.bounds.left < b.bounds.left;
    });
    return screens;
}

std::wstring ReadableScreenName(const ScreenInfo& screen, const std::vector<ScreenInfo>& screens) {
    const ScreenInfo* primary = &screens.front();
    for (const auto& s : screens) {
        if (s.isPrimary) primary = &s;
    }
    wchar_t tail[96];
    swprintf_s(tail, L" - %ldx%ld (X %ld; Y %ld)", screen.bounds.right - screen.bounds.left,
               screen.bounds.bottom - screen.bounds.top, screen.bounds.left, screen.bounds.top);
    return L"Schermo " + screen.DeviceNumber() + L" - " + DescribePosition(screen, *primary) + tail;
}
