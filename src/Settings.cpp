#define NOMINMAX
#include "Settings.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <commctrl.h>
#include <shlobj.h>
#include <windowsx.h>
#include <objidl.h>
#include <gdiplus.h>
#include "Floating.h"
#include "Log.h"
#include "Monitors.h"
#include "UiKit/AdGdiPlusKit.h"

#pragma comment(lib, "msimg32.lib")
#pragma comment(lib, "gdiplus.lib")

// Custom look: dark "fire/energy" theme with an orange accent, panels
// with a gradient border and soft glow, a title chip and custom sliders.
// There is no system title bar; the content is fully custom-drawn.
// The glow/gradient that plain GDI cannot do goes through
// AdGdiPlusKit (see src/UiKit): the primitives are generic,
// not specific to this app, so the next Win32 project
// that needs them can start from there instead of from
// scratch.
namespace {
using namespace AdUiKit;

const wchar_t kSettingsClassName[] = L"AD_Capture_Settings";
const wchar_t kSliderClassName[] = L"AD_Capture_Slider";
constexpr int kIdApply = 100;
constexpr int kIdBrowse = 101;
constexpr int kIdFolderEdit = 102;
constexpr int kIdShowCharacter = 103;
constexpr int kIdAudio = 104;
constexpr int kIdStartup = 105;
constexpr int kIdClose = 106;
constexpr int kIdIdentify = 107;
constexpr int kIdDiagnostics = 108;
constexpr int kIdShowFloating = 109;
constexpr int kIdAnimateFloating = 110;
constexpr int kIdMonitorBase = 200;
constexpr UINT_PTR kTimerSparkle = 1;
constexpr UINT kMsgBackdrop = WM_APP + 1;

HBITMAP g_backdropBmp = nullptr;   // static backdrop already drawn (see SettingsWindow::EnsureBackdrop)
HBRUSH g_backdropBrush = nullptr;  // texture brush of the same backdrop, for child controls
float g_sparkleTitleRight = 0.0f;
float g_sparkleBannerTop = 0.0f;

// Fills rc (child coordinates) with the part of the parent backdrop that
// lies under the child: checkboxes, sliders and texts are "transparent" over
// the gradient panels instead of a flat box of a different color.
void FillFromBackdrop(HWND child, HDC hdc, const RECT& rc) {
    HWND parent = GetParent(child);
    if (!g_backdropBrush && parent) SendMessageW(parent, kMsgBackdrop, 0, 0);
    if (!g_backdropBrush) {
        HBRUSH flat = CreateSolidBrush(RGB(0x1C, 0x1E, 0x25));
        FillRect(hdc, &rc, flat);
        DeleteObject(flat);
        return;
    }
    POINT origin{0, 0};
    MapWindowPoints(child, parent, &origin, 1);
    POINT old{};
    UnrealizeObject(g_backdropBrush);
    SetBrushOrgEx(hdc, -origin.x, -origin.y, &old);
    FillRect(hdc, &rc, g_backdropBrush);
    SetBrushOrgEx(hdc, old.x, old.y, nullptr);
}

void DrawSparkles(HDC hdc) {
    EnsureGdiplus();
    Gdiplus::Graphics g(hdc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    auto sparkle = [&](float cx, float cy, float radius, COLORREF color, double periodMs, double offsetMs) {
        double t = std::fmod(static_cast<double>(GetTickCount64()) + offsetMs, periodMs) / periodMs;
        double phase = 0.5 - 0.5 * std::cos(t * 6.283185307179586);
        BYTE alpha = static_cast<BYTE>(255.0 * phase);
        if (alpha < 4) return;
        float inner = radius * 0.28f;
        Gdiplus::PointF star[8];
        for (int i = 0; i < 8; ++i) {
            float a = static_cast<float>(i) * 0.7853981634f - 1.5707963268f;
            float r = (i % 2 == 0) ? radius : inner;
            star[i] = {cx + r * std::cos(a), cy + r * std::sin(a)};
        }
        Gdiplus::GraphicsPath starPath;
        starPath.AddPolygon(star, 8);
        DrawGlow(g, starPath, GColor(color, alpha), 3, 5.0f);
        Gdiplus::SolidBrush starBrush(GColor(color, alpha));
        g.FillPath(&starBrush, &starPath);
    };
    // Star1/Star2: opacity 0->1->0 in a loop, periods 2.2 s and 2.8 s, out of phase.
    sparkle(g_sparkleTitleRight - 4.0f, g_sparkleBannerTop + 10.0f, 7.0f, RGB(0xFF, 0xE9, 0xB0), 2200.0, 0.0);
    sparkle(g_sparkleTitleRight + 12.0f, g_sparkleBannerTop + 30.0f, 5.5f, RGB(0xBF, 0xF0, 0xF4), 2800.0, 700.0);
}
constexpr int kPanelWidth = 372;
constexpr int kPanelX = 16;
constexpr int kWindowWidth = kPanelWidth + 2 * kPanelX;

constexpr COLORREF kContorno = RGB(0x16, 0x17, 0x1B);
constexpr COLORREF kSfondo = RGB(0x10, 0x11, 0x17);
constexpr COLORREF kPannello = RGB(0x1C, 0x1E, 0x25);
constexpr COLORREF kAccento = RGB(0xF2, 0x70, 0x1E);
constexpr COLORREF kAccentoScuro = RGB(0xC8, 0x57, 0x0E);
constexpr COLORREF kTesto = RGB(0xEC, 0xEF, 0xF4);
constexpr COLORREF kTestoDebole = RGB(0xC2, 0xCB, 0xD8);
constexpr COLORREF kGiallo = RGB(0xFF, 0xC2, 0x4A);
constexpr COLORREF kGuancia = RGB(0x3F, 0xA9, 0xA0);
constexpr COLORREF kInchiostro = RGB(0x14, 0x15, 0x0F);

bool IsMonitorId(int id) {
    return id >= kIdMonitorBase && id < kIdMonitorBase + 64;
}

bool IsCheckboxId(int id) {
    return id == kIdShowCharacter || id == kIdAudio || id == kIdStartup || id == kIdShowFloating ||
           id == kIdAnimateFloating || IsMonitorId(id);
}

// "Filled" buttons (primary action) versus outline-only buttons (secondary).
bool IsPrimaryButtonId(int id) {
    return id == kIdApply || id == kIdBrowse || id == kIdIdentify;
}

HFONT BodyFont() {
    static HFONT font = CreateFontW(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                     OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                     DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    return font;
}

// Small label above each slider (9.5 semibold).
HFONT LabelFont() {
    static HFONT font = CreateFontW(-12, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                     OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                     DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    return font;
}

// Font of the value next to the sliders (bold,
// yellow, slightly larger than normal text).
HFONT ValueFont() {
    static HFONT font = CreateFontW(-14, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                     CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
                                     L"Segoe UI");
    return font;
}

// Checkbox text (11.5) and, smaller, the monitor rows
// (10.5): the descriptive names are long and must fit on one line.
HFONT CheckFont(bool compact) {
    static HFONT normal = CreateFontW(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                       OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                       DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    static HFONT smaller = CreateFontW(-11, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                        DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    return compact ? smaller : normal;
}

// Status bar: first line bold white, second light orange.
HFONT StatusFont(bool bold) {
    static HFONT strong = CreateFontW(-12, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                       OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                       DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    static HFONT plain = CreateFontW(-11, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                      OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                      DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    return bold ? strong : plain;
}

// Special STATIC controls are tagged this way (in their GWLP_USERDATA,
// otherwise unused for a STATIC) so the parent WM_CTLCOLORSTATIC can
// color them: yellow slider value, white/orange status bar, instead
// of the default gray.
constexpr LONG_PTR kValueLabelTag = 0x56414C31;   // "VAL1"
constexpr LONG_PTR kShortcutTextTag = 0x53484F31;   // "SHO1"
constexpr LONG_PTR kOperationTextTag = 0x4F505231;  // "OPR1"
constexpr COLORREF kStatoOperazione = RGB(0xFF, 0xA2, 0x4C);

// --- "Speech-bubble" panel: rounded box
// with a diagonal orange->yellow->teal gradient border, shaded background
// and soft glow around it, solid title chip at the top
// left in place of a label embedded in the border. ---
void DrawGroupPanel(HDC hdc, RECT rc, const std::wstring& title) {
    EnsureGdiplus();
    Gdiplus::Graphics g(hdc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);

    Gdiplus::RectF body(static_cast<float>(rc.left), static_cast<float>(rc.top),
                         static_cast<float>(rc.right - rc.left - 1), static_cast<float>(rc.bottom - rc.top - 1));
    Gdiplus::GraphicsPath path;
    MakeRoundedRectPath(path, body.X, body.Y, body.Width, body.Height, 11.0f);

    DrawGlow(g, path, GColor(kAccento, 130));

    Gdiplus::LinearGradientBrush fillBrush(
        Gdiplus::PointF(body.X, body.Y), Gdiplus::PointF(body.X + body.Width * 0.6f, body.GetBottom()),
        GColor(RGB(0x23, 0x25, 0x2D)), GColor(RGB(0x17, 0x14, 0x1A)));
    g.FillPath(&fillBrush, &path);

    Gdiplus::Color borderColors[3] = {GColor(RGB(0xF0, 0x60, 0x00)), GColor(kGiallo), GColor(kGuancia)};
    Gdiplus::REAL borderStops[3] = {0.0f, 0.42f, 1.0f};
    Gdiplus::LinearGradientBrush borderBrush(body, GColor(RGB(0xF0, 0x60, 0x00)), GColor(kGuancia),
                                              Gdiplus::LinearGradientModeForwardDiagonal);
    borderBrush.SetInterpolationColors(borderColors, borderStops, 3);
    Gdiplus::Pen borderPen(&borderBrush, 1.6f);
    g.DrawPath(&borderPen, &path);

    // Title chip: solid orange->yellow rounded rectangle with
    // bold dark text.
    // Title font: Segoe UI Black, or Semibold if missing.
    Gdiplus::FontFamily blackFamily(L"Segoe UI Black");
    Gdiplus::FontFamily plainFamily(L"Segoe UI");
    const bool hasBlack = blackFamily.IsAvailable();
    const Gdiplus::FontFamily& family = hasBlack ? blackFamily : plainFamily;
    Gdiplus::Font chipFont(&family, 11.0f, hasBlack ? Gdiplus::FontStyleRegular : Gdiplus::FontStyleBold,
                           Gdiplus::UnitPixel);
    Gdiplus::RectF chipBounds;
    g.MeasureString(title.c_str(), -1, &chipFont, Gdiplus::PointF(0, 0), &chipBounds);
    float chipW = chipBounds.Width + 16.0f;
    float chipH = 18.0f;
    Gdiplus::RectF chipRect(rc.left + 10.0f, static_cast<float>(rc.top + 6), chipW, chipH);
    Gdiplus::GraphicsPath chipPath;
    MakeRoundedRectPath(chipPath, chipRect.X, chipRect.Y, chipRect.Width, chipRect.Height, 6.0f);
    DrawGlow(g, chipPath, GColor(RGB(0xFF, 0x8A, 0x18), 200), 4, 7.0f);
    Gdiplus::LinearGradientBrush chipFill(chipRect, GColor(RGB(0xF0, 0x60, 0x00)), GColor(kGiallo),
                                           Gdiplus::LinearGradientModeHorizontal);
    g.FillPath(&chipFill, &chipPath);
    Gdiplus::SolidBrush chipText(GColor(kInchiostro));
    Gdiplus::StringFormat format;
    format.SetAlignment(Gdiplus::StringAlignmentCenter);
    format.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    g.DrawString(title.c_str(), -1, &chipFont, chipRect, &format, &chipText);

    // Energy line: each chip is extended by a thin fading line
    // up to the right edge of the panel (2 px high).
    float lineY = chipRect.Y + chipRect.Height / 2.0f;
    float lineLeft = chipRect.GetRight() + 8.0f;
    float lineRight = body.GetRight() - 12.0f;
    if (lineRight > lineLeft) {
        Gdiplus::LinearGradientBrush lineBrush(Gdiplus::PointF(lineLeft, lineY), Gdiplus::PointF(lineRight, lineY),
                                                GColor(RGB(0xF2, 0x70, 0x1E), 200), GColor(kGuancia, 0));
        Gdiplus::Color lineColors[3] = {GColor(RGB(0xF2, 0x70, 0x1E), 200), GColor(kGiallo, 100),
                                         GColor(kGuancia, 0)};
        Gdiplus::REAL lineStops[3] = {0.0f, 0.45f, 1.0f};
        lineBrush.SetInterpolationColors(lineColors, lineStops, 3);
        Gdiplus::Pen linePen(&lineBrush, 2.0f);
        g.DrawLine(&linePen, lineLeft, lineY, lineRight, lineY);
    }
}

void DrawCheckbox(HWND self, HDC hdc, RECT rc, bool checked, const std::wstring& text, bool smallText) {
    // Owner-draw buttons arrive with the background already erased to white
    // by the default BUTTON control procedure, before
    // WM_DRAWITEM reaches the window: unless the whole
    // rectangle is repainted, a white border stays around the box and the text. It is
    // filled with the panel color (not the window background): the
    // controls live inside the cards and must blend with them.
    FillFromBackdrop(self, hdc, rc);

    EnsureGdiplus();
    Gdiplus::Graphics g(hdc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);

    int boxSize = 15;
    int boxTop = rc.top + (rc.bottom - rc.top - boxSize) / 2;
    Gdiplus::RectF box(static_cast<float>(rc.left), static_cast<float>(boxTop), static_cast<float>(boxSize),
                        static_cast<float>(boxSize));
    Gdiplus::GraphicsPath boxPath;
    MakeRoundedRectPath(boxPath, box.X, box.Y, box.Width, box.Height, 4.0f);

    if (checked) {
        DrawGlow(g, boxPath, GColor(RGB(0xFF, 0x8A, 0x18), 220), 4, 8.0f);
        Gdiplus::LinearGradientBrush fill(box, GColor(RGB(0xFF, 0xD0, 0x64)), GColor(kAccentoScuro),
                                           Gdiplus::LinearGradientModeVertical);
        g.FillPath(&fill, &boxPath);
        Gdiplus::Pen border(GColor(RGB(0xFF, 0xE7, 0xA8)), 1.4f);
        g.DrawPath(&border, &boxPath);
        Gdiplus::PointF pts[3] = {{box.X + 2.8f, box.Y + 8.0f}, {box.X + 6.2f, box.Y + 11.5f},
                                   {box.X + 12.2f, box.Y + 3.5f}};
        Gdiplus::Pen check(GColor(kInchiostro), 1.9f);
        check.SetStartCap(Gdiplus::LineCapRound);
        check.SetEndCap(Gdiplus::LineCapRound);
        check.SetLineJoin(Gdiplus::LineJoinRound);
        g.DrawLines(&check, pts, 3);
    } else {
        Gdiplus::SolidBrush fill(GColor(RGB(0x0E, 0x0F, 0x14)));
        g.FillPath(&fill, &boxPath);
        Gdiplus::Pen border(GColor(RGB(0x5A, 0x62, 0x6E)), 1.4f);
        g.DrawPath(&border, &boxPath);
    }

    RECT textRect{rc.left + boxSize + 8, rc.top, rc.right, rc.bottom};
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, kTesto);
    HGDIOBJ oldFont = SelectObject(hdc, CheckFont(smallText));
    DrawTextW(hdc, text.c_str(), -1, &textRect, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_END_ELLIPSIS);
    SelectObject(hdc, oldFont);
}

// --- Buttons: primary is solid fire with a light border and glow,
// secondary is a lit outline only. Border/glow/gradient go through GDI+,
// text stays on GDI (sharper with ClearType at these sizes). ---
void DrawButton(HWND self, HDC hdc, RECT rc, const std::wstring& text, bool primary) {
    FillFromBackdrop(self, hdc, rc);

    EnsureGdiplus();
    Gdiplus::Graphics g(hdc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    // Hard "drawn" shadow 3 px to the bottom right: the button
    // body is shortened by 3 px to make room for it.
    Gdiplus::RectF body(static_cast<float>(rc.left), static_cast<float>(rc.top),
                         static_cast<float>(rc.right - rc.left - 4), static_cast<float>(rc.bottom - rc.top - 4));
    Gdiplus::GraphicsPath path;
    MakeRoundedRectPath(path, body.X, body.Y, body.Width, body.Height, 8.0f);
    Gdiplus::GraphicsPath shadowPath;
    MakeRoundedRectPath(shadowPath, body.X + 3.0f, body.Y + 3.0f, body.Width, body.Height, 8.0f);
    Gdiplus::SolidBrush shadowBrush(GColor(RGB(0x0A, 0x12, 0x20)));
    g.FillPath(&shadowBrush, &shadowPath);
    rc.right -= 3;
    rc.bottom -= 3;

    if (primary) {
        DrawGlow(g, path, GColor(RGB(0xFF, 0x8A, 0x18), 220), 5, 10.0f);
        Gdiplus::LinearGradientBrush fill(body, GColor(RGB(0xFF, 0xD0, 0x64)), GColor(RGB(0xF0, 0x60, 0x00)),
                                           Gdiplus::LinearGradientModeVertical);
        g.FillPath(&fill, &path);
        Gdiplus::Pen border(GColor(RGB(0xFF, 0xE7, 0xA8)), 1.2f);
        g.DrawPath(&border, &path);
    } else {
        DrawGlow(g, path, GColor(kAccento, 90), 3, 6.0f);
        Gdiplus::SolidBrush fill(GColor(RGB(0x1A, 0x1A, 0x20)));
        g.FillPath(&fill, &path);
        Gdiplus::Pen border(GColor(kAccento), 1.4f);
        g.DrawPath(&border, &path);
    }

    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, primary ? kInchiostro : kGiallo);
    HGDIOBJ oldFont = SelectObject(hdc, BodyFont());
    DrawTextW(hdc, text.c_str(), -1, &rc, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
    SelectObject(hdc, oldFont);
}

// --- Custom slider: a slider styled like the rest of the UI
// (dark track, orange fill, round knob), not the
// system one. ---
struct SliderData {
    double minVal;
    double maxVal;
    double value;
    HWND valueLabel;
    int kind;  // 0 = percentage, 1 = "x" multiplier, 2 = signed milliseconds
    double step;  // the value snaps to multiples of step (1 %, 0.1x, 50 ms)
};

void FormatSliderValue(SliderData* d) {
    if (!d) return;
    wchar_t buf[32];
    switch (d->kind) {
        case 0:
            swprintf_s(buf, L"%d%%", static_cast<int>(std::lround(d->value)));
            break;
        case 1:
            swprintf_s(buf, L"%.1fx", d->value);
            break;
        default:
            swprintf_s(buf, L"%+d ms", static_cast<int>(std::lround(d->value)));
            break;
    }
    if (d->valueLabel) SetWindowTextW(d->valueLabel, buf);
}

LRESULT CALLBACK SliderWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* d = reinterpret_cast<SliderData*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc;
            GetClientRect(hwnd, &rc);
            FillFromBackdrop(hwnd, hdc, rc);

            EnsureGdiplus();
            Gdiplus::Graphics g(hdc);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);

            int trackY = (rc.top + rc.bottom) / 2;
            Gdiplus::RectF track(static_cast<float>(rc.left + 7), static_cast<float>(trackY - 3),
                                  static_cast<float>(rc.right - rc.left - 14), 6.0f);
            Gdiplus::GraphicsPath trackPath;
            MakeRoundedRectPath(trackPath, track.X, track.Y, track.Width, track.Height, 3.0f);
            Gdiplus::SolidBrush trackBrush(GColor(RGB(0x0E, 0x0F, 0x14)));
            g.FillPath(&trackBrush, &trackPath);
            Gdiplus::Pen trackBorder(GColor(RGB(0x3B, 0x41, 0x4C)), 1.0f);
            g.DrawPath(&trackBorder, &trackPath);

            double t = d && d->maxVal > d->minVal ? (d->value - d->minVal) / (d->maxVal - d->minVal) : 0;
            t = std::clamp(t, 0.0, 1.0);
            float thumbX = track.X + static_cast<float>(t) * track.Width;

            if (thumbX > track.X) {
                Gdiplus::RectF fillRect(track.X, track.Y, thumbX - track.X, track.Height);
                Gdiplus::GraphicsPath fillPath;
                MakeRoundedRectPath(fillPath, fillRect.X, fillRect.Y, fillRect.Width, fillRect.Height, 3.0f);
                DrawGlow(g, fillPath, GColor(RGB(0xFF, 0x8A, 0x18), 200), 4, 8.0f);
                Gdiplus::LinearGradientBrush fillBrush(fillRect, GColor(RGB(0xF0, 0x60, 0x00)), GColor(kGiallo),
                                                        Gdiplus::LinearGradientModeHorizontal);
                g.FillPath(&fillBrush, &fillPath);
            }

            Gdiplus::RectF thumb(thumbX - 8.0f, static_cast<float>(trackY - 8), 16.0f, 16.0f);
            Gdiplus::GraphicsPath thumbPath;
            thumbPath.AddEllipse(thumb);
            DrawGlow(g, thumbPath, GColor(RGB(0xFF, 0xA0, 0x20), 230), 5, 10.0f);
            Gdiplus::LinearGradientBrush thumbFill(thumb, GColor(RGB(0xFF, 0xD0, 0x64)), GColor(kAccento),
                                                    Gdiplus::LinearGradientModeVertical);
            g.FillEllipse(&thumbFill, thumb);
            Gdiplus::Pen thumbBorder(GColor(RGB(0xFF, 0xEF, 0xC4)), 1.6f);
            g.DrawEllipse(&thumbBorder, thumb);
            Gdiplus::SolidBrush thumbCore(GColor(kContorno));
            g.FillEllipse(&thumbCore, Gdiplus::RectF(thumbX - 2.5f, static_cast<float>(trackY - 2.5f), 5.0f, 5.0f));

            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_LBUTTONDOWN:
            SetCapture(hwnd);
            [[fallthrough]];
        case WM_MOUSEMOVE: {
            if ((wParam & MK_LBUTTON) && d) {
                RECT rc;
                GetClientRect(hwnd, &rc);
                int x = GET_X_LPARAM(lParam);
                double t = std::clamp(static_cast<double>(x - (rc.left + 7)) / (rc.right - 7 - (rc.left + 7)), 0.0,
                                       1.0);
                double raw = d->minVal + t * (d->maxVal - d->minVal);
                d->value = std::clamp(std::round(raw / d->step) * d->step, d->minVal, d->maxVal);
                FormatSliderValue(d);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_LBUTTONUP:
            ReleaseCapture();
            return 0;
        case WM_NCDESTROY:
            delete d;
            return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void RegisterSliderClassOnce(HINSTANCE instance) {
    static bool done = false;
    if (done) return;
    WNDCLASSW wc{};
    wc.lpfnWndProc = SliderWndProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = kSliderClassName;
    RegisterClassW(&wc);
    done = true;
}

// Small label above (optional), then the slider with the
// yellow value on the right on the same row.
HWND CreateSliderRow(HWND parent, HINSTANCE instance, int x, int& y, int width, const wchar_t* label, double minVal,
                      double maxVal, double initial, int kind, double step, int valueWidth) {
    if (label) {
        HWND lbl = CreateWindowW(L"STATIC", label, WS_CHILD | WS_VISIBLE, x, y, width, 14, parent, nullptr,
                                  instance, nullptr);
        SendMessage(lbl, WM_SETFONT, reinterpret_cast<WPARAM>(LabelFont()), TRUE);
        y += 13;
    }
    HWND val = CreateWindowW(L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_RIGHT, x + width - valueWidth, y,
                              valueWidth, 18, parent, nullptr, instance, nullptr);
    SendMessage(val, WM_SETFONT, reinterpret_cast<WPARAM>(ValueFont()), TRUE);
    SetWindowLongPtrW(val, GWLP_USERDATA, kValueLabelTag);

    RegisterSliderClassOnce(instance);
    HWND slider = CreateWindowW(kSliderClassName, L"", WS_CHILD | WS_VISIBLE, x, y, width - valueWidth - 6, 18,
                                 parent, nullptr, instance, nullptr);
    initial = std::clamp(std::round(initial / step) * step, minVal, maxVal);
    auto* data = new SliderData{minVal, maxVal, initial, val, kind, step};
    SetWindowLongPtrW(slider, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(data));
    FormatSliderValue(data);
    y += 18;
    return slider;
}

double SliderValue(HWND slider) {
    auto* d = reinterpret_cast<SliderData*>(GetWindowLongPtrW(slider, GWLP_USERDATA));
    return d ? d->value : 0.0;
}

// --- Manga-style "DOOON!" onomatopoeia (decoration next to the buttons):
// four dark copies offset to make the outline, warm gradient fill
// with orange glow, the whole thing skewed and rotated
// (skew -11, rotate -6, origin at the right edge). rc is the
// available box: the text is anchored to its right edge. ---
void DrawBadge(HDC hdc, RECT rc) {
    EnsureGdiplus();
    Gdiplus::Graphics g(hdc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);

    Gdiplus::FontFamily blackFamily(L"Segoe UI Black");
    Gdiplus::FontFamily plainFamily(L"Segoe UI");
    const bool hasBlack = blackFamily.IsAvailable();
    const Gdiplus::FontFamily& family = hasBlack ? blackFamily : plainFamily;
    int style = (hasBlack ? Gdiplus::FontStyleRegular : Gdiplus::FontStyleBold) | Gdiplus::FontStyleItalic;

    Gdiplus::GraphicsPath textPath;
    textPath.AddString(L"DOOON!", -1, &family, style, 19.0f, Gdiplus::PointF(0, 0), nullptr);
    Gdiplus::RectF bounds;
    textPath.GetBounds(&bounds);

    // Transform origin: right edge, middle of the box height.
    g.TranslateTransform(static_cast<float>(rc.right), static_cast<float>((rc.top + rc.bottom) / 2));
    g.RotateTransform(-6.0f);
    Gdiplus::Matrix skew(1.0f, 0.0f, -0.19438f, 1.0f, 0.0f, 0.0f);  // tan(-11 degrees)
    g.MultiplyTransform(&skew, Gdiplus::MatrixOrderPrepend);
    g.TranslateTransform(-(bounds.X + bounds.Width), -(bounds.Y + bounds.Height / 2.0f));

    DrawGlow(g, textPath, GColor(RGB(0xF0, 0x60, 0x00), 255), 5, 11.0f);
    Gdiplus::SolidBrush ink(GColor(RGB(0x0B, 0x0C, 0x10)));
    for (auto [dx, dy] : {std::pair{-2.0f, -2.0f}, std::pair{2.0f, -2.0f}, std::pair{-2.0f, 2.0f},
                          std::pair{2.0f, 2.0f}}) {
        g.TranslateTransform(dx, dy, Gdiplus::MatrixOrderPrepend);
        g.FillPath(&ink, &textPath);
        g.TranslateTransform(-dx, -dy, Gdiplus::MatrixOrderPrepend);
    }
    Gdiplus::LinearGradientBrush fill(Gdiplus::PointF(0, bounds.Y), Gdiplus::PointF(0, bounds.Y + bounds.Height),
                                       GColor(RGB(0xFF, 0xF0, 0xC0)), GColor(kAccento));
    Gdiplus::Color colors[3] = {GColor(RGB(0xFF, 0xF0, 0xC0)), GColor(RGB(0xFF, 0xC2, 0x4A)), GColor(kAccento)};
    Gdiplus::REAL stops[3] = {0.0f, 0.45f, 1.0f};
    fill.SetInterpolationColors(colors, stops, 3);
    g.FillPath(&fill, &textPath);
}

// --- "Identify" button: for one second, on every monitor, a dark panel
// with the Windows number of that monitor (312x210, 112 px digits). They are
// per-pixel transparent windows, without focus and click-through. ---
const wchar_t kIdentifyClassName[] = L"AD_Capture_Identify";

LRESULT CALLBACK IdentifyWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_TIMER) {
        DestroyWindow(hwnd);
        return 0;
    }
    if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void ShowScreenNumbers(HINSTANCE instance, const std::vector<ScreenInfo>& screens) {
    static bool registered = false;
    if (!registered) {
        WNDCLASSW wc{};
        wc.lpfnWndProc = IdentifyWndProc;
        wc.hInstance = instance;
        wc.lpszClassName = kIdentifyClassName;
        RegisterClassW(&wc);
        registered = true;
    }
    EnsureGdiplus();
    constexpr int kW = 310, kH = 210;
    for (const auto& screen : screens) {
        int x = screen.bounds.left + (screen.bounds.right - screen.bounds.left - kW) / 2;
        int y = screen.bounds.top + (screen.bounds.bottom - screen.bounds.top - kH) / 2;
        HWND wnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW |
                                       WS_EX_TRANSPARENT,
                                   kIdentifyClassName, L"", WS_POPUP, x, y, kW, kH, nullptr, nullptr, instance,
                                   nullptr);
        if (!wnd) continue;

        HDC screenDc = GetDC(nullptr);
        HDC memDc = CreateCompatibleDC(screenDc);
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = kW;
        bmi.bmiHeader.biHeight = -kH;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr;
        HBITMAP dib = CreateDIBSection(screenDc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
        HGDIOBJ old = SelectObject(memDc, dib);
        {
            Gdiplus::Bitmap target(kW, kH, kW * 4, PixelFormat32bppPARGB, static_cast<BYTE*>(bits));
            Gdiplus::Graphics g(&target);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
            g.Clear(Gdiplus::Color(0, 0, 0, 0));
            Gdiplus::GraphicsPath path;
            MakeRoundedRectPath(path, 2.0f, 2.0f, kW - 4.0f, kH - 4.0f, 18.0f);
            Gdiplus::SolidBrush fill(Gdiplus::Color(205, 25, 25, 25));
            g.FillPath(&fill, &path);
            Gdiplus::Pen border(Gdiplus::Color(255, 255, 255, 255), 4.0f);
            g.DrawPath(&border, &path);
            Gdiplus::FontFamily family(L"Segoe UI");
            Gdiplus::Font font(&family, 112.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
            Gdiplus::StringFormat center;
            center.SetAlignment(Gdiplus::StringAlignmentCenter);
            center.SetLineAlignment(Gdiplus::StringAlignmentCenter);
            Gdiplus::SolidBrush white(Gdiplus::Color(255, 255, 255, 255));
            g.DrawString(screen.DeviceNumber().c_str(), -1, &font, Gdiplus::RectF(0, 0, kW, kH), &center, &white);
        }
        SIZE size{kW, kH};
        POINT src{0, 0};
        POINT pos{x, y};
        BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
        UpdateLayeredWindow(wnd, screenDc, &pos, &size, memDc, &src, 0, &blend, ULW_ALPHA);
        SelectObject(memDc, old);
        DeleteObject(dib);
        DeleteDC(memDc);
        ReleaseDC(nullptr, screenDc);

        ShowWindow(wnd, SW_SHOWNOACTIVATE);
        SetTimer(wnd, 1, 1000, nullptr);
    }
}

// Last lines of the log, for diagnostics.
std::vector<std::wstring> RecentLogLines(size_t maximum) {
    std::vector<std::wstring> lines;
    std::wifstream file{std::filesystem::path(AppConfig::ConfigDir() + L"\\log.txt")};
    std::wstring line;
    while (std::getline(file, line)) {
        lines.push_back(line);
        if (lines.size() > maximum) lines.erase(lines.begin());
    }
    return lines;
}

std::wstring WindowsVersionText() {
    using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
    OSVERSIONINFOW info{};
    info.dwOSVersionInfoSize = sizeof(info);
    if (HMODULE ntdll = GetModuleHandleW(L"ntdll.dll")) {
        if (auto fn = reinterpret_cast<RtlGetVersionFn>(GetProcAddress(ntdll, "RtlGetVersion"))) fn(&info);
    }
    wchar_t buf[64];
    swprintf_s(buf, L"Windows %lu.%lu.%lu", info.dwMajorVersion, info.dwMinorVersion, info.dwBuildNumber);
    return buf;
}

bool CopyTextToClipboard(HWND owner, const std::wstring& text) {
    if (!OpenClipboard(owner)) return false;
    EmptyClipboard();
    size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    bool ok = false;
    if (mem) {
        memcpy(GlobalLock(mem), text.c_str(), bytes);
        GlobalUnlock(mem);
        ok = SetClipboardData(CF_UNICODETEXT, mem) != nullptr;
        if (!ok) GlobalFree(mem);
    }
    CloseClipboard();
    return ok;
}

// "Start with Windows": entry in the user Run key (no
// administrator permission). Returns false if the registry refuses the write.
bool SetStartWithWindows(bool enabled) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, nullptr, 0,
                        KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS)
        return false;
    LONG result;
    if (enabled) {
        wchar_t exe[MAX_PATH];
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        std::wstring value = L"\"" + std::wstring(exe) + L"\" --avvio";
        result = RegSetValueExW(key, L"AD_Capture", 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
                                static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
    } else {
        result = RegDeleteValueW(key, L"AD_Capture");
        if (result == ERROR_FILE_NOT_FOUND) result = ERROR_SUCCESS;
    }
    RegCloseKey(key);
    return result == ERROR_SUCCESS;
}

void RegisterSettingsClass(HINSTANCE instance) {
    static bool done = false;
    if (done) return;
    WNDCLASSW wc{};
    wc.style = CS_DROPSHADOW;  // native soft shadow around the popup
    wc.lpfnWndProc = SettingsWindow::WndProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = kSettingsClassName;
    RegisterClassW(&wc);
    done = true;
}
}  // namespace

SettingsWindow::SettingsWindow(HINSTANCE instance, AppConfig& config, std::function<void()> onApply,
                               std::function<std::wstring()> shortcutStatus)
    : config_(config), onApply_(std::move(onApply)), shortcutStatus_(std::move(shortcutStatus)) {
    Create(instance);
}

void SettingsWindow::Create(HINSTANCE instance) {
    RegisterSettingsClass(instance);
    hwnd_ = CreateWindowExW(WS_EX_TOPMOST, kSettingsClassName, L"AD Capture", WS_POPUP | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT,
                             kWindowWidth, 700, nullptr, nullptr, instance, this);
    SetWindowLongPtrW(hwnd_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    HICON appIcon =
        static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(101), IMAGE_ICON, 32, 32, LR_DEFAULTCOLOR));
    if (appIcon) {
        SendMessageW(hwnd_, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(appIcon));
        SendMessageW(hwnd_, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(appIcon));
    }

    // No system title bar: the "AD Capture" banner below acts as the title
    // (drag from there) and carries its own close "x".
    closeButton_ = CreateWindowW(L"BUTTON", L"\x00D7", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, kPanelX + kPanelWidth - 38,
                                  14, 28, 28, hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdClose)), instance, nullptr);

    SetTimer(hwnd_, kTimerSparkle, 50, nullptr);
    const int inner = kPanelWidth - 24;  // usable width inside a panel
    int y = 68;

    auto checkbox = [&](const wchar_t* text, int id, int& row, bool checked, int height = 20) {
        HWND check = CreateWindowW(L"BUTTON", text, WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, kPanelX + 12, row, inner,
                                    height, hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance,
                                    nullptr);
        SetWindowLongPtrW(check, GWLP_USERDATA, checked ? 1 : 0);
        return check;
    };

    // --- Monitors: one descriptive name per row + "Identify" ---
    auto screens = EnumerateScreens();
    RECT screensPanelStart{kPanelX, y, kPanelX + kPanelWidth, 0};
    y += 24;
    for (auto& s : screens) monitorNames_.push_back(s.deviceName);
    for (size_t i = 0; i < screens.size(); ++i) {
        std::wstring label = ReadableScreenName(screens[i], screens);
        // Active default: without a valid selection ALL monitors are
        // checked, as the capture will actually use them.
        monitorChecks_.push_back(checkbox(label.c_str(), kIdMonitorBase + static_cast<int>(i), y,
                                          config_.IsSelectedAmong(screens[i].deviceName, monitorNames_), 18));
        y += 17;
    }
    // "Identify" sits on the panel title row, on the right: it does not take a whole row.
    CreateWindowW(L"BUTTON", L"Individua", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, kPanelX + kPanelWidth - 12 - 90,
                  screensPanelStart.top + 3, 90, 22, hwnd_,
                  reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdIdentify)), instance, nullptr);
    y += 3;
    screensPanelStart.bottom = y;
    panels_.emplace_back(screensPanelStart, L"Schermi");
    y += 5;

    // --- Save folder ---
    RECT folderPanelStart{kPanelX, y, kPanelX + kPanelWidth, 0};
    y += 28;
    folderEdit_ = CreateWindowW(L"EDIT", config_.saveFolder.c_str(), WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, kPanelX + 20,
                                 y + 3, kPanelWidth - 24 - 84 - 14, 17, hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdFolderEdit)),
                                 instance, nullptr);
    SendMessage(folderEdit_, WM_SETFONT, reinterpret_cast<WPARAM>(BodyFont()), TRUE);
    CreateWindowW(L"BUTTON", L"Sfoglia", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                  kPanelX + kPanelWidth - 12 - 80, y - 3, 80, 28, hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdBrowse)),
                  instance, nullptr);
    y += 25;
    folderPanelStart.bottom = y;
    panels_.emplace_back(folderPanelStart, L"Cartella di salvataggio");
    y += 5;

    // --- How much to darken the frozen monitors (+ captured sheet, startup) ---
    RECT veilPanelStart{kPanelX, y, kPanelX + kPanelWidth, 0};
    y += 24;
    veilSlider_ = CreateSliderRow(hwnd_, instance, kPanelX + 12, y, inner, nullptr, 0, 60, config_.freezeVeilPercent,
                                  0, 1, 46);
    showFloatingCheck_ = checkbox(L"Mostra l'immagine appena catturata, da trascinare dove serve", kIdShowFloating, y,
                                  config_.showFloatingCapture, 18);
    y += 17;
    animateFloatingCheck_ = checkbox(L"Fai ondeggiare l'immagine come un foglio al vento", kIdAnimateFloating, y,
                                     config_.animateFloatingCapture, 18);
    y += 17;
    startupCheck_ = checkbox(L"Avvia con Windows", kIdStartup, y, config_.startWithWindows, 18);
    y += 20;
    veilPanelStart.bottom = y;
    panels_.emplace_back(veilPanelStart, L"Quanto scurire gli schermi congelati");
    y += 5;

    // --- Launch effect ---
    RECT effectPanelStart{kPanelX, y, kPanelX + kPanelWidth, 0};
    y += 24;
    showCharacterCheck_ = checkbox(L"Mostra il personaggio che lancia la sfera", kIdShowCharacter, y,
                                   config_.showCharacter, 18);
    y += 17;
    audioCheck_ = checkbox(L"Audio dell'effetto", kIdAudio, y, config_.audioCharacter, 18);
    y += 20;
    speedSlider_ = CreateSliderRow(hwnd_, instance, kPanelX + 12, y, inner, L"Velocit\x00E0 dell'animazione", 0.3, 4.0,
                                   config_.characterSpeed, 1, 0.1, 46);
    offsetSlider_ = CreateSliderRow(hwnd_, instance, kPanelX + 12, y, inner,
                                    L"Anticipo dell'audio (a destra parte prima)", -3000, 3000, config_.audioOffsetMs,
                                    2, 50, 64);
    explosionSlider_ = CreateSliderRow(hwnd_, instance, kPanelX + 12, y, inner,
                                       L"Velocit\x00E0 dell'esplosione (a destra arriva prima)", 0.3, 4.0,
                                       config_.explosionSpeed, 1, 0.1, 46);
    sheetSizeSlider_ = CreateSliderRow(hwnd_, instance, kPanelX + 12, y, inner, L"Dimensione del foglio catturato",
                                       0.5, 2.0, config_.sheetSize, 1, 0.1, 46);
    sheetFlutterSlider_ = CreateSliderRow(hwnd_, instance, kPanelX + 12, y, inner,
                                          L"Velocit\x00E0 di svolazzamento del foglio", 0.5, 2.0,
                                          config_.sheetFlutterSpeed, 1, 0.1, 46);

    // Command row: Apply, Copy diagnostics and, on the right, the "DOOON!".
    CreateWindowW(L"BUTTON", L"Applica", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, kPanelX + 12, y, 80, 28, hwnd_,
                  reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdApply)), instance, nullptr);
    CreateWindowW(L"BUTTON", L"Copia diagnostica", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, kPanelX + 12 + 80 + 10, y,
                  138, 28, hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdDiagnostics)), instance, nullptr);
    badgeRect_ = {kPanelX + 12 + 80 + 10 + 138 + 8, y, kPanelX + kPanelWidth - 16, y + 28};
    y += 28;
    effectPanelStart.bottom = y;
    panels_.emplace_back(effectPanelStart, L"Effetto del lancio");
    y += 5;

    // --- Status bar: shortcut (bold white) and last result (orange) ---
    statusRect_ = {kPanelX, y, kPanelX + kPanelWidth, y + 56};
    shortcutShown_ = shortcutStatus_ ? shortcutStatus_() : L"";
    shortcutText_ = CreateWindowW(L"STATIC", shortcutShown_.c_str(), WS_CHILD | WS_VISIBLE, kPanelX + 24, y + 5,
                                  kPanelWidth - 36, 17, hwnd_, nullptr, instance, nullptr);
    SendMessage(shortcutText_, WM_SETFONT, reinterpret_cast<WPARAM>(StatusFont(true)), TRUE);
    SetWindowLongPtrW(shortcutText_, GWLP_USERDATA, kShortcutTextTag);
    operationText_ = CreateWindowW(L"STATIC", L"AD Capture resta in ascolto nell'area di notifica; clicca l'icona per riaprire.",
                                   WS_CHILD | WS_VISIBLE, kPanelX + 24, y + 22, kPanelWidth - 36, 32, hwnd_, nullptr,
                                   instance, nullptr);
    SendMessage(operationText_, WM_SETFONT, reinterpret_cast<WPARAM>(StatusFont(false)), TRUE);
    SetWindowLongPtrW(operationText_, GWLP_USERDATA, kOperationTextTag);
    y += 56;

    // The window is populated bottom-up with increasing y: now that
    // the real content height is known, it is resized to fit instead
    // of leaving empty space or clipping the last panel. WS_POPUP has no
    // non-client area, so client and window coincide.
    int totalHeight = y + 6;
    SetWindowPos(hwnd_, nullptr, 0, 0, kWindowWidth, totalHeight, SWP_NOMOVE | SWP_NOZORDER);
    HRGN region = CreateRoundRectRgn(0, 0, kWindowWidth + 1, totalHeight + 1, 16, 16);
    SetWindowRgn(hwnd_, region, TRUE);
    layoutDone_ = true;
}

