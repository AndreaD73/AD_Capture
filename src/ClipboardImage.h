#pragma once
#include <windows.h>

// SetClipboardData(CF_BITMAP, ...) is not reliable across processes: the GDI
// handle is valid only in the process that created it, and whoever reads it
// from another program (Paint, Word, ...) may find it already dead. CF_DIB
// copies the pixels into shared memory: it is the correct way, always has
// been, to put an image on the clipboard on Windows.
bool CopyBitmapToClipboard(HWND owner, HBITMAP bitmap);
