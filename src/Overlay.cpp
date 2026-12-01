#include "Overlay.h"
#include <algorithm>
#include "Log.h"

namespace {
const wchar_t kOverlayClassName[] = L"AD_Capture_Overlay";

void RegisterOverlayClass(HINSTANCE instance) {
    static bool registered = false;
    if (registered) return;
    WNDCLASSW wc{};
    wc.lpfnWndProc = OverlaySession::WndProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursor(nullptr, IDC_CROSS);
    wc.lpszClassName = kOverlayClassName;
    RegisterClassW(&wc);
    registered = true;
}
}  // namespace

OverlaySession::OverlaySession(std::vector<FrozenShot> shots, int veilPercent,
                                CompleteCallback onComplete, CancelCallback onCancel)
    : shots_(std::move(shots)), onComplete_(std::move(onComplete)), onCancel_(std::move(onCancel)) {
    HINSTANCE instance = GetModuleHandle(nullptr);
    RegisterOverlayClass(instance);

    windowData_.resize(shots_.size());
    for (size_t i = 0; i < shots_.size(); ++i) {
        windowData_[i].session = this;
        windowData_[i].shot = &shots_[i];
        BuildVeiled(shots_[i], veilPercent, &windowData_[i].veiled);

        RECT b = shots_[i].screen.bounds;
        HWND hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, kOverlayClassName, L"",
                                     WS_POPUP, b.left, b.top, b.right - b.left, b.bottom - b.top,
                                     nullptr, nullptr, instance, &windowData_[i]);
        windows_.push_back(hwnd);
    }
    // Always the TOP-LEVEL window (GA_ROOT), never a child: with Chromium/Electron
    // an internal handle returns 1 without any effect.
    HWND fg = GetForegroundWindow();
    previousForeground_ = fg ? GetAncestor(fg, GA_ROOT) : nullptr;
    if (previousForeground_ && previousForeground_ != fg) LogEvent(L"fuoco_precedente_non_era_primo_livello");
    for (HWND hwnd : windows_) ShowWindow(hwnd, SW_SHOWNA);
    if (!windows_.empty()) {
        ForceForegroundActivation(windows_[0]);
    }
}

namespace {
std::wstring Hwnd(HWND h) {
    wchar_t b[32];
    swprintf_s(b, L"0x%llX", static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(h)));
    return b;
}

// Neutral description of a window: no class name, process id or thread id of
// other programs is ever written to the log.
std::wstring Describe(HWND h) {
    if (!h) return L"(nessuna)";
    return Hwnd(h) + L" visibile=" + std::to_wstring(IsWindowVisible(h) ? 1 : 0) + L" ridotta=" +
           std::to_wstring(IsIconic(h) ? 1 : 0);
}

// One focus-restoring technique. The return value of
// SetForegroundWindow is NOT reliable (returns 1 and the window is not in
// the foreground: seen with Chromium/Electron), so always verify afterwards.
void TryRestore(HWND prev, int attempt) {
    DWORD thisThread = GetCurrentThreadId();
    DWORD prevThread = GetWindowThreadProcessId(prev, nullptr);
    bool attached = false;
    DWORD attachErr = 0;
    const wchar_t* technique = L"semplice";
    if (attempt >= 2 && prevThread && prevThread != thisThread) {
        // Attach to the message queue of the window to be reactivated.
        SetLastError(0);
        attached = AttachThreadInput(thisThread, prevThread, TRUE) != 0;
        attachErr = attached ? 0 : GetLastError();
        technique = L"aggancio_thread_finestra";
    }
    if (attempt >= 3) technique = L"aggancio+SwitchToThisWindow";

    if (attempt >= 3) SwitchToThisWindow(prev, TRUE);
    SetLastError(0);
    BOOL ret = SetForegroundWindow(prev);
    DWORD err = ret ? 0 : GetLastError();
    if (attempt >= 2) {
        BringWindowToTop(prev);
        SetActiveWindow(prev);
    }
    if (attached) AttachThreadInput(thisThread, prevThread, FALSE);
    LogEvent(L"fuoco_tentativo n=" + std::to_wstring(attempt) + L" tecnica=" + technique + L" ritorno=" +
             std::to_wstring(ret) + L" errore=" + std::to_wstring(err) + L" aggancio=" +
             std::to_wstring(attached ? 1 : 0) + L" errore_aggancio=" + std::to_wstring(attachErr) + L" ora=" +
             Hwnd(GetForegroundWindow()));
}