void SettingsWindow::Show() {
    ShowWindow(hwnd_, SW_SHOW);
    SetForegroundWindow(hwnd_);
}

void SettingsWindow::SetOperationStatus(const std::wstring& text) {
    if (operationText_) SetWindowTextW(operationText_, text.c_str());
}

// Closing the window only hides it (the program keeps listening
// in the notification area): the status bar says so, or warns if there is something
// not saved with Apply.
void SettingsWindow::HideWindow() {
    SetOperationStatus(HasUnappliedChanges()
                           ? L"Modifiche non applicate: premi Applica per salvarle."
                           : L"AD Capture resta in ascolto nell'area di notifica; clicca l'icona per riaprire.");
    ShowWindow(hwnd_, SW_HIDE);
}

bool SettingsWindow::HasUnappliedChanges() const {
    auto checked = [](HWND h) { return GetWindowLongPtrW(h, GWLP_USERDATA) != 0; };
    wchar_t folder[MAX_PATH];
    GetWindowTextW(folderEdit_, folder, MAX_PATH);
    if (_wcsicmp(folder, config_.saveFolder.c_str()) != 0) return true;
    if (static_cast<int>(std::lround(SliderValue(veilSlider_))) != config_.freezeVeilPercent) return true;
    if (checked(showFloatingCheck_) != config_.showFloatingCapture) return true;
    if (checked(animateFloatingCheck_) != config_.animateFloatingCapture) return true;
    if (checked(showCharacterCheck_) != config_.showCharacter) return true;
    if (checked(audioCheck_) != config_.audioCharacter) return true;
    if (checked(startupCheck_) != config_.startWithWindows) return true;
    if (std::abs(SliderValue(speedSlider_) - config_.characterSpeed) > 0.001) return true;
    if (std::abs(SliderValue(offsetSlider_) - config_.audioOffsetMs) > 0.001) return true;
    if (std::abs(SliderValue(explosionSlider_) - config_.explosionSpeed) > 0.001) return true;
    if (std::abs(SliderValue(sheetSizeSlider_) - config_.sheetSize) > 0.001) return true;
    if (std::abs(SliderValue(sheetFlutterSlider_) - config_.sheetFlutterSpeed) > 0.001) return true;
    for (size_t i = 0; i < monitorChecks_.size(); ++i) {
        if (checked(monitorChecks_[i]) != config_.IsSelectedAmong(monitorNames_[i], monitorNames_)) return true;
    }
    return false;
}

