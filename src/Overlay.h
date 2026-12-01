#pragma once
#include <windows.h>
#include <functional>
#include <vector>
#include "Capture.h"

// One freeze window for each chosen monitor: rectangle drag,
// Esc cancels, no extra click on mouse
// release.
class OverlaySession {
public:
    using CompleteCallback = std::function<void(RECT selection)>;
    using CancelCallback = std::function<void()>;

    OverlaySession(std::vector<FrozenShot> shots, int veilPercent, CompleteCallback onComplete,
                    CancelCallback onCancel);
    ~OverlaySession();

    static LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);

private:
    struct WindowData {
        OverlaySession* session = nullptr;
        FrozenShot* shot = nullptr;
        HBITMAP veiled = nullptr;  // pre-darkened bitmap, same size as the shot
    };

    void OnMouseDown(HWND hwnd);
    void OnMouseMove();
    void OnMouseUp();
    void OnPaint(HWND hwnd, WindowData* data);
    void InvalidateAll();
    void Cancel();
    void BuildVeiled(FrozenShot& shot, int percent, HBITMAP* outVeiled);
    // Windows can refuse a "bare" SetForegroundWindow when the
    // requester is not already the foreground process (it happens right
    // after a previous capture): this forces activation by briefly attaching
    // to the message queue of whoever has focus now, and logs
    // if it is refused even so - this used to leave no trace,
    // and was the real cause behind "I press the hotkey and
    // nothing happens".
    void ForceForegroundActivation(HWND hwnd);

    std::vector<FrozenShot> shots_;
    std::vector<HWND> windows_;
    std::vector<WindowData> windowData_;
    CompleteCallback onComplete_;
    CancelCallback onCancel_;

    bool dragging_ = false;
    bool finished_ = false;
    POINT anchor_{};
    RECT selection_{};
    // Who had focus before the capture: focus is given back to them at the
    // end, so that no AD_Capture window stays focused for no reason
    // (blocking the next capture).
    HWND previousForeground_ = nullptr;
};
