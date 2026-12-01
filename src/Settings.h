#pragma once
#include <windows.h>
#include <functional>
#include <string>
#include <vector>
#include "Config.h"

// Native Win32 window with a custom dark "fire/energy" theme:
// no system title bar (a custom banner acts as the title), owner-draw
// content with boxed panels and custom sliders.
// See Settings.cpp for the palette.
class SettingsWindow {
public:
    // shortcutStatus: shortcut text ("Shortcut active: Stamp"),
    // re-read on every tick because registration retries on its own and can change.
    SettingsWindow(HINSTANCE instance, AppConfig& config, std::function<void()> onApply,
                   std::function<std::wstring()> shortcutStatus);

    void Show();
    HWND Handle() const { return hwnd_; }

    // Second line of the status bar (result of the last operation).
    void SetOperationStatus(const std::wstring& text);

    static LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);

    // Static window background (gradient, banner, panels), drawn once
    // into a bitmap: it is also what child controls use as their
    // transparent background. The animated stars are drawn on top each frame.
    void EnsureBackdrop();

private:
    void RenderContent(HDC hdc, RECT client);
    bool layoutDone_ = false;
    void Create(HINSTANCE instance);
    void OnApply();
    void OnBrowse();
    void OnIdentify();
    void OnCopyDiagnostics();
    void HideWindow();
    bool HasUnappliedChanges() const;

    HWND hwnd_ = nullptr;
    AppConfig& config_;
    std::function<void()> onApply_;
    std::function<std::wstring()> shortcutStatus_;
    std::vector<HWND> monitorChecks_;
    std::vector<std::wstring> monitorNames_;
    HWND folderEdit_ = nullptr;
    HWND showFloatingCheck_ = nullptr;
    HWND animateFloatingCheck_ = nullptr;
    HWND showCharacterCheck_ = nullptr;
    HWND audioCheck_ = nullptr;
    HWND startupCheck_ = nullptr;
    HWND veilSlider_ = nullptr;
    HWND speedSlider_ = nullptr;
    HWND offsetSlider_ = nullptr;
    HWND explosionSlider_ = nullptr;
    HWND sheetSizeSlider_ = nullptr;
    HWND sheetFlutterSlider_ = nullptr;
    HWND closeButton_ = nullptr;
    HWND shortcutText_ = nullptr;
    HWND operationText_ = nullptr;
    std::wstring shortcutShown_;
    RECT badgeRect_{};   // where the "DOOON!" sits (drawn in the backdrop)
    RECT statusRect_{};  // frame of the status bar (drawn in the backdrop)
    // Panel boxes, drawn in the window WM_PAINT (not separate
    // child controls: overlapped with the real controls, the paint
    // order among sibling windows is not guaranteed without WS_CLIPSIBLINGS).
    std::vector<std::pair<RECT, std::wstring>> panels_;
};