void SettingsWindow::OnApply() {
    config_.selectedMonitors.clear();
    for (size_t i = 0; i < monitorChecks_.size(); ++i) {
        if (GetWindowLongPtrW(monitorChecks_[i], GWLP_USERDATA) != 0)
            config_.selectedMonitors.push_back(monitorNames_[i]);
    }
    wchar_t buffer[MAX_PATH];
    GetWindowTextW(folderEdit_, buffer, MAX_PATH);
    config_.saveFolder = buffer;
    config_.showFloatingCapture = GetWindowLongPtrW(showFloatingCheck_, GWLP_USERDATA) != 0;
    config_.animateFloatingCapture = GetWindowLongPtrW(animateFloatingCheck_, GWLP_USERDATA) != 0;
    config_.showCharacter = GetWindowLongPtrW(showCharacterCheck_, GWLP_USERDATA) != 0;
    config_.audioCharacter = GetWindowLongPtrW(audioCheck_, GWLP_USERDATA) != 0;
    bool wantStartup = GetWindowLongPtrW(startupCheck_, GWLP_USERDATA) != 0;
    config_.freezeVeilPercent = static_cast<int>(std::lround(SliderValue(veilSlider_)));
    config_.characterSpeed = SliderValue(speedSlider_);
    config_.audioOffsetMs = SliderValue(offsetSlider_);
    config_.explosionSpeed = SliderValue(explosionSlider_);
    config_.sheetSize = SliderValue(sheetSizeSlider_);
    config_.sheetFlutterSpeed = SliderValue(sheetFlutterSlider_);

    bool startupOk = SetStartWithWindows(wantStartup);
    config_.startWithWindows = startupOk ? wantStartup : config_.startWithWindows;
    if (!startupOk) {
        SetWindowLongPtrW(startupCheck_, GWLP_USERDATA, config_.startWithWindows ? 1 : 0);
        InvalidateRect(startupCheck_, nullptr, TRUE);
    }
    CreateDirectoryW(config_.saveFolder.c_str(), nullptr);
    config_.Save();
    SetOperationStatus(startupOk ? L"Configurazione salvata."
                                 : L"Configurazione salvata. Impossibile modificare l'avvio con Windows.");
    if (!config_.showFloatingCapture) FloatingSheet::Close();
    if (onApply_) onApply_();
}

