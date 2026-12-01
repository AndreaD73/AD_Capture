#include "Capture.h"

namespace {
HBITMAP CreateDib(int width, int height, void** outPixels) {
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = width;
    bmi.bmiHeader.biHeight = -height;  // top-down: row 0 is the top row
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    HDC screenDc = GetDC(nullptr);
    HBITMAP bmp = CreateDIBSection(screenDc, &bmi, DIB_RGB_COLORS, outPixels, nullptr, 0);
    ReleaseDC(nullptr, screenDc);
    return bmp;
}

// BitBlt does not copy the mouse pointer: we draw it over the shot,
// at the position it has at capture time.
void DrawCursor(HDC memDc, const RECT& bounds) {
    CURSORINFO ci{};
    ci.cbSize = sizeof(ci);
    if (!GetCursorInfo(&ci) || !(ci.flags & CURSOR_SHOWING) || !ci.hCursor) return;
    ICONINFO ii{};
    if (!GetIconInfo(ci.hCursor, &ii)) return;
    int x = ci.ptScreenPos.x - static_cast<int>(ii.xHotspot) - bounds.left;
    int y = ci.ptScreenPos.y - static_cast<int>(ii.yHotspot) - bounds.top;
    if (ii.hbmMask) DeleteObject(ii.hbmMask);
    if (ii.hbmColor) DeleteObject(ii.hbmColor);
    DrawIconEx(memDc, x, y, ci.hCursor, 0, 0, 0, nullptr, DI_NORMAL);
}
}  // namespace

std::vector<FrozenShot> CaptureScreens(const std::vector<ScreenInfo>& screens) {
    std::vector<FrozenShot> shots;
    HDC screenDc = GetDC(nullptr);
    for (const auto& screen : screens) {
        int width = screen.bounds.right - screen.bounds.left;
        int height = screen.bounds.bottom - screen.bounds.top;
        if (width <= 0 || height <= 0) continue;

        FrozenShot shot;
        shot.screen = screen;
        shot.bitmap = CreateDib(width, height, &shot.pixels);
        if (!shot.bitmap) continue;

        HDC memDc = CreateCompatibleDC(screenDc);
        HBITMAP oldBmp = static_cast<HBITMAP>(SelectObject(memDc, shot.bitmap));
        // CAPTUREBLT: without it, WS_EX_LAYERED windows (e.g. overlays
        // of other programs) come out black in the shot.
        BitBlt(memDc, 0, 0, width, height, screenDc, screen.bounds.left, screen.bounds.top,
               SRCCOPY | CAPTUREBLT);
        DrawCursor(memDc, screen.bounds);
        SelectObject(memDc, oldBmp);
        DeleteDC(memDc);

        shots.push_back(shot);
    }
    ReleaseDC(nullptr, screenDc);
    return shots;
}

void FreeShots(std::vector<FrozenShot>& shots) {
    for (auto& shot : shots) {
        if (shot.bitmap) DeleteObject(shot.bitmap);
    }
    shots.clear();
}

HBITMAP ComposeSelection(const std::vector<FrozenShot>& shots, RECT selection) {
    int width = selection.right - selection.left;
    int height = selection.bottom - selection.top;
    if (width <= 0 || height <= 0) return nullptr;

    void* pixels = nullptr;
    HBITMAP result = CreateDib(width, height, &pixels);
    if (!result) return nullptr;

    HDC screenDc = GetDC(nullptr);
    HDC destDc = CreateCompatibleDC(screenDc);
    HBITMAP oldDest = static_cast<HBITMAP>(SelectObject(destDc, result));

    for (const auto& shot : shots) {
        RECT overlap;
        if (!IntersectRect(&overlap, &shot.screen.bounds, &selection)) continue;

        HDC srcDc = CreateCompatibleDC(screenDc);
        HBITMAP oldSrc = static_cast<HBITMAP>(SelectObject(srcDc, shot.bitmap));

        int srcX = overlap.left - shot.screen.bounds.left;
        int srcY = overlap.top - shot.screen.bounds.top;
        int dstX = overlap.left - selection.left;
        int dstY = overlap.top - selection.top;
        int w = overlap.right - overlap.left;
        int h = overlap.bottom - overlap.top;
        BitBlt(destDc, dstX, dstY, w, h, srcDc, srcX, srcY, SRCCOPY);

        SelectObject(srcDc, oldSrc);
        DeleteDC(srcDc);
    }

    SelectObject(destDc, oldDest);
    DeleteDC(destDc);
    ReleaseDC(nullptr, screenDc);
    return result;
}
