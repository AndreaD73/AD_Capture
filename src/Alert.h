#pragma once
#include <string>

// On-screen alert near the cursor, independent of Windows notifications
// (which can be off, deferred or suppressed in full screen): it is
// the last guarantee that the user SEES that a capture did not start.
// Does not steal focus (WS_EX_NOACTIVATE), stays on top of everything,
// disappears on its own after a few seconds or on click.
namespace ScreenAlert {
void Show(const std::wstring& title, const std::wstring& text);
}