void SettingsWindow::OnIdentify() {
    ShowScreenNumbers(reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(hwnd_, GWLP_HINSTANCE)), EnumerateScreens());
}

void SettingsWindow::OnCopyDiagnostics() {
    auto screens = EnumerateScreens();
    int selected = 0;
    for (HWND check : monitorChecks_) selected += GetWindowLongPtrW(check, GWLP_USERDATA) != 0;
    wchar_t folder[MAX_PATH];
    GetWindowTextW(folderEdit_, folder, MAX_PATH);
    DWORD attrs = GetFileAttributesW(folder);
    bool folderExists = attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY);

    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t stamp[64];
    swprintf_s(stamp, L"%04d-%02d-%02d %02d:%02d:%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);

    std::wstring report = L"AD Capture - diagnostica tecnica\r\n";
    report += std::wstring(L"Generato: ") + stamp + L"\r\n";
    report += L"Versione: C++ nativo (Win32), senza .NET\r\n";
    report += L"Sistema: " + WindowsVersionText() + L"\r\n";
    report += L"Schermi rilevati: " + std::to_wstring(screens.size()) + L"\r\n";
    report += L"Schermi scelti: " + std::to_wstring(selected) + L"\r\n";
    report += std::wstring(L"Cartella disponibile: ") + (folderExists ? L"True" : L"False") + L"\r\n";
    report += L"Scorciatoia: " + (shortcutStatus_ ? shortcutStatus_() : std::wstring()) + L"\r\n";
    for (const auto& s : screens) {
        wchar_t line[160];
        swprintf_s(line, L"Schermo: bounds=%ld,%ld,%ld,%ld; primario=%s\r\n", s.bounds.left, s.bounds.top,
                   s.bounds.right - s.bounds.left, s.bounds.bottom - s.bounds.top, s.isPrimary ? L"True" : L"False");
        report += line;
    }
    report += L"Eventi recenti:\r\n";
    for (const auto& line : RecentLogLines(100)) report += SanitizeForLog(line) + L"\r\n";

    SetOperationStatus(CopyTextToClipboard(hwnd_, report) ? L"Diagnostica tecnica copiata negli appunti."
                                                           : L"Impossibile copiare la diagnostica.");
}

