#define NOMINMAX
#include "Floating.h"
#include <algorithm>
#include <cmath>
#include <commdlg.h>
#include <filesystem>
#include <atomic>
#include <functional>
#include <objidl.h>
#include <ole2.h>
#include <shlobj.h>
#include <thread>
#include <vector>
#include <gdiplus.h>
#include "Log.h"
#include "UiKit/AdGdiPlusKit.h"

#pragma comment(lib, "comdlg32.lib")
// The project builds with /O1 (small): the wave computation is the
// bottleneck here, so speed is requested for this file.
#pragma optimize("t", on)

// Layout and animation constants.
namespace {
using namespace AdUiKit;

const wchar_t kClassName[] = L"AD_Capture_Sheet";
constexpr int kEscapeHotKeyId = 0x0AC1;
constexpr UINT_PTR kTimerAnimation = 1;
constexpr UINT kMsgFramesReady = WM_APP + 1;
constexpr UINT_PTR kTimerDrag = 2;
constexpr int kMargin = 8;  // space around the sheet for the shadow
constexpr double kBasePeriodSeconds = 2.20;
constexpr double kWaveLengthWidthRatio = 0.75;
constexpr double kVerticalAmplitudeHeightRatio = 0.035;
constexpr double kHorizontalAmplitudeWidthRatio = 0.012;
constexpr double kLightIntensity = 0.14;
constexpr int kFrameCount = 24;
constexpr double kHoverAmplitudeMultiplier = 1.60;
constexpr int kWaveSafetyPixels = 4;
constexpr double kSlowFrameMs = 40.0;  // above this threshold, three times in a row, the wave is switched off
constexpr int kMaxSlowFrames = 3;
constexpr double kPi = 3.14159265358979323846;

using Pixels = std::vector<uint32_t>;  // premultiplied BGRA, 0xAARRGGBB

// Box blur on an alpha mask (soft shadow of the sheet).
void BoxBlur(std::vector<uint8_t>& mask, int w, int h, int r) {
    if (r <= 0 || w <= 0 || h <= 0) return;
    std::vector<uint8_t> tmp(mask.size());
    const int div = 2 * r + 1;
    for (int y = 0; y < h; ++y) {
        const uint8_t* row = &mask[static_cast<size_t>(y) * w];
        uint8_t* out = &tmp[static_cast<size_t>(y) * w];
        int sum = 0;
        for (int x = 0; x <= r && x < w; ++x) sum += row[x];
        for (int x = 0; x < w; ++x) {
            out[x] = static_cast<uint8_t>(sum / div);
            int add = x + r + 1, sub = x - r;
            if (add < w) sum += row[add];
            if (sub >= 0) sum -= row[sub];
        }
    }
    for (int x = 0; x < w; ++x) {
        int sum = 0;
        for (int y = 0; y <= r && y < h; ++y) sum += tmp[static_cast<size_t>(y) * w + x];
        for (int y = 0; y < h; ++y) {
            mask[static_cast<size_t>(y) * w + x] = static_cast<uint8_t>(sum / div);
            int add = y + r + 1, sub = y - r;
            if (add < h) sum += tmp[static_cast<size_t>(add) * w + x];
            if (sub >= 0) sum -= tmp[static_cast<size_t>(sub) * w + x];
        }
    }
}

// --- Drag data: file (CF_HDROP), image (CF_DIB), path as text. ---
class DragData : public IDataObject {
public:
    explicit DragData(std::wstring path) : path_(std::move(path)) {}

