#pragma once
// AdGdiPlusKit - a small GDI+ helper kit: minimal primitives to give a native Win32 window
// (pure GDI) a modern look: multi-stop gradient borders, soft glow
// around shapes, ready-made panels/chips/checkboxes/sliders.
// Everything here is generic, with nothing specific to AD_Capture,
// so it can be copied into another Win32 project:
// just bring this .h + the .cpp, and link gdiplus.lib -
// already part of Windows, no library to download.
// Intended for reuse as-is.
//
// GDI+ has neither RoundRect nor DropShadowEffect/BlurRadius: the two functions
// below fill that gap. The glow is an approximation (several rings
// progressively wider and more transparent), not a real blur: it costs almost nothing and
// looks the same on screen.
#include <windows.h>
#include <gdiplus.h>

namespace AdUiKit {

// A single GDI+ startup/shutdown for the whole process. Call it (the
// return value can be ignored) before any drawing that uses this
// file; later calls are free.
inline Gdiplus::GdiplusStartupInput& EnsureGdiplus() {
    struct Session {
        ULONG_PTR token = 0;
        Gdiplus::GdiplusStartupInput input;
        Session() { Gdiplus::GdiplusStartup(&token, &input, nullptr); }
        ~Session() { Gdiplus::GdiplusShutdown(token); }
    };
    static Session session;
    return session.input;
}

// COLORREF (0x00BBGGRR, like the rest of Win32/GDI) -> Gdiplus::Color, with
// optional alpha for the semi-transparent glow tones.
inline Gdiplus::Color GColor(COLORREF c, BYTE alpha = 255) {
    return Gdiplus::Color(alpha, GetRValue(c), GetGValue(c), GetBValue(c));
}

// GDI+ has no built-in RoundRect: it is composed from four arcs. Fills
// a GraphicsPath passed by the caller instead of returning one by value:
// GraphicsPath's copy constructor is protected (it must be cloned, not
// copied), so it cannot leave a local variable via NRVO.
inline void MakeRoundedRectPath(Gdiplus::GraphicsPath& path, float x, float y, float w, float h, float r) {
    float d = r * 2;
    path.AddArc(x, y, d, d, 180, 90);
    path.AddArc(x + w - d, y, d, d, 270, 90);
    path.AddArc(x + w - d, y + h - d, d, d, 0, 90);
    path.AddArc(x, y + h - d, d, d, 90, 90);
    path.CloseFigure();
}

// Soft glow around any outline (panels, chips,
// checkboxes, slider thumb): draws the same path several times, progressively
// wider and more transparent, like a halo fading outward.
inline void DrawGlow(Gdiplus::Graphics& g, const Gdiplus::GraphicsPath& path, Gdiplus::Color color, int layers = 5,
                      float maxWidth = 9.0f) {
    for (int i = layers; i >= 1; --i) {
        float t = static_cast<float>(i) / layers;
        BYTE alpha = static_cast<BYTE>(color.GetAlpha() * (1.0f - t) * 0.55f);
        if (alpha == 0) continue;
        Gdiplus::Pen pen(Gdiplus::Color(alpha, color.GetRed(), color.GetGreen(), color.GetBlue()), t * maxWidth);
        pen.SetLineJoin(Gdiplus::LineJoinRound);
        g.DrawPath(&pen, &path);
    }
}

}  // namespace AdUiKit
