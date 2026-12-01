#pragma once
#include <windows.h>
#include <string>

// Win32/GDI+ floating sheet: after a capture the freshly saved sheet stays
// on screen, topmost and without stealing focus. It can be dragged out as a
// file/image (OLE), sways like a sheet in the wind, and shows "Save as..."
// and "X" on mouse hover; Esc or right click closes it.
// Esc o tasto destro lo chiudono.
namespace FloatingSheet {

// Replaces any previous sheet. selection and monitorBounds are in
// screen coordinates: the sheet is created centered on the selection.
void Show(const std::wstring& filePath, RECT selection, RECT monitorBounds, bool animate, double sizeScale,
          double flutterSpeed);
void Close();

// During a new capture Esc belongs to the overlay, not to the sheet.
void SetEscapeEnabled(bool enabled);

}  // namespace FloatingSheet