    STDMETHODIMP QueryInterface(REFIID riid, void** out) override {
        if (riid == IID_IUnknown || riid == IID_IDataObject) {
            *out = static_cast<IDataObject*>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return ++refs_; }
    STDMETHODIMP_(ULONG) Release() override {
        ULONG r = --refs_;
        if (r == 0) delete this;
        return r;
    }

    STDMETHODIMP GetData(FORMATETC* fmt, STGMEDIUM* medium) override {
        if (!fmt || !medium) return E_INVALIDARG;
        if (!(fmt->tymed & TYMED_HGLOBAL)) return DV_E_TYMED;
        HGLOBAL h = nullptr;
        if (fmt->cfFormat == CF_HDROP) h = BuildDropFiles();
        else if (fmt->cfFormat == CF_DIB) h = BuildDib();
        else if (fmt->cfFormat == CF_UNICODETEXT) h = BuildText();
        else return DV_E_FORMATETC;
        if (!h) return E_OUTOFMEMORY;
        medium->tymed = TYMED_HGLOBAL;
        medium->hGlobal = h;
        medium->pUnkForRelease = nullptr;
        return S_OK;
    }
    STDMETHODIMP GetDataHere(FORMATETC*, STGMEDIUM*) override { return E_NOTIMPL; }
    STDMETHODIMP QueryGetData(FORMATETC* fmt) override {
        if (!fmt) return E_INVALIDARG;
        if (!(fmt->tymed & TYMED_HGLOBAL)) return DV_E_TYMED;
        if (fmt->cfFormat == CF_HDROP || fmt->cfFormat == CF_DIB || fmt->cfFormat == CF_UNICODETEXT) return S_OK;
        return DV_E_FORMATETC;
    }
    STDMETHODIMP GetCanonicalFormatEtc(FORMATETC*, FORMATETC* out) override {
        out->ptd = nullptr;
        return DATA_S_SAMEFORMATETC;
    }
    STDMETHODIMP SetData(FORMATETC*, STGMEDIUM*, BOOL) override { return E_NOTIMPL; }
    STDMETHODIMP EnumFormatEtc(DWORD direction, IEnumFORMATETC** out) override {
        if (direction != DATADIR_GET) return E_NOTIMPL;
        FORMATETC formats[3] = {
            {CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL},
            {CF_DIB, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL},
            {CF_UNICODETEXT, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL},
        };
        return SHCreateStdEnumFmtEtc(3, formats, out);
    }
    STDMETHODIMP DAdvise(FORMATETC*, DWORD, IAdviseSink*, DWORD*) override { return OLE_E_ADVISENOTSUPPORTED; }
    STDMETHODIMP DUnadvise(DWORD) override { return OLE_E_ADVISENOTSUPPORTED; }
    STDMETHODIMP EnumDAdvise(IEnumSTATDATA**) override { return OLE_E_ADVISENOTSUPPORTED; }

private:
    HGLOBAL BuildDropFiles() {
        size_t chars = path_.size() + 2;  // path + two terminators
        size_t bytes = sizeof(DROPFILES) + chars * sizeof(wchar_t);
        HGLOBAL h = GlobalAlloc(GHND, bytes);
        if (!h) return nullptr;
        auto* drop = static_cast<DROPFILES*>(GlobalLock(h));
        drop->pFiles = sizeof(DROPFILES);
        drop->fWide = TRUE;
        wchar_t* dst = reinterpret_cast<wchar_t*>(reinterpret_cast<BYTE*>(drop) + sizeof(DROPFILES));
        memcpy(dst, path_.c_str(), path_.size() * sizeof(wchar_t));
        GlobalUnlock(h);
        return h;
    }

    HGLOBAL BuildText() {
        size_t bytes = (path_.size() + 1) * sizeof(wchar_t);
        HGLOBAL h = GlobalAlloc(GHND, bytes);
        if (!h) return nullptr;
        memcpy(GlobalLock(h), path_.c_str(), bytes);
        GlobalUnlock(h);
        return h;
    }

    // 32-bit DIB, from the original file at full resolution (not from the preview).
    HGLOBAL BuildDib() {
        EnsureGdiplus();
        Gdiplus::Bitmap src(path_.c_str());
        if (src.GetLastStatus() != Gdiplus::Ok) return nullptr;
        UINT w = src.GetWidth(), h = src.GetHeight();
        Gdiplus::BitmapData data;
        Gdiplus::Rect all(0, 0, static_cast<INT>(w), static_cast<INT>(h));
        if (src.LockBits(&all, Gdiplus::ImageLockModeRead, PixelFormat32bppRGB, &data) != Gdiplus::Ok) return nullptr;
        size_t bytes = sizeof(BITMAPINFOHEADER) + static_cast<size_t>(w) * h * 4;
        HGLOBAL mem = GlobalAlloc(GHND, bytes);
        if (mem) {
            auto* bih = static_cast<BITMAPINFOHEADER*>(GlobalLock(mem));
            bih->biSize = sizeof(BITMAPINFOHEADER);
            bih->biWidth = static_cast<LONG>(w);
            bih->biHeight = static_cast<LONG>(h);  // positive: rows bottom-up
            bih->biPlanes = 1;
            bih->biBitCount = 32;
            bih->biCompression = BI_RGB;
            bih->biSizeImage = w * h * 4;
            auto* dst = reinterpret_cast<BYTE*>(bih + 1);
            for (UINT y = 0; y < h; ++y) {
                const BYTE* row = static_cast<const BYTE*>(data.Scan0) + static_cast<ptrdiff_t>(y) * data.Stride;
                memcpy(dst + static_cast<size_t>(h - 1 - y) * w * 4, row, static_cast<size_t>(w) * 4);
            }
            GlobalUnlock(mem);
        }
        src.UnlockBits(&data);
        return mem;
    }

    std::wstring path_;
    ULONG refs_ = 1;
};

class DragSource : public IDropSource {
public:
    explicit DragSource(std::function<void()> onTick) : onTick_(std::move(onTick)) {}
    STDMETHODIMP QueryInterface(REFIID riid, void** out) override {
        if (riid == IID_IUnknown || riid == IID_IDropSource) {
            *out = static_cast<IDropSource*>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return ++refs_; }
    STDMETHODIMP_(ULONG) Release() override {
        ULONG r = --refs_;
        if (r == 0) delete this;
        return r;
    }
    STDMETHODIMP QueryContinueDrag(BOOL escapePressed, DWORD keyState) override {
        if (escapePressed) return DRAGDROP_S_CANCEL;
        if (!(keyState & MK_LBUTTON)) return DRAGDROP_S_DROP;
        if (onTick_) onTick_();
        return S_OK;
    }
    STDMETHODIMP GiveFeedback(DWORD) override {
        // No system "copy/forbidden" cursors: the
        // sheet itself follows the pointer and acts as the indicator.
        SetCursor(LoadCursor(nullptr, IDC_ARROW));
        return S_OK;
    }

private:
    std::function<void()> onTick_;
    ULONG refs_ = 1;
};

struct ColumnWave {
    double damping, verticalOffset, lightFactor;
};

class Sheet;
Sheet* g_sheet = nullptr;

class Sheet {
public:
    static Sheet* Create(const std::wstring& path, RECT capture, RECT monitor, bool animate, double sizeScale,
                         double flutterSpeed);
    void SetEscape(bool enabled);
    void Close() { DestroyWindow(hwnd_); }
    static LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);

private:
    bool Init(const std::wstring& path, RECT capture, RECT monitor, bool animate, double sizeScale,
              double flutterSpeed);
    bool LoadPreview(double sizeScale);
    void RenderWave(double phase, double amplitudeMultiplier, Pixels& out) const;
    void Compose(const Pixels& frame, Pixels& canvas) const;
    void LayoutBar(Gdiplus::Graphics& g);
    void DrawBar(Gdiplus::Graphics& g) const;
    void Present(const Pixels& canvas);
    void PrepareFrames();
    void StopWorker();
    void Redraw(bool force);
    void BeginDrag();
    void MoveToCursor() const;
    void SaveAs();
    void RegisterEscape();
    void UnregisterEscape();

