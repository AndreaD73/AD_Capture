#include "ClipboardImage.h"

bool CopyBitmapToClipboard(HWND owner, HBITMAP bitmap) {
    BITMAP info{};
    if (!GetObject(bitmap, sizeof(info), &info)) return false;
    if (info.bmBits == nullptr) return false;  // not a DIB section: nothing to read

    LONG width = info.bmWidth;
    LONG height = info.bmHeight;
    DWORD stride = static_cast<DWORD>(info.bmWidthBytes);
    DWORD imageSize = stride * static_cast<DWORD>(height);

    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, sizeof(BITMAPINFOHEADER) + imageSize);
    if (!memory) return false;

    auto* header = static_cast<BITMAPINFOHEADER*>(GlobalLock(memory));
    if (!header) {
        GlobalFree(memory);
        return false;
    }
    header->biSize = sizeof(BITMAPINFOHEADER);
    header->biWidth = width;
    header->biHeight = height;  // positive: CF_DIB wants rows bottom-up
    header->biPlanes = 1;
    header->biBitCount = 32;
    header->biCompression = BI_RGB;
    header->biSizeImage = imageSize;

    auto* dst = reinterpret_cast<BYTE*>(header) + sizeof(BITMAPINFOHEADER);
    auto* src = static_cast<BYTE*>(info.bmBits);
    // Our DIB is top-down (row 0 = top): CF_DIB wants the opposite,
    // so copy row by row reversing the order.
    for (LONG row = 0; row < height; ++row) {
        BYTE* destRow = dst + static_cast<size_t>(row) * stride;
        BYTE* srcRow = src + static_cast<size_t>(height - 1 - row) * stride;
        memcpy(destRow, srcRow, stride);
    }
    GlobalUnlock(memory);

    if (!OpenClipboard(owner)) {
        GlobalFree(memory);
        return false;
    }
    EmptyClipboard();
    // From here the memory belongs to the clipboard: it is no longer freed here,
    // not even if SetClipboardData fails (the system discards it by itself).
    bool ok = SetClipboardData(CF_DIB, memory) != nullptr;
    CloseClipboard();
    if (!ok) GlobalFree(memory);
    return ok;
}