void SettingsWindow::OnBrowse() {
    BROWSEINFOW bi{};
    bi.hwndOwner = hwnd_;
    bi.lpszTitle = L"Scegli la cartella di salvataggio";
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
    if (pidl) {
        wchar_t path[MAX_PATH];
        if (SHGetPathFromIDListW(pidl, path)) SetWindowTextW(folderEdit_, path);
        CoTaskMemFree(pidl);
    }
}

LRESULT CALLBACK SettingsWindow::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
    auto* self = reinterpret_cast<SettingsWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_ERASEBKGND: {
            // The background is painted by WM_PAINT in the double buffer (no flicker
            // with the star animation).
            return 1;
        }
        case WM_TIMER: {
            if (wParam == kTimerSparkle) {
                RECT area{kPanelX, 8, kPanelX + kPanelWidth, 82};
                InvalidateRect(hwnd, &area, FALSE);
                // The shortcut retries on its own: if the text changes, the status bar is updated.
                if (self && self->shortcutStatus_) {
                    std::wstring now = self->shortcutStatus_();
                    if (now != self->shortcutShown_) {
                        self->shortcutShown_ = now;
                        SetWindowTextW(self->shortcutText_, now.c_str());
                    }
                }
            }
            return 0;
        }
        case WM_DESTROY:
            KillTimer(hwnd, kTimerSparkle);
            break;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC screenDc = BeginPaint(hwnd, &ps);
            RECT client;
            GetClientRect(hwnd, &client);
            if (self) self->EnsureBackdrop();
            HDC hdc = CreateCompatibleDC(screenDc);
            HBITMAP backBmp = CreateCompatibleBitmap(screenDc, client.right, client.bottom);
            HGDIOBJ oldBmp = SelectObject(hdc, backBmp);
            if (g_backdropBmp) {
                HDC srcDc = CreateCompatibleDC(screenDc);
                HGDIOBJ oldSrc = SelectObject(srcDc, g_backdropBmp);
                BitBlt(hdc, 0, 0, client.right, client.bottom, srcDc, 0, 0, SRCCOPY);
                SelectObject(srcDc, oldSrc);
                DeleteDC(srcDc);
            }
            DrawSparkles(hdc);
            BitBlt(screenDc, ps.rcPaint.left, ps.rcPaint.top, ps.rcPaint.right - ps.rcPaint.left,
                   ps.rcPaint.bottom - ps.rcPaint.top, hdc, ps.rcPaint.left, ps.rcPaint.top, SRCCOPY);
            SelectObject(hdc, oldBmp);
            DeleteObject(backBmp);
            DeleteDC(hdc);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_CTLCOLORSTATIC: {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            HWND ctrl = reinterpret_cast<HWND>(lParam);
            LONG_PTR tag = GetWindowLongPtrW(ctrl, GWLP_USERDATA);
            SetTextColor(hdc, tag == kValueLabelTag ? kGiallo
                              : tag == kShortcutTextTag ? RGB(0xFF, 0xFF, 0xFF)
                              : tag == kOperationTextTag ? kStatoOperazione
                                                         : kTestoDebole);
            SetBkMode(hdc, TRANSPARENT);
            if (self) self->EnsureBackdrop();
            if (g_backdropBrush) {
                POINT origin{0, 0};
                MapWindowPoints(ctrl, hwnd, &origin, 1);
                UnrealizeObject(g_backdropBrush);
                SetBrushOrgEx(hdc, -origin.x, -origin.y, nullptr);
                return reinterpret_cast<INT_PTR>(g_backdropBrush);
            }
            static HBRUSH bg = CreateSolidBrush(kPannello);
            return reinterpret_cast<INT_PTR>(bg);
        }
        case kMsgBackdrop:
            if (self) self->EnsureBackdrop();
            return 0;
        case WM_CTLCOLOREDIT: {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            SetTextColor(hdc, kTesto);
            SetBkColor(hdc, RGB(0x0D, 0x0E, 0x13));
            static HBRUSH bg = CreateSolidBrush(RGB(0x0D, 0x0E, 0x13));
            return reinterpret_cast<INT_PTR>(bg);
        }
        case WM_DRAWITEM: {
            auto* dis = reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
            wchar_t text[256];
            GetWindowTextW(dis->hwndItem, text, 256);
            if (dis->CtlType == ODT_STATIC) {
                DrawGroupPanel(dis->hDC, dis->rcItem, text);
                return TRUE;
            }
            if (dis->CtlType != ODT_BUTTON) break;
            if (IsCheckboxId(static_cast<int>(dis->CtlID))) {
                bool checked = GetWindowLongPtrW(dis->hwndItem, GWLP_USERDATA) != 0;
                DrawCheckbox(dis->hwndItem, dis->hDC, dis->rcItem, checked, text,
                             IsMonitorId(static_cast<int>(dis->CtlID)));
            } else {
                DrawButton(dis->hwndItem, dis->hDC, dis->rcItem, text, IsPrimaryButtonId(static_cast<int>(dis->CtlID)));
            }
            return TRUE;
        }
        case WM_NCHITTEST: {
            if (!self) break;
            POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            ScreenToClient(hwnd, &pt);
            RECT closeRect{};
            GetWindowRect(self->closeButton_, &closeRect);
            POINT closeTL{closeRect.left, closeRect.top};
            ScreenToClient(hwnd, &closeTL);
            if (pt.y >= 8 && pt.y < 82 && pt.x < closeTL.x) return HTCAPTION;
            return HTCLIENT;
        }
        case WM_COMMAND: {
            if (!self) break;
            WORD id = LOWORD(wParam);
            HWND ctl = reinterpret_cast<HWND>(lParam);
            if (HIWORD(wParam) == BN_CLICKED && ctl && IsCheckboxId(id)) {
                bool checked = GetWindowLongPtrW(ctl, GWLP_USERDATA) != 0;
                SetWindowLongPtrW(ctl, GWLP_USERDATA, checked ? 0 : 1);
                InvalidateRect(ctl, nullptr, TRUE);
                return 0;
            }
            if (id == kIdApply) self->OnApply();
            else if (id == kIdBrowse) self->OnBrowse();
            else if (id == kIdIdentify) self->OnIdentify();
            else if (id == kIdDiagnostics) self->OnCopyDiagnostics();
            else if (id == kIdClose) self->HideWindow();
            return 0;
        }
        case WM_CLOSE:
            if (self) self->HideWindow();
            else ShowWindow(hwnd, SW_HIDE);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void SettingsWindow::RenderContent(HDC hdc, RECT client) {
    HWND hwnd = hwnd_;
    SettingsWindow* self = this;
            // Night gradient: nearly black diagonal gradient that
            // shifts to dark burgundy at the bottom, not flat black.
            EnsureGdiplus();
            {
                Gdiplus::Graphics bgG(hdc);
                Gdiplus::RectF area(0.0f, 0.0f, static_cast<float>(client.right), static_cast<float>(client.bottom));
                Gdiplus::LinearGradientBrush fill(Gdiplus::PointF(0, 0),
                                                   Gdiplus::PointF(area.Width * 0.35f, area.Height),
                                                   GColor(RGB(0x0C, 0x0D, 0x11)), GColor(RGB(0x1A, 0x11, 0x16)));
                Gdiplus::Color stops[3] = {GColor(RGB(0x0C, 0x0D, 0x11)), GColor(RGB(0x15, 0x16, 0x1C)),
                                            GColor(RGB(0x1A, 0x11, 0x16))};
                Gdiplus::REAL positions[3] = {0.0f, 0.5f, 1.0f};
                fill.SetInterpolationColors(stops, positions, 3);
                bgG.FillRectangle(&fill, area);
            }

            // "AD Capture" banner: dark box with gradient border and glow,
            // mascot in a round halo, title with layered shadow + gradient
            // fill (the only way to approach a blurred drop shadow
            // while staying on GDI+, which has no real blur).
            // Same role as a window header.
            EnsureGdiplus();
            Gdiplus::Graphics g(hdc);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);

            RECT banner{kPanelX, 8, kPanelX + kPanelWidth, 64};
            Gdiplus::RectF bannerF(static_cast<float>(banner.left), static_cast<float>(banner.top),
                                    static_cast<float>(banner.right - banner.left),
                                    static_cast<float>(banner.bottom - banner.top));
            Gdiplus::GraphicsPath bannerPath;
            MakeRoundedRectPath(bannerPath, bannerF.X, bannerF.Y, bannerF.Width, bannerF.Height, 13.0f);
            DrawGlow(g, bannerPath, GColor(RGB(0xF0, 0x60, 0x00), 160), 6, 14.0f);
            Gdiplus::LinearGradientBrush bannerFill(bannerF, GColor(RGB(0x0A, 0x0B, 0x0E)), GColor(kPannello),
                                                     Gdiplus::LinearGradientModeVertical);
            g.FillPath(&bannerFill, &bannerPath);
            Gdiplus::LinearGradientBrush bannerBorder(bannerF, GColor(RGB(0xF0, 0x60, 0x00)), GColor(kGuancia),
                                                        Gdiplus::LinearGradientModeForwardDiagonal);
            Gdiplus::Pen bannerBorderPen(&bannerBorder, 1.8f);
            g.DrawPath(&bannerBorderPen, &bannerPath);

            // Radial glow behind the mascot (glow brush + rays): a
            // PathGradientBrush centered on the icon, clipped inside the
            // banner so it does not spill over the rounded corners
            // (equivalent to clipping the banner grid).
            g.SetClip(&bannerPath);
            Gdiplus::PointF glowCenter(static_cast<float>(banner.left + 40), static_cast<float>(banner.top + 28));
            Gdiplus::GraphicsPath glowPath;
            glowPath.AddEllipse(glowCenter.X - 190.0f, glowCenter.Y - 90.0f, 380.0f, 180.0f);
            Gdiplus::PathGradientBrush glowBrush(&glowPath);
            glowBrush.SetCenterPoint(glowCenter);
            Gdiplus::Color glowCenterColor = GColor(RGB(0xF0, 0x60, 0x00), 130);
            glowBrush.SetCenterColor(glowCenterColor);
            Gdiplus::Color glowEdgeColor = GColor(RGB(0xF0, 0x60, 0x00), 0);
            INT glowCount = 1;
            glowBrush.SetSurroundColors(&glowEdgeColor, &glowCount);
            g.FillPath(&glowBrush, &glowPath);

            static HICON bannerIcon = static_cast<HICON>(LoadImageW(
                GetModuleHandle(nullptr), MAKEINTRESOURCEW(101), IMAGE_ICON, 40, 40, LR_DEFAULTCOLOR));
            int textLeft = banner.left + 16;

            // Rays bursting from behind the head (angle, length,
            // thickness, teal?); they fade toward the tip.
            struct Ray { float angle, length, thickness; bool teal; };
            static const Ray rays[] = {{-48, 330, 15, false}, {-31, 340, 8, false}, {-16, 350, 19, false},
                                       {-5, 345, 7, false},   {8, 350, 16, false},  {21, 340, 9, false},
                                       {37, 330, 17, false},  {53, 300, 8, false},  {-63, 120, 6, true},
                                       {67, 130, 5, true}};
            for (const auto& ray : rays) {
                g.TranslateTransform(glowCenter.X, glowCenter.Y);
                g.RotateTransform(ray.angle);
                Gdiplus::RectF rr(0.0f, -ray.thickness / 2.0f, ray.length, ray.thickness);
                Gdiplus::Color c0 = ray.teal ? GColor(RGB(0x70, 0xC8, 0xD0), 150) : GColor(RGB(0xF2, 0x70, 0x1E), 130);
                Gdiplus::Color c1 = ray.teal ? GColor(kGuancia, 0) : GColor(RGB(0xFF, 0xC2, 0x4A), 0);
                Gdiplus::LinearGradientBrush rayBrush(rr, c0, c1, Gdiplus::LinearGradientModeHorizontal);
                g.FillRectangle(&rayBrush, rr);
                g.ResetTransform();
            }

            if (bannerIcon) {
                Gdiplus::RectF ring(static_cast<float>(banner.left + 8), static_cast<float>(banner.top + 4), 48.0f,
                                    48.0f);
                Gdiplus::GraphicsPath ringPath;
                ringPath.AddEllipse(ring);
                DrawGlow(g, ringPath, GColor(RGB(0x70, 0xC8, 0xD0), 230), 5, 11.0f);
                Gdiplus::LinearGradientBrush ringFill(ring, GColor(RGB(0x2A, 0x2D, 0x37)), GColor(RGB(0x0A, 0x0B, 0x0E)),
                                                       Gdiplus::LinearGradientModeVertical);
                g.FillEllipse(&ringFill, ring);
                Gdiplus::Bitmap iconBmp(bannerIcon);
                Gdiplus::GraphicsPath clipPath;
                clipPath.AddEllipse(ring.X + 1.5f, ring.Y + 1.5f, ring.Width - 3.0f, ring.Height - 3.0f);
                Gdiplus::GraphicsState state = g.Save();
                g.SetClip(&clipPath, Gdiplus::CombineModeIntersect);
                g.DrawImage(&iconBmp, ring.X + 1.5f, ring.Y + 1.5f, ring.Width - 3.0f, ring.Height - 3.0f);
                g.Restore(state);
                Gdiplus::LinearGradientBrush ringPenBrush(ring, GColor(RGB(0xFF, 0xD0, 0x64)), GColor(RGB(0xF0, 0x60, 0x00)),
                                                           Gdiplus::LinearGradientModeVertical);
                Gdiplus::Pen ringBorder(&ringPenBrush, 2.6f);
                g.DrawEllipse(&ringBorder, ring);
                textLeft = banner.left + 66;
            }

            Gdiplus::FontFamily titleFamily(L"Segoe UI");
            Gdiplus::Font titleFont(&titleFamily, 25.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
            Gdiplus::PointF titleOrigin(static_cast<float>(textLeft), static_cast<float>(banner.top + 1));
            const wchar_t* title = L"AD Capture";
            // Soft orange halo around the letters (blur 18): text outline
            // with wide pens that get more and more transparent under the fill.
            // piu' trasparenti sotto il riempimento.
            {
                Gdiplus::GraphicsPath textPath;
                textPath.AddString(title, -1, &titleFamily, Gdiplus::FontStyleBold, 25.0f, titleOrigin, nullptr);
                DrawGlow(g, textPath, GColor(RGB(0xF0, 0x60, 0x00), 255), 6, 12.0f);
            }
            // Layered shadow: four dark copies slightly offset behind the
            // real text, like stacked text blocks.
            Gdiplus::SolidBrush shadowBrush(GColor(RGB(0x07, 0x08, 0x0A), 220));
            for (auto [dx, dy] : {std::pair{-1.6f, -1.6f}, std::pair{1.6f, -1.6f}, std::pair{-1.6f, 1.6f},
                                   std::pair{1.6f, 1.6f}}) {
                g.DrawString(title, -1, &titleFont, Gdiplus::PointF(titleOrigin.X + dx, titleOrigin.Y + dy),
                              &shadowBrush);
            }
            Gdiplus::RectF titleBounds;
            g.MeasureString(title, -1, &titleFont, titleOrigin, &titleBounds);
            Gdiplus::LinearGradientBrush titleFill(titleBounds, GColor(RGB(0xFF, 0xF8, 0xDE)), GColor(kAccento),
                                                    Gdiplus::LinearGradientModeVertical);
            Gdiplus::Color titleColors[3] = {GColor(RGB(0xFF, 0xF8, 0xDE)), GColor(kGiallo), GColor(RGB(0xF2, 0x70, 0x1E))};
            Gdiplus::REAL titleStops[3] = {0.0f, 0.48f, 1.0f};
            titleFill.SetInterpolationColors(titleColors, titleStops, 3);
            g.DrawString(title, -1, &titleFont, titleOrigin, &titleFill);

            g_sparkleTitleRight = titleOrigin.X + titleBounds.Width;
            g_sparkleBannerTop = static_cast<float>(banner.top);

            // Subtitle on a dark pill, like a framed text block,
            // instead of bare text on the banner gradient.
            Gdiplus::FontFamily bodyFamily(L"Segoe UI");
            Gdiplus::Font subtitleFont(&bodyFamily, 10.5f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
            const wchar_t* subtitle = L"Stamp avvia la cattura, Esc annulla.";
            Gdiplus::RectF subtitleBounds;
            g.MeasureString(subtitle, -1, &subtitleFont, Gdiplus::PointF(0, 0), &subtitleBounds);
            Gdiplus::RectF pill(static_cast<float>(textLeft), static_cast<float>(banner.top + 35),
                                 subtitleBounds.Width + 14.0f, 17.0f);
            Gdiplus::GraphicsPath pillPath;
            MakeRoundedRectPath(pillPath, pill.X, pill.Y, pill.Width, pill.Height, 5.0f);
            Gdiplus::SolidBrush pillFill(GColor(RGB(0x0A, 0x0B, 0x0E), 194));
            g.FillPath(&pillFill, &pillPath);
            Gdiplus::Pen pillBorder(GColor(kGuancia, 140), 1.0f);
            g.DrawPath(&pillBorder, &pillPath);
            Gdiplus::SolidBrush subtitleBrush(GColor(RGB(0xEA, 0xF8, 0xFA)));
            Gdiplus::StringFormat pillFormat;
            pillFormat.SetLineAlignment(Gdiplus::StringAlignmentCenter);
            pillFormat.SetAlignment(Gdiplus::StringAlignmentCenter);
            g.DrawString(subtitle, -1, &subtitleFont, pill, &pillFormat, &subtitleBrush);
            g.ResetClip();

            // Boxed panels: drawn here, not as child windows,
            // so the real controls (always above the parent drawing)
            // stay visible without managing z-order by hand.
            if (self) {
                for (auto& panel : self->panels_) DrawGroupPanel(hdc, panel.first, panel.second);

                // Frame of the folder field: rounded teal border with
                // glow (the native EDIT has no
                // rounded corners, so it is framed from the parent).
                RECT er{};
                GetWindowRect(self->folderEdit_, &er);
                POINT tl{er.left, er.top};
                POINT br{er.right, er.bottom};
                ScreenToClient(hwnd, &tl);
                ScreenToClient(hwnd, &br);
                Gdiplus::RectF frame(static_cast<float>(tl.x - 8), static_cast<float>(tl.y - 4),
                                      static_cast<float>(br.x - tl.x + 16), static_cast<float>(br.y - tl.y + 8));
                Gdiplus::GraphicsPath framePath;
                MakeRoundedRectPath(framePath, frame.X, frame.Y, frame.Width, frame.Height, 8.0f);
                Gdiplus::Graphics fg(hdc);
                fg.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
                DrawGlow(fg, framePath, GColor(kGuancia, 150), 3, 7.0f);
                Gdiplus::SolidBrush frameFill(GColor(RGB(0x0D, 0x0E, 0x13)));
                fg.FillPath(&frameFill, &framePath);
                Gdiplus::Pen framePen(GColor(kGuancia), 1.4f);
                fg.DrawPath(&framePen, &framePath);

                DrawBadge(hdc, self->badgeRect_);

                // Status bar: rounded box with an orange border and glow,
                // fire strip on the left. The
                // two texts are STATIC controls over this background.
                const RECT& sr = self->statusRect_;
                Gdiplus::RectF status(static_cast<float>(sr.left), static_cast<float>(sr.top),
                                       static_cast<float>(sr.right - sr.left - 1),
                                       static_cast<float>(sr.bottom - sr.top - 1));
                Gdiplus::GraphicsPath statusPath;
                MakeRoundedRectPath(statusPath, status.X, status.Y, status.Width, status.Height, 11.0f);
                DrawGlow(fg, statusPath, GColor(RGB(0xF0, 0x60, 0x00), 115), 4, 9.0f);
                Gdiplus::LinearGradientBrush statusFill(Gdiplus::PointF(status.X, status.Y),
                                                         Gdiplus::PointF(status.GetRight(), status.GetBottom()),
                                                         GColor(RGB(0x1B, 0x10, 0x14)), GColor(RGB(0x0C, 0x0D, 0x11)));
                fg.FillPath(&statusFill, &statusPath);
                Gdiplus::Pen statusPen(GColor(kAccento), 1.4f);
                fg.DrawPath(&statusPen, &statusPath);
                Gdiplus::RectF flame(status.X + 10.0f, status.Y + 7.0f, 4.0f, status.Height - 14.0f);
                Gdiplus::GraphicsPath flamePath;
                MakeRoundedRectPath(flamePath, flame.X, flame.Y, flame.Width, flame.Height, 2.0f);
                Gdiplus::LinearGradientBrush flameFill(flame, GColor(RGB(0xFF, 0xD0, 0x64)), GColor(RGB(0xF0, 0x60, 0x00)),
                                                        Gdiplus::LinearGradientModeVertical);
                fg.FillPath(&flameFill, &flamePath);
            }
}


void SettingsWindow::EnsureBackdrop() {
    if (g_backdropBmp || !layoutDone_) return;
    RECT client;
    GetClientRect(hwnd_, &client);
    if (client.right <= 0 || client.bottom <= 0) return;
    HDC screenDc = GetDC(hwnd_);
    HDC memDc = CreateCompatibleDC(screenDc);
    HBITMAP bmp = CreateCompatibleBitmap(screenDc, client.right, client.bottom);
    HGDIOBJ old = SelectObject(memDc, bmp);
    RenderContent(memDc, client);
    SelectObject(memDc, old);
    DeleteDC(memDc);
    ReleaseDC(hwnd_, screenDc);
    g_backdropBmp = bmp;
    g_backdropBrush = CreatePatternBrush(bmp);
}