    HWND hwnd_ = nullptr;
    std::wstring path_;
    RECT capture_{}, monitor_{};
    bool animate_ = false;
    double periodSeconds_ = kBasePeriodSeconds;

    int pw_ = 0, ph_ = 0;            // preview
    int marginX_ = 0, marginY_ = 0;  // space for the wave
    int fw_ = 0, fh_ = 0;            // sheet with wave
    int cw_ = 0, ch_ = 0;            // window: sheet + shadow
    Pixels src_;                     // preview pixels
    // Pre-composed frames (sheet + shadow), computed by a separate thread:
    // normal and "hover" (wider wave when the mouse is over). The UI reads
    // them only after the ready flag is set.
    std::vector<Pixels> cache_, hoverCache_;
    std::thread worker_;
    std::atomic<bool> cancel_{false};
    std::atomic<bool> normalReady_{false};
    std::atomic<bool> hoverReady_{false};
    Pixels staticCanvas_;

    HDC memDc_ = nullptr;
    HBITMAP dib_ = nullptr, oldBmp_ = nullptr;
    uint32_t* bits_ = nullptr;

    bool hover_ = false, tracking_ = false;
    bool animStopped_ = false;
    int lastFrame_ = -1;
    bool lastHover_ = false;
    int slowFrames_ = 0;
    ULONGLONG startTick_ = 0;

    RECT barRect_{}, saveRect_{}, closeRect_{};
    float saveTextWidth_ = 0;

