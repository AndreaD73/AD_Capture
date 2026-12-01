# AD Capture

[Italiano](README.it.md)

A small, free screen-capture tool for Windows. Press one key, pick an area on any monitor, and the
capture goes to your clipboard, to a PNG file and to a floating window you can drag wherever you need it.
A short animation plays when the capture is taken (it can be turned off).

![Dimmed multi-screen selection](docs/screenshots/selection-dimmed.png)

![The floating sheet with the captured image](docs/screenshots/floating-sheet.png)

![Settings window](docs/screenshots/settings.png)

## Features

- **Multi-monitor capture:** choose which monitors take part; the screens are frozen and dimmed while
  you select the area.
- **Selection overlay** drawn over all chosen screens; **Esc** cancels.
- **Global hotkey:** the **Stamp** (Print Screen) key starts a capture from anywhere.
- **Tray icon:** the program lives in the notification area; click the icon to reopen the settings.
- **Clipboard:** every capture is also copied to the clipboard as an image.
- **PNG saving:** captures are saved as PNG in a folder you choose (default: `Pictures\AD_Capture`).
- **Floating windows:** the captured image appears in a floating window you can drag where you need it
  (optional "paper in the wind" sway).
- **Capture animation:** a short launch animation with sound; speed, size and sound can be changed
  or switched off, and the character can be shown or hidden.
- **Settings:** monitors, folder, dimming level, animation options, "Start with Windows", and a
  technical diagnostics page you can copy to the clipboard.

The program has **no network features**: it does not connect to the internet, collects nothing and
sends nothing.

The user interface is currently in **Italian only**.

## Hotkey: Print Screen and the Windows 11 Snipping Tool

On recent Windows 11 builds the Print Screen key opens the Snipping Tool by default, which can take the
key away from AD Capture. To free it: *Settings > Accessibility > Keyboard > "Use the Print screen key to
open screen capture"* (turn it off). If Print Screen is already taken by another program, AD Capture
automatically falls back to **Ctrl+Shift+S** (many programs use it for "Save as") and keeps retrying
Print Screen every two seconds. While the fallback is active, Ctrl+Shift+S is captured system-wide by AD
Capture. The current state is shown in the settings window.

**Known limitation:** while a window running as administrator has focus, Windows does not deliver the
hotkey to AD Capture (unless AD Capture is also run as administrator).

## Requirements

- Windows 10 or 11, 64-bit (developed and tested on Windows 11).
- Nothing else to install: a single `.exe`, no .NET, no Visual C++ redistributable. On Windows "N"
  editions without the Media Feature Pack the program still starts, only the launch sound is silent.
- Display scaling: only tested at 100%. At 125-150% captures may come out blurry or misaligned.

## What the program writes on your computer

- `%APPDATA%\AD_Capture\config.ini`: your settings.
- `%APPDATA%\AD_Capture\log.txt` (and `log.old`): a small diagnostic log, capped at 256 KB. It contains
  events and technical counters only (no user name, computer name, file paths or names of other
  programs). The "Copia diagnostica" button copies its latest lines to the clipboard.
- `%TEMP%\AD_Capture_lancio.mp3`: the launch sound, extracted to play it.
- Your PNG captures, in the folder you choose (if it is not writable: `Pictures\AD_Capture`, then
  `%TEMP%\AD_Capture`).
- If you turn on "Start with Windows": a value named `AD_Capture` in
  `HKCU\Software\Microsoft\Windows\CurrentVersion\Run`.

Nothing is sent anywhere.

### Uninstall

Untick "Start with Windows" in the settings, close the program from its tray icon, then delete
`AD_Capture.exe`, the folder `%APPDATA%\AD_Capture` and, if you want, `%TEMP%\AD_Capture_lancio.mp3`.

## Download

Get `AD_Capture.exe` from the [Releases page](https://github.com/AndreaD73/AD_Capture/releases/latest)
and run it. Windows SmartScreen may warn that the program is new and not digitally signed: click
**More info**, then **Run anyway**.

## Build from source

Requirements: Visual Studio 2022 (or Build Tools) with the C++ workload, and CMake 3.20+.

```
cmake -S . -B build -A x64
cmake --build build --config Release
```

The result is `build\Release\AD_Capture.exe`. Only Windows SDK libraries are used.

## License

[MIT](LICENSE). Third-party notices: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
