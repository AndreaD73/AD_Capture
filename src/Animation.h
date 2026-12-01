#pragma once
#include <windows.h>
#include <functional>

// Win32/GDI energy-ball launch effect: 30 frames, a sound, and
// user-adjustable parameters (speed, audio on/off, audio lead time,
// explosion sound speed).
namespace EnergyBlast {

// selection and monitorBounds are in screen coordinates.
// dopo (the completion callback) runs when the animation ends (or immediately if
// the character is off, or if the effect fails): never earlier, since that is where the result is shown.
void Play(RECT selection, RECT monitorBounds, bool mostraPersonaggio, double velocita, bool audioAttivo,
          double anticipoAudioMs, double velocitaEsplosione, std::function<void()> dopo);

// Debug/test only: writes the resampled sound to a WAV file.
#ifdef _DEBUG
bool WriteSoundForTest(const wchar_t* path, double velocita, double anticipoMs);
#endif

}  // namespace EnergyBlast