    bool dragPending_ = false;
    bool dragging_ = false;
    POINT dragStartClient_{};
    int dragOffsetX_ = 0, dragOffsetY_ = 0;
    bool escapeRegistered_ = false;
    bool escapeWanted_ = true;
};

bool Sheet::LoadPreview(double sizeScale) {
    EnsureGdiplus();
    Gdiplus::Bitmap original(path_.c_str());
    if (original.GetLastStatus() != Gdiplus::Ok) return false;
    double ow = original.GetWidth(), oh = original.GetHeight();
    if (ow < 1 || oh < 1) return false;
    double scale = std::min(1.0, std::min(640.0 * sizeScale / ow, 480.0 * sizeScale / oh));
    pw_ = std::max(1, static_cast<int>(std::lround(ow * scale)));
    ph_ = std::max(1, static_cast<int>(std::lround(oh * scale)));

    Gdiplus::Bitmap preview(pw_, ph_, PixelFormat32bppPARGB);
    {
        Gdiplus::Graphics g(&preview);
        g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        Gdiplus::ImageAttributes attrs;
        attrs.SetWrapMode(Gdiplus::WrapModeTileFlipXY);
        g.DrawImage(&original, Gdiplus::Rect(0, 0, pw_, ph_), 0, 0, static_cast<INT>(ow), static_cast<INT>(oh),
                    Gdiplus::UnitPixel, &attrs);
    }
    Gdiplus::BitmapData data;
    Gdiplus::Rect all(0, 0, pw_, ph_);
    if (preview.LockBits(&all, Gdiplus::ImageLockModeRead, PixelFormat32bppPARGB, &data) != Gdiplus::Ok) return false;
    src_.resize(static_cast<size_t>(pw_) * ph_);
    for (int y = 0; y < ph_; ++y) {
        const BYTE* row = static_cast<const BYTE*>(data.Scan0) + static_cast<ptrdiff_t>(y) * data.Stride;
        memcpy(&src_[static_cast<size_t>(y) * pw_], row, static_cast<size_t>(pw_) * 4);
    }
    preview.UnlockBits(&data);
    return true;
}

// Each column is displaced vertically by a wave damped toward the left
// edge (the "hanging side"), each row is displaced slightly horizontally,
// and the lighting changes with the wave phase.
void Sheet::RenderWave(double phase, double amplitudeMultiplier, Pixels& out) const {
    out.assign(static_cast<size_t>(fw_) * fh_, 0);
    std::vector<ColumnWave> columns(fw_);
    std::vector<double> rows(fh_);
    double waveLength = std::max(1.0, pw_ * kWaveLengthWidthRatio);
    double waveFactor = (2.0 * kPi) / waveLength;
    double verticalAmplitude = ph_ * kVerticalAmplitudeHeightRatio * amplitudeMultiplier;
    double horizontalAmplitude = pw_ * kHorizontalAmplitudeWidthRatio * amplitudeMultiplier;

    for (int x = 0; x < fw_; ++x) {
        double localX = x - marginX_;
        double damping = std::clamp(localX / std::max(1.0, pw_ - 1.0), 0.0, 1.0);
        double angle = waveFactor * localX + phase;
        columns[x] = {damping, std::sin(angle) * damping, 1.0 + kLightIntensity * std::cos(angle) * damping};
    }
    for (int y = 0; y < fh_; ++y) {
        double localY = y - marginY_;
        rows[y] = std::sin(waveFactor * localY + phase * 0.7);
    }

    for (int y = 0; y < fh_; ++y) {
        double localY = y - marginY_;
        uint32_t* dst = &out[static_cast<size_t>(y) * fw_];
        for (int x = 0; x < fw_; ++x) {
            const ColumnWave& col = columns[x];
            double localX = x - marginX_;
            double sx = localX - horizontalAmplitude * rows[y] * col.damping;
            double sy = localY - verticalAmplitude * col.verticalOffset;
            int x0 = static_cast<int>(std::floor(sx));
            int y0 = static_cast<int>(std::floor(sy));
            double fx = sx - x0, fy = sy - y0;
            double blue = 0, green = 0, red = 0, alpha = 0;
            for (int j = 0; j < 2; ++j) {
                int py = y0 + j;
                if (static_cast<unsigned>(py) >= static_cast<unsigned>(ph_)) continue;
                double wy = j == 0 ? 1.0 - fy : fy;
                for (int i = 0; i < 2; ++i) {
                    int px = x0 + i;
                    if (static_cast<unsigned>(px) >= static_cast<unsigned>(pw_)) continue;
                    double w = (i == 0 ? 1.0 - fx : fx) * wy;
                    uint32_t p = src_[static_cast<size_t>(py) * pw_ + px];
                    blue += (p & 0xFF) * w;
                    green += ((p >> 8) & 0xFF) * w;
                    red += ((p >> 16) & 0xFF) * w;
                    alpha += (p >> 24) * w;
                }
            }
            int a = std::clamp(static_cast<int>(std::lround(alpha)), 0, 255);
            int b = std::clamp(static_cast<int>(std::lround(blue * col.lightFactor)), 0, a);
            int g = std::clamp(static_cast<int>(std::lround(green * col.lightFactor)), 0, a);
            int r = std::clamp(static_cast<int>(std::lround(red * col.lightFactor)), 0, a);
            dst[x] = (static_cast<uint32_t>(a) << 24) | (static_cast<uint32_t>(r) << 16) |
                     (static_cast<uint32_t>(g) << 8) | static_cast<uint32_t>(b);
        }
    }
}

// Sheet + soft shadow (blur radius 8, depth 2, 45%).
void Sheet::Compose(const Pixels& frame, Pixels& canvas) const {
    canvas.assign(static_cast<size_t>(cw_) * ch_, 0);
    std::vector<uint8_t> mask(canvas.size(), 0);
    for (int y = 0; y < fh_; ++y) {
        int cy = y + kMargin + 2;
        if (cy >= ch_) break;
        for (int x = 0; x < fw_; ++x) {
            int cx = x + kMargin + 2;
            if (cx >= cw_) break;
            mask[static_cast<size_t>(cy) * cw_ + cx] = static_cast<uint8_t>(frame[static_cast<size_t>(y) * fw_ + x] >> 24);
        }
    }
    BoxBlur(mask, cw_, ch_, 3);
    BoxBlur(mask, cw_, ch_, 3);
    for (size_t i = 0; i < canvas.size(); ++i) canvas[i] = static_cast<uint32_t>(mask[i] * 0.45) << 24;
    for (int y = 0; y < fh_; ++y) {
        for (int x = 0; x < fw_; ++x) {
            uint32_t f = frame[static_cast<size_t>(y) * fw_ + x];
            uint32_t fa = f >> 24;
            if (fa == 0) continue;
            uint32_t& c = canvas[static_cast<size_t>(y + kMargin) * cw_ + (x + kMargin)];
            uint32_t sa = c >> 24;
            uint32_t outA = fa + sa * (255 - fa) / 255;
            c = (outA << 24) | (f & 0x00FFFFFF);
        }
    }
}

void Sheet::LayoutBar(Gdiplus::Graphics& g) {
    Gdiplus::FontFamily family(L"Segoe UI");
    Gdiplus::Font font(&family, 12.0f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::RectF bounds;
    g.MeasureString(L"Salva con nome...", -1, &font, Gdiplus::PointF(0, 0), &bounds);
    saveTextWidth_ = bounds.Width;
    const int pad = 4, gap = 4, btnH = 22, closeW = 27;
    int saveW = static_cast<int>(std::ceil(bounds.Width)) + 14;
    int barW = pad + saveW + gap + closeW + pad;
    int barH = btnH + 2 * pad;
    int right = kMargin + fw_ - 5;
    int top = kMargin + 5;
    barRect_ = {right - barW, top, right, top + barH};
    saveRect_ = {barRect_.left + pad, top + pad, barRect_.left + pad + saveW, top + pad + btnH};
    closeRect_ = {saveRect_.right + gap, top + pad, saveRect_.right + gap + closeW, top + pad + btnH};
}

void Sheet::DrawBar(Gdiplus::Graphics& g) const {
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
    auto rectF = [](const RECT& r) {
        return Gdiplus::RectF(static_cast<float>(r.left), static_cast<float>(r.top),
                              static_cast<float>(r.right - r.left), static_cast<float>(r.bottom - r.top));
    };
    Gdiplus::GraphicsPath barPath;
    Gdiplus::RectF bar = rectF(barRect_);
    MakeRoundedRectPath(barPath, bar.X, bar.Y, bar.Width, bar.Height, 3.0f);
    Gdiplus::SolidBrush barFill(Gdiplus::Color(0xD9, 0x20, 0x20, 0x20));
    g.FillPath(&barFill, &barPath);

    Gdiplus::FontFamily family(L"Segoe UI");
    Gdiplus::Font font(&family, 12.0f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::StringFormat center;
    center.SetAlignment(Gdiplus::StringAlignmentCenter);
    center.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    Gdiplus::SolidBrush ink(Gdiplus::Color(0, 0, 0));
    auto button = [&](const RECT& r, const wchar_t* text) {
        Gdiplus::GraphicsPath path;
        Gdiplus::RectF rf = rectF(r);
        MakeRoundedRectPath(path, rf.X, rf.Y, rf.Width - 1, rf.Height - 1, 2.0f);
        Gdiplus::SolidBrush fill(Gdiplus::Color(0xE1, 0xE1, 0xE1));
        g.FillPath(&fill, &path);
        Gdiplus::Pen border(Gdiplus::Color(0xAD, 0xAD, 0xAD), 1.0f);
        g.DrawPath(&border, &path);
        g.DrawString(text, -1, &font, rf, &center, &ink);
    };
    button(saveRect_, L"Salva con nome...");
    button(closeRect_, L"X");
}

void Sheet::Present(const Pixels& canvas) {
    memcpy(bits_, canvas.data(), canvas.size() * 4);
    if (hover_) {
        Gdiplus::Bitmap target(cw_, ch_, cw_ * 4, PixelFormat32bppPARGB, reinterpret_cast<BYTE*>(bits_));
        Gdiplus::Graphics g(&target);
        DrawBar(g);
    }
    SIZE size{cw_, ch_};
    POINT src{0, 0};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    UpdateLayeredWindow(hwnd_, nullptr, nullptr, &size, memDc_, &src, 0, &blend, ULW_ALPHA);
}

// Draws the right frame for the current time (and hover state). With
// the wave off or absent there is a single static frame.
void Sheet::Redraw(bool force) {
    if (!animate_ || animStopped_ || !normalReady_.load(std::memory_order_acquire)) {
        if (force) Present(staticCanvas_);
        return;
    }
    double seconds = static_cast<double>(GetTickCount64() - startTick_) / 1000.0;
    int index = static_cast<int>(seconds * kFrameCount / periodSeconds_) % kFrameCount;
    if (!force && index == lastFrame_ && hover_ == lastHover_) return;

    LARGE_INTEGER t0, t1, freq;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);
    // With the mouse over, the wave is wider; until those frames are
    // ready, the normal ones stay on screen.
    bool useHover = hover_ && hoverReady_.load(std::memory_order_acquire);
    Present(useHover ? hoverCache_[index] : cache_[index]);
    lastFrame_ = index;
    lastHover_ = hover_;
    QueryPerformanceCounter(&t1);
    double ms = 1000.0 * static_cast<double>(t1.QuadPart - t0.QuadPart) / static_cast<double>(freq.QuadPart);
    slowFrames_ = ms > kSlowFrameMs ? slowFrames_ + 1 : 0;
    if (slowFrames_ >= kMaxSlowFrames) {
        animStopped_ = true;
        KillTimer(hwnd_, kTimerAnimation);
        LogEvent(L"immagine_flottante_animazione_spenta_lenta");
        Present(staticCanvas_);
    }
}

// Computes all frames on a separate thread (24 normal, then 24 "hover")
// and notifies the window when the normal ones are ready; meanwhile the sheet
// stays on the first frame. Each frame checks the cancellation request.
void Sheet::PrepareFrames() {
    cache_.assign(kFrameCount, Pixels());
    hoverCache_.assign(kFrameCount, Pixels());
    HWND hwnd = hwnd_;
    worker_ = std::thread([this, hwnd] {
        Pixels frame;
        for (int pass = 0; pass < 2; ++pass) {
            double multiplier = pass == 0 ? 1.0 : kHoverAmplitudeMultiplier;
            auto& target = pass == 0 ? cache_ : hoverCache_;
            for (int i = 0; i < kFrameCount; ++i) {
                if (cancel_.load()) return;
                RenderWave(2.0 * kPi * i / kFrameCount, multiplier, frame);
                Compose(frame, target[i]);
            }
            if (pass == 0) {
                normalReady_.store(true, std::memory_order_release);
                PostMessageW(hwnd, kMsgFramesReady, 0, 0);
            } else {
                hoverReady_.store(true, std::memory_order_release);
            }
        }
    });
}

void Sheet::StopWorker() {
    cancel_.store(true);
    if (worker_.joinable()) worker_.join();
}

bool Sheet::Init(const std::wstring& path, RECT capture, RECT monitor, bool animate, double sizeScale,
                 double flutterSpeed) {
    path_ = path;
    capture_ = capture;
    monitor_ = monitor;
    animate_ = animate;
    periodSeconds_ = kBasePeriodSeconds / std::clamp(flutterSpeed, 0.25, 4.0);
    if (!LoadPreview(std::clamp(sizeScale, 0.25, 4.0))) return false;

    if (animate_) {
        marginX_ = static_cast<int>(std::ceil(pw_ * kHorizontalAmplitudeWidthRatio * kHoverAmplitudeMultiplier)) +
                   kWaveSafetyPixels;
        marginY_ = static_cast<int>(std::ceil(ph_ * kVerticalAmplitudeHeightRatio * kHoverAmplitudeMultiplier)) +
                   kWaveSafetyPixels;
    }
    fw_ = pw_ + 2 * marginX_;
    fh_ = ph_ + 2 * marginY_;
    cw_ = fw_ + 2 * kMargin;
    ch_ = fh_ + 2 * kMargin;

    // Centered on the selection, never outside the monitor.
    int maxX = std::max<int>(monitor_.left, monitor_.right - cw_);
    int maxY = std::max<int>(monitor_.top, monitor_.bottom - ch_);
    int x = std::clamp<int>(capture_.left + ((capture_.right - capture_.left) - cw_) / 2, monitor_.left, maxX);
    int y = std::clamp<int>(capture_.top + ((capture_.bottom - capture_.top) - ch_) / 2, monitor_.top, maxY);

    hwnd_ = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, kClassName,
                            L"AD Capture", WS_POPUP, x, y, cw_, ch_, nullptr, nullptr, GetModuleHandle(nullptr),
                            this);
    if (!hwnd_) return false;

    HDC screen = GetDC(nullptr);
    memDc_ = CreateCompatibleDC(screen);
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = cw_;
    bmi.bmiHeader.biHeight = -ch_;  // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    dib_ = CreateDIBSection(screen, &bmi, DIB_RGB_COLORS, reinterpret_cast<void**>(&bits_), nullptr, 0);
    ReleaseDC(nullptr, screen);
    if (!dib_ || !bits_) return false;
    oldBmp_ = static_cast<HBITMAP>(SelectObject(memDc_, dib_));

    {
        Gdiplus::Bitmap measure(1, 1, PixelFormat32bppPARGB);
        Gdiplus::Graphics g(&measure);
        LayoutBar(g);
    }

    if (animate_) {
        startTick_ = GetTickCount64();
        Pixels frame;
        RenderWave(0.0, 1.0, frame);
        Compose(frame, staticCanvas_);
    } else {
        Compose(src_, staticCanvas_);
    }
    Present(staticCanvas_);
    SetWindowPos(hwnd_, HWND_TOPMOST, x, y, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    if (animate_) PrepareFrames();
    RegisterEscape();
    return true;
}

Sheet* Sheet::Create(const std::wstring& path, RECT capture, RECT monitor, bool animate, double sizeScale,
                     double flutterSpeed) {
    static bool registered = false;
    if (!registered) {
        WNDCLASSW wc{};
        wc.lpfnWndProc = WndProc;
        wc.hInstance = GetModuleHandle(nullptr);
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        wc.lpszClassName = kClassName;
        RegisterClassW(&wc);
        registered = true;
    }
    auto* sheet = new Sheet();
    if (!sheet->Init(path, capture, monitor, animate, sizeScale, flutterSpeed)) {
        LogEvent(L"immagine_flottante_creazione_fallita");
        if (sheet->hwnd_) DestroyWindow(sheet->hwnd_);  // WM_NCDESTROY frees the object
        else delete sheet;
        return nullptr;
    }
    return sheet;
}

void Sheet::RegisterEscape() {
    if (escapeRegistered_ || !escapeWanted_ || !hwnd_) return;
    escapeRegistered_ = RegisterHotKey(hwnd_, kEscapeHotKeyId, MOD_NOREPEAT, VK_ESCAPE) != 0;
}

void Sheet::UnregisterEscape() {
    if (escapeRegistered_) {
        UnregisterHotKey(hwnd_, kEscapeHotKeyId);
        escapeRegistered_ = false;
    }
}

void Sheet::SetEscape(bool enabled) {
    escapeWanted_ = enabled;
    if (enabled) RegisterEscape();
    else UnregisterEscape();
}

void Sheet::MoveToCursor() const {
    POINT cursor;
    if (GetCursorPos(&cursor)) {
        SetWindowPos(hwnd_, nullptr, cursor.x - dragOffsetX_, cursor.y - dragOffsetY_, 0, 0,
                     SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOZORDER);
    }
}

// OLE drag: the sheet follows the cursor (click-through window, so the
// drop target sees the application underneath and not the sheet) and is
// delivered as file, image and text path. When the drag ends,
// whether completed or cancelled, the sheet closes.
void Sheet::BeginDrag() {
    dragPending_ = false;
    ReleaseCapture();
    // Start only with the button actually pressed: otherwise the OLE loop would
    // never see the release and the sheet would stay stuck to the cursor.
    if (!(GetAsyncKeyState(VK_LBUTTON) & 0x8000)) return;
    dragging_ = true;
    UnregisterEscape();
    LogEvent(L"immagine_flottante_trascinamento");
    SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, GetWindowLongPtrW(hwnd_, GWL_EXSTYLE) | WS_EX_TRANSPARENT);
    MoveToCursor();

    auto* data = new DragData(path_);
    auto* source = new DragSource([this] { MoveToCursor(); });
    DWORD effect = DROPEFFECT_NONE;
    HRESULT hr = DoDragDrop(data, source, DROPEFFECT_COPY, &effect);
    data->Release();
    source->Release();
    LogEvent(hr == DRAGDROP_S_DROP ? L"immagine_flottante_trascinamento_completato"
                                   : L"immagine_flottante_trascinamento_annullato");
    DestroyWindow(hwnd_);
}

void Sheet::SaveAs() {
    UnregisterEscape();
    std::filesystem::path original(path_);
    wchar_t file[MAX_PATH];
    wcscpy_s(file, original.filename().c_str());
    std::wstring dir = original.parent_path().wstring();
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd_;
    ofn.lpstrFilter = L"Immagine PNG (*.png)\0*.png\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrInitialDir = dir.c_str();
    ofn.lpstrDefExt = L"png";
    ofn.lpstrTitle = L"Salva la cattura con nome";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetSaveFileNameW(&ofn)) {
        std::error_code ec;
        if (!std::filesystem::equivalent(ofn.lpstrFile, original, ec)) {
            ec.clear();
            std::filesystem::copy_file(original, ofn.lpstrFile, std::filesystem::copy_options::overwrite_existing, ec);
            if (ec) {
                MessageBoxW(hwnd_, L"Impossibile copiare il file nella destinazione scelta.", L"AD Capture",
                            MB_OK | MB_ICONERROR);
                LogEvent(L"immagine_flottante_salva_con_nome_fallito");
            } else {
                LogEvent(L"immagine_flottante_salva_con_nome");
            }
        }
    }
    RegisterEscape();
}

LRESULT CALLBACK Sheet::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        auto* self = static_cast<Sheet*>(cs->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
    auto* self = reinterpret_cast<Sheet*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!self) return DefWindowProcW(hwnd, msg, wParam, lParam);

