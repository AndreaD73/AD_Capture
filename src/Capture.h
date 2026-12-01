#pragma once
#include <windows.h>
#include <vector>
#include "Monitors.h"

struct FrozenShot {
    ScreenInfo screen;
    HBITMAP bitmap = nullptr;  // 32bpp top-down DIB, size = screen.bounds
    void* pixels = nullptr;    // pointer into the DIB buffer (BGRA)
};

std::vector<FrozenShot> CaptureScreens(const std::vector<ScreenInfo>& screens);
void FreeShots(std::vector<FrozenShot>& shots);

// Crops the selection (screen coordinates) out of the shots into a new
// 32bpp DIB: this is what ends up saved to file and on the clipboard.
HBITMAP ComposeSelection(const std::vector<FrozenShot>& shots, RECT selection);