HWND g_watchPrev = nullptr;
void LogWatch(UINT_PTR id, const wchar_t* quando) {
    KillTimer(nullptr, id);
    HWND now = GetForegroundWindow();
    LogEvent(std::wstring(L"fuoco_letto_") + quando + L" atteso=" + Hwnd(g_watchPrev) + L" attuale=" + Hwnd(now) +
             (now == g_watchPrev ? L" esito=ok" : L" ESITO=NON_RESTITUITO"));
}
void CALLBACK WatchTimer100(HWND, UINT, UINT_PTR id, DWORD) { LogWatch(id, L"a_100ms"); }
void CALLBACK WatchTimer500(HWND, UINT, UINT_PTR id, DWORD) { LogWatch(id, L"a_500ms"); }
}  // namespace

OverlaySession::~OverlaySession() {
    for (auto& data : windowData_) {
        if (data.veiled) DeleteObject(data.veiled);
    }
    // Focus is given back to whoever had it before (otherwise an AD_Capture
    // window stayed focused after a capture, blocking the next one).
    //
    // ORDER: BEFORE destroying the selection window, while focus is still
    // ours, and WAIT for GetForegroundWindow to confirm (up to ~150 ms, with at
    // most 3 techniques at 50 ms each): activating a window of another process
    // is asynchronous, and destroying the selection mid-transition left focus
    // with "nobody" (0). previousForeground_ is already the top-level
    // window (GA_ROOT), not a child.
    HWND prev = previousForeground_;
    bool wanted = prev && IsWindow(prev) && std::find(windows_.begin(), windows_.end(), prev) == windows_.end();
    bool confirmed = false;
    if (wanted) {
        LogEvent(L"fuoco_da_restituire " + Describe(prev) + L" primo_livello_verificato=1");
        for (int attempt = 1; attempt <= 3 && !confirmed; ++attempt) {
            TryRestore(prev, attempt);
            for (int wait = 0; wait < 5 && !confirmed; ++wait) {  // 5 x 10 ms
                Sleep(10);
                confirmed = GetForegroundWindow() == prev;
            }
        }
        LogEvent(std::wstring(L"fuoco_prima_chiusura_selezione confermato=") + (confirmed ? L"1" : L"0") + L" ora=" +
                 Describe(GetForegroundWindow()));
    }
    for (HWND hwnd : windows_) DestroyWindow(hwnd);
    FreeShots(shots_);
    if (wanted && GetForegroundWindow() != prev) {
        // Last resort, with the window destroyed.
        TryRestore(prev, 3);
    }
    HWND after = GetForegroundWindow();
    LogEvent(L"fuoco_dopo_chiusura_selezione atteso=" + Hwnd(wanted ? prev : nullptr) + L" attuale=" + Hwnd(after) +
             (wanted && after != prev ? L" ESITO=NON_RESTITUITO" : L" esito=ok"));
    if (wanted) {
        // Delayed reads: they tell whether focus arrives late or never arrives.
        g_watchPrev = prev;
        SetTimer(nullptr, 0, 100, WatchTimer100);
        SetTimer(nullptr, 0, 500, WatchTimer500);
    }
}

void OverlaySession::ForceForegroundActivation(HWND hwnd) {
    HWND currentForeground = GetForegroundWindow();
    DWORD thisThread = GetCurrentThreadId();
    DWORD targetThread = currentForeground ? GetWindowThreadProcessId(currentForeground, nullptr) : 0;
    bool attached = false;
    if (targetThread && targetThread != thisThread) {
        attached = AttachThreadInput(thisThread, targetThread, TRUE) != 0;
    }

    BringWindowToTop(hwnd);
    SetForegroundWindow(hwnd);
    SetFocus(hwnd);

    if (attached) AttachThreadInput(thisThread, targetThread, FALSE);

    // A "bare" SetForegroundWindow requested by a process that is not already
    // the foreground one can be silently refused by Windows -
    // it happens right after a previous capture. If even with the
    // attach above the selection window does not get focus,
    // it must be logged: this refusal used to leave no trace, and the
    // capture failed silently (key received, no cattura_completata).
    if (GetForegroundWindow() != hwnd) {
        LogEvent(L"overlay_fuoco_negato");
    }
}

void OverlaySession::BuildVeiled(FrozenShot& shot, int percent, HBITMAP* outVeiled) {
    BITMAP info{};
    GetObject(shot.bitmap, sizeof(info), &info);

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = info.bmWidth;
    bmi.bmiHeader.biHeight = -info.bmHeight;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* pixels = nullptr;
    HDC screenDc = GetDC(nullptr);
    *outVeiled = CreateDIBSection(screenDc, &bmi, DIB_RGB_COLORS, &pixels, nullptr, 0);
    ReleaseDC(nullptr, screenDc);
    if (!*outVeiled || !pixels) return;

    // Darkened only once, when the session is created: while
    // dragging, only BitBlt is redrawn, with no per-frame
    // computation - this keeps the selection smooth with the mouse.
    auto* src = static_cast<BYTE*>(shot.pixels);
    auto* dst = static_cast<BYTE*>(pixels);
    double factor = 1.0 - (percent / 100.0);
    size_t count = static_cast<size_t>(info.bmWidth) * static_cast<size_t>(info.bmHeight) * 4;
    for (size_t i = 0; i < count; i += 4) {
        dst[i + 0] = static_cast<BYTE>(src[i + 0] * factor);
        dst[i + 1] = static_cast<BYTE>(src[i + 1] * factor);
        dst[i + 2] = static_cast<BYTE>(src[i + 2] * factor);
        dst[i + 3] = 255;
    }
}