    switch (msg) {
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
        case WM_TIMER:
            if (wParam == kTimerAnimation) self->Redraw(false);
            return 0;
        case WM_HOTKEY:
            if (wParam == kEscapeHotKeyId) DestroyWindow(hwnd);
            return 0;
        case WM_MOUSEMOVE: {
            if (!self->tracking_) {
                TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
                TrackMouseEvent(&tme);
                self->tracking_ = true;
            }
            if (!self->hover_) {
                self->hover_ = true;
                self->Redraw(true);
            }
            if (self->dragPending_ && (wParam & MK_LBUTTON)) {
                POINT p{static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
                if (std::abs(p.x - self->dragStartClient_.x) >= GetSystemMetrics(SM_CXDRAG) ||
                    std::abs(p.y - self->dragStartClient_.y) >= GetSystemMetrics(SM_CYDRAG)) {
                    self->BeginDrag();
                }
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            self->tracking_ = false;
            if (self->hover_ && !self->dragging_) {
                self->hover_ = false;
                self->Redraw(true);
            }
            return 0;
        case WM_LBUTTONDOWN: {
            POINT p{static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
            if (self->hover_ && PtInRect(&self->saveRect_, p)) {
                self->SaveAs();
                return 0;
            }
            if (self->hover_ && PtInRect(&self->closeRect_, p)) {
                DestroyWindow(hwnd);
                return 0;
            }
            RECT wr;
            POINT cursor;
            GetWindowRect(hwnd, &wr);
            GetCursorPos(&cursor);
            self->dragOffsetX_ = cursor.x - wr.left;
            self->dragOffsetY_ = cursor.y - wr.top;
            self->dragStartClient_ = p;
            self->dragPending_ = true;
            SetCapture(hwnd);
            return 0;
        }
        case WM_LBUTTONUP:
            self->dragPending_ = false;
            ReleaseCapture();
            return 0;
        case WM_RBUTTONUP:
            DestroyWindow(hwnd);
            return 0;
        case kMsgFramesReady:
            if (self->normalReady_.load(std::memory_order_acquire) && !self->animStopped_) {
                self->startTick_ = GetTickCount64();
                SetTimer(hwnd, kTimerAnimation, 30, nullptr);
                self->Redraw(true);
            }
            return 0;
        case WM_DESTROY:
            KillTimer(hwnd, kTimerAnimation);
            self->UnregisterEscape();
            self->StopWorker();
            break;
        case WM_NCDESTROY: {
            if (g_sheet == self) g_sheet = nullptr;
            if (self->memDc_) {
                SelectObject(self->memDc_, self->oldBmp_);
                DeleteDC(self->memDc_);
            }
            if (self->dib_) DeleteObject(self->dib_);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            delete self;
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        }
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}
}  // namespace

namespace FloatingSheet {

void Show(const std::wstring& filePath, RECT selection, RECT monitorBounds, bool animate, double sizeScale,
          double flutterSpeed) {
    Close();
    g_sheet = Sheet::Create(filePath, selection, monitorBounds, animate, sizeScale, flutterSpeed);
}

void Close() {
    if (g_sheet) {
        Sheet* sheet = g_sheet;
        g_sheet = nullptr;
        sheet->Close();
    }
}

void SetEscapeEnabled(bool enabled) {
    if (g_sheet) g_sheet->SetEscape(enabled);
}

}  // namespace FloatingSheet