LRESULT CALLBACK OverlaySession::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
    auto* data = reinterpret_cast<WindowData*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!data) return DefWindowProcW(hwnd, msg, wParam, lParam);
    OverlaySession* session = data->session;

    switch (msg) {
        case WM_LBUTTONDOWN:
            session->OnMouseDown(hwnd);
            return 0;
        case WM_MOUSEMOVE:
            if (session->dragging_) session->OnMouseMove();
            return 0;
        case WM_LBUTTONUP:
            if (session->dragging_) session->OnMouseUp();
            return 0;
        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE) session->Cancel();
            return 0;
        case WM_PAINT:
            session->OnPaint(hwnd, data);
            return 0;
        case WM_ERASEBKGND:
            return 1;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void OverlaySession::OnMouseDown(HWND hwnd) {
    SetCapture(hwnd);
    POINT p;
    GetCursorPos(&p);
    anchor_ = p;
    selection_ = {p.x, p.y, p.x, p.y};
    dragging_ = true;
}

void OverlaySession::OnMouseMove() {
    POINT p;
    GetCursorPos(&p);
    selection_.left = (std::min)(anchor_.x, p.x);
    selection_.top = (std::min)(anchor_.y, p.y);
    selection_.right = (std::max)(anchor_.x, p.x);
    selection_.bottom = (std::max)(anchor_.y, p.y);
    InvalidateAll();
}

void OverlaySession::OnMouseUp() {
    ReleaseCapture();
    dragging_ = false;
    if (finished_) return;
    finished_ = true;
    RECT result = selection_;
    if (result.right - result.left > 2 && result.bottom - result.top > 2) {
        onComplete_(result);
    } else {
        onCancel_();
    }
}

void OverlaySession::Cancel() {
    if (finished_) return;
    finished_ = true;
    ReleaseCapture();
    onCancel_();
}

void OverlaySession::InvalidateAll() {
    for (HWND hwnd : windows_) InvalidateRect(hwnd, nullptr, FALSE);
}

void OverlaySession::OnPaint(HWND hwnd, WindowData* data) {
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(hwnd, &ps);

    RECT client;
    GetClientRect(hwnd, &client);
    HDC memDc = CreateCompatibleDC(hdc);
    HBITMAP memBmp = CreateCompatibleBitmap(hdc, client.right, client.bottom);
    HBITMAP oldMem = static_cast<HBITMAP>(SelectObject(memDc, memBmp));

    HDC veiledDc = CreateCompatibleDC(hdc);
    HBITMAP oldVeiled = static_cast<HBITMAP>(SelectObject(veiledDc, data->veiled));
    BitBlt(memDc, 0, 0, client.right, client.bottom, veiledDc, 0, 0, SRCCOPY);
    SelectObject(veiledDc, oldVeiled);
    DeleteDC(veiledDc);

    RECT b = data->shot->screen.bounds;
    RECT local = {selection_.left - b.left, selection_.top - b.top, selection_.right - b.left,
                  selection_.bottom - b.top};
    RECT overlap;
    if (dragging_ && IntersectRect(&overlap, &local, &client)) {
        HDC origDc = CreateCompatibleDC(hdc);
        HBITMAP oldOrig = static_cast<HBITMAP>(SelectObject(origDc, data->shot->bitmap));
        BitBlt(memDc, overlap.left, overlap.top, overlap.right - overlap.left,
               overlap.bottom - overlap.top, origDc, overlap.left, overlap.top, SRCCOPY);
        SelectObject(origDc, oldOrig);
        DeleteDC(origDc);

        HPEN pen = CreatePen(PS_SOLID, 2, RGB(0x2A, 0xC8, 0xE0));
        HPEN oldPen = static_cast<HPEN>(SelectObject(memDc, pen));
        HBRUSH oldBrush = static_cast<HBRUSH>(SelectObject(memDc, GetStockObject(NULL_BRUSH)));
        Rectangle(memDc, local.left, local.top, local.right, local.bottom);
        SelectObject(memDc, oldPen);
        SelectObject(memDc, oldBrush);
        DeleteObject(pen);
    }

    BitBlt(hdc, 0, 0, client.right, client.bottom, memDc, 0, 0, SRCCOPY);
    SelectObject(memDc, oldMem);
    DeleteObject(memBmp);
    DeleteDC(memDc);

    EndPaint(hwnd, &ps);
}
