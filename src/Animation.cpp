#define NOMINMAX
#include "Animation.h"
#include "Resources.h"

#include <algorithm>
#include <cmath>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <memory>
#include <mmsystem.h>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <wincodec.h>
#include <wrl/client.h>

#pragma comment(lib, "msimg32.lib")
#pragma comment(lib, "winmm.lib")
#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "mfuuid.lib")

using Microsoft::WRL::ComPtr;

// 30 frames (1024x768, displayed at 256 height), a sound, and
// adjustable parameters (speed, audio on/off, lead time). No crossfade
// between frames: a hard switch every tick is invisible at 30fps and saves
// the two-layer composition that would only be needed for interpolation.
namespace EnergyBlast {
namespace {

constexpr double kSourceWidth = 1024;
constexpr double kSourceHeight = 768;
constexpr double kDisplayHeight = 256;
constexpr double kScale = kDisplayHeight / kSourceHeight;
constexpr double kDisplayWidth = kSourceWidth * kScale;
constexpr int kFrameCount = 30;
constexpr double kBaseTotalSeconds = 1.008;  // 1.44 * 0.7

struct Frame {
    std::vector<BYTE> pixels;  // 32bpp premultiplied BGRA, top-down, stride = width*4
};

int DispW() { return static_cast<int>(std::lround(kDisplayWidth)); }
int DispH() { return static_cast<int>(std::lround(kDisplayHeight)); }

std::vector<Frame> LoadFrames() {
    std::vector<Frame> frames;
    HMODULE mod = GetModuleHandle(nullptr);
    ComPtr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))))
        return frames;

    int dispW = DispW();
    int dispH = DispH();

    for (int i = 0; i < kFrameCount; ++i) {
        HRSRC res = FindResourceW(mod, MAKEINTRESOURCE(IDR_FRAME_FIRST + i), RT_RCDATA);
        HGLOBAL data = res ? LoadResource(mod, res) : nullptr;
        void* ptr = data ? LockResource(data) : nullptr;
        DWORD size = res ? SizeofResource(mod, res) : 0;
        if (!ptr || !size) continue;

        ComPtr<IWICStream> stream;
        factory->CreateStream(&stream);
        if (!stream || FAILED(stream->InitializeFromMemory(static_cast<BYTE*>(ptr), size))) continue;

        ComPtr<IWICBitmapDecoder> decoder;
        if (FAILED(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnLoad, &decoder)))
            continue;
        ComPtr<IWICBitmapFrameDecode> wicFrame;
        if (FAILED(decoder->GetFrame(0, &wicFrame))) continue;

        ComPtr<IWICBitmapScaler> scaler;
        factory->CreateBitmapScaler(&scaler);
        if (!scaler ||
            FAILED(scaler->Initialize(wicFrame.Get(), dispW, dispH, WICBitmapInterpolationModeFant)))
            continue;

        ComPtr<IWICFormatConverter> converter;
        factory->CreateFormatConverter(&converter);
        if (!converter ||
            FAILED(converter->Initialize(scaler.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone,
                                          nullptr, 0, WICBitmapPaletteTypeCustom)))
            continue;

        Frame frame;
        UINT stride = static_cast<UINT>(dispW) * 4;
        frame.pixels.resize(static_cast<size_t>(stride) * dispH);
        if (FAILED(converter->CopyPixels(nullptr, stride, static_cast<UINT>(frame.pixels.size()),
                                          frame.pixels.data())))
            continue;
        frames.push_back(std::move(frame));
    }
    return frames;
}

const std::vector<Frame>& CachedFrames() {
    static std::vector<Frame> frames = LoadFrames();
    return frames;
}

Frame Mirror(const Frame& source, int width, int height) {
    Frame mirrored;
    mirrored.pixels.resize(source.pixels.size());
    for (int y = 0; y < height; ++y) {
        const BYTE* srcRow = source.pixels.data() + static_cast<size_t>(y) * width * 4;
        BYTE* dstRow = mirrored.pixels.data() + static_cast<size_t>(y) * width * 4;
        for (int x = 0; x < width; ++x) {
            memcpy(dstRow + static_cast<size_t>(x) * 4, srcRow + static_cast<size_t>(width - 1 - x) * 4, 4);
        }
    }
    return mirrored;
}

// The sound is as decorative as the animation: an error here must never
// block the capture. mciSendStringW needs a real file on disk, so the
// embedded mp3 is extracted to temp once.
const std::wstring& SoundPath() {
    static std::wstring path = [] {
        HMODULE mod = GetModuleHandle(nullptr);
        HRSRC res = FindResourceW(mod, MAKEINTRESOURCE(IDR_SOUND_LANCIO), RT_RCDATA);
        HGLOBAL data = res ? LoadResource(mod, res) : nullptr;
        void* ptr = data ? LockResource(data) : nullptr;
        DWORD size = res ? SizeofResource(mod, res) : 0;
        if (!ptr || !size) return std::wstring();

        wchar_t tempDir[MAX_PATH];
        GetTempPathW(MAX_PATH, tempDir);
        std::wstring out = std::wstring(tempDir) + L"AD_Capture_lancio.mp3";
        HANDLE file = CreateFileW(out.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL,
                                   nullptr);
        if (file == INVALID_HANDLE_VALUE) return std::wstring();
        DWORD written = 0;
        WriteFile(file, ptr, size, &written, nullptr);
        CloseHandle(file);
        return out;
    }();
    return path;
}

// The sound is decoded once to PCM (Media Foundation) and played from
// memory with PlaySound: this way speed and lead time are exact (our own
// resampling), instead of relying on MCI's "speed" command, which the
// MPEG driver accepts but does not apply.
struct Pcm {
    std::vector<int16_t> samples;  // interleaved stereo, 44100 Hz, 16 bit
};

constexpr int kSoundRate = 44100;
constexpr int kSoundChannels = 2;

Pcm DecodeMp3(const std::wstring& path) {
    Pcm pcm;
    if (path.empty()) return pcm;
    // Media Foundation is delay-loaded (see CMakeLists.txt): on Windows "N"
    // editions without the Media Feature Pack these DLLs are missing, and the
    // program must still start -- it just stays silent.
    if (!LoadLibraryExW(L"mfplat.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32) ||
        !LoadLibraryExW(L"mfreadwrite.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32))
        return pcm;
    bool comOk = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    if (SUCCEEDED(MFStartup(MF_VERSION))) {
        ComPtr<IMFSourceReader> reader;
        if (SUCCEEDED(MFCreateSourceReaderFromURL(path.c_str(), nullptr, &reader))) {
            ComPtr<IMFMediaType> type;
            MFCreateMediaType(&type);
            type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
            type->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
            type->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, kSoundChannels);
            type->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, kSoundRate);
            type->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
            type->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, kSoundChannels * 2);
            type->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, kSoundRate * kSoundChannels * 2);
            if (SUCCEEDED(reader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_AUDIO_STREAM, nullptr, type.Get()))) {
                for (;;) {
                    DWORD flags = 0;
                    ComPtr<IMFSample> sample;
                    if (FAILED(reader->ReadSample(MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, nullptr, &flags, nullptr,
                                                   &sample)))
                        break;
                    if (sample) {
                        ComPtr<IMFMediaBuffer> buffer;
                        if (SUCCEEDED(sample->ConvertToContiguousBuffer(&buffer))) {
                            BYTE* data = nullptr;
                            DWORD length = 0;
                            if (SUCCEEDED(buffer->Lock(&data, nullptr, &length))) {
                                const auto* p = reinterpret_cast<const int16_t*>(data);
                                pcm.samples.insert(pcm.samples.end(), p, p + length / 2);
                                buffer->Unlock();
                            }
                        }
                    }
                    if (flags & MF_SOURCE_READERF_ENDOFSTREAM) break;
                }
            }
        }
    }
    if (comOk) CoUninitialize();
    return pcm;
}

const Pcm& DecodedSound() {
    static Pcm pcm = DecodeMp3(SoundPath());
    return pcm;
}

// In-memory WAV: the sound resampled at `speed` (linear, also changes
// the pitch like a sped-up tape) with the first skipMs milliseconds
// of the result removed.
std::vector<BYTE> BuildWav(const Pcm& pcm, double speed, double skipMs) {
    size_t frames = pcm.samples.size() / kSoundChannels;
    if (frames < 2) return {};
    size_t outFrames = static_cast<size_t>(static_cast<double>(frames) / speed);
    size_t skip = static_cast<size_t>(skipMs * kSoundRate / 1000.0);
    if (skip >= outFrames) return {};
    size_t n = outFrames - skip;
    uint32_t dataBytes = static_cast<uint32_t>(n * kSoundChannels * 2);

    std::vector<BYTE> wav(44 + dataBytes);
    auto put32 = [&](size_t at, uint32_t v) { memcpy(wav.data() + at, &v, 4); };
    auto put16 = [&](size_t at, uint16_t v) { memcpy(wav.data() + at, &v, 2); };
    memcpy(wav.data(), "RIFF", 4);
    put32(4, 36 + dataBytes);
    memcpy(wav.data() + 8, "WAVEfmt ", 8);
    put32(16, 16);
    put16(20, 1);
    put16(22, kSoundChannels);
    put32(24, kSoundRate);
    put32(28, kSoundRate * kSoundChannels * 2);
    put16(32, kSoundChannels * 2);
    put16(34, 16);
    memcpy(wav.data() + 36, "data", 4);
    put32(40, dataBytes);

    auto* out = reinterpret_cast<int16_t*>(wav.data() + 44);
    for (size_t i = 0; i < n; ++i) {
        double pos = static_cast<double>(i + skip) * speed;
        size_t i0 = std::min(static_cast<size_t>(pos), frames - 1);
        size_t i1 = std::min(i0 + 1, frames - 1);
        double frac = pos - static_cast<double>(i0);
        for (int ch = 0; ch < kSoundChannels; ++ch) {
            double a = pcm.samples[i0 * kSoundChannels + ch];
            double b = pcm.samples[i1 * kSoundChannels + ch];
            out[i * kSoundChannels + ch] = static_cast<int16_t>(std::lround(a + (b - a) * frac));
        }
    }
    return wav;
}

// The sound is never cut: anticipoMs > 0 starts the character after
// the sound (handled by Play), anticipoMs < 0 starts the sound after the
// character (here). speed > 1: faster, the explosion comes sooner.
void PlaySoundBlast(double anticipoMs, double speed) {
    ULONGLONG t0 = GetTickCount64();
    std::thread([anticipoMs, speed, t0] {
        const Pcm& pcm = DecodedSound();
        if (pcm.samples.empty()) return;
        auto wav = std::make_shared<std::vector<BYTE>>(BuildWav(pcm, speed, 0));
        if (wav->empty()) return;
        // Decoding and resampling count toward the wait: the delay is measured from the
        // moment of the hit, not from when the sound is ready.
        double delay = anticipoMs < 0 ? -anticipoMs : 0;
        double elapsed = static_cast<double>(GetTickCount64() - t0);
        if (elapsed < delay) Sleep(static_cast<DWORD>(delay - elapsed));

        static std::mutex lock;
        static std::shared_ptr<std::vector<BYTE>> current;  // must live as long as it plays
        std::lock_guard<std::mutex> guard(lock);
        PlaySoundW(nullptr, nullptr, 0);
        current = wav;
        PlaySoundW(reinterpret_cast<LPCWSTR>(current->data()), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
    }).detach();
}

constexpr UINT_PTR kTimerStart = 2;

struct BlastState {
    const std::vector<Frame>* frames = nullptr;  // shared cache, or mirroredOwned below
    std::vector<Frame> mirroredOwned;
    int frameIndex = 0;
    int dispW = 0;
    int dispH = 0;
    void* dibBits = nullptr;
    HBITMAP dibBitmap = nullptr;
    HDC memDC = nullptr;
    std::function<void()> dopo;
    bool doneCalled = false;
    UINT frameIntervalMs = 0;
};

void DrawFrame(HWND hwnd, BlastState* state, int index) {
    const Frame& frame = (*state->frames)[index];
    memcpy(state->dibBits, frame.pixels.data(), frame.pixels.size());

    RECT wr{};
    GetWindowRect(hwnd, &wr);
    POINT winPos{wr.left, wr.top};
    POINT srcPt{0, 0};
    SIZE size{state->dispW, state->dispH};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    UpdateLayeredWindow(hwnd, nullptr, &winPos, &size, state->memDC, &srcPt, 0, &blend, ULW_ALPHA);
}

void FinishAnim(HWND hwnd) {
    auto* state = reinterpret_cast<BlastState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (state) {
        KillTimer(hwnd, 1);
        if (!state->doneCalled) {
            state->doneCalled = true;
            if (state->dopo) state->dopo();
        }
    }
    DestroyWindow(hwnd);
}

LRESULT CALLBACK BlastWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* state = reinterpret_cast<BlastState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_TIMER: {
            if (!state) return 0;
            if (wParam == kTimerStart) {
                // The sound started first: now the character enters.
                KillTimer(hwnd, kTimerStart);
                DrawFrame(hwnd, state, 0);
                ShowWindow(hwnd, SW_SHOWNOACTIVATE);
                state->frameIndex = 1;  // frame 0 is already on screen
                SetTimer(hwnd, 1, state->frameIntervalMs, nullptr);
                return 0;
            }
            DrawFrame(hwnd, state, state->frameIndex);
            ++state->frameIndex;
            if (state->frameIndex >= static_cast<int>(state->frames->size())) {
                FinishAnim(hwnd);
            }
            return 0;
        }
        case WM_DESTROY: {
            if (state) {
                if (state->dibBitmap) DeleteObject(state->dibBitmap);
                if (state->memDC) DeleteDC(state->memDC);
                SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
                delete state;
            }
            return 0;
        }
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void RegisterBlastClassOnce(HINSTANCE instance) {
    static bool done = false;
    if (done) return;
    WNDCLASSW wc{};
    wc.lpfnWndProc = BlastWndProc;
    wc.hInstance = instance;
    wc.lpszClassName = L"AD_Capture_Blast";
    RegisterClassW(&wc);
    done = true;
}

}  // namespace

#ifdef _DEBUG
bool WriteSoundForTest(const wchar_t* path, double velocita, double /*anticipoMs*/) {
    const Pcm& pcm = DecodedSound();
    auto wav = BuildWav(pcm, velocita, 0);
    if (wav.empty()) return false;
    HANDLE file = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    WriteFile(file, wav.data(), static_cast<DWORD>(wav.size()), &written, nullptr);
    CloseHandle(file);
    return true;
}
#endif

void Play(RECT selection, RECT monitorBounds, bool mostraPersonaggio, double velocita, bool audioAttivo,
          double anticipoAudioMs, double velocitaEsplosione, std::function<void()> dopo) {
    if (audioAttivo) PlaySoundBlast(anticipoAudioMs, std::clamp(velocitaEsplosione, 0.25, 4.0));

    if (!mostraPersonaggio) {
        if (dopo) dopo();
        return;
    }

    double monitorW = monitorBounds.right - monitorBounds.left;
    double monitorH = monitorBounds.bottom - monitorBounds.top;
    const auto& cached = CachedFrames();
    if (monitorW <= 0 || monitorH <= 0 || cached.empty()) {
        if (dopo) dopo();
        return;
    }

    int dispW = DispW();
    int dispH = DispH();

    // The character sits just beside the selection (normally on the left,
    // on the right and mirrored if the selection is in the left half of the
    // screen, otherwise it would end up off-monitor).
    double relLeft = selection.left - monitorBounds.left;
    double relTop = selection.top - monitorBounds.top;
    double selW = selection.right - selection.left;
    double selH = selection.bottom - selection.top;
    double targetY = relTop + selH / 2.0;
    double targetX = relLeft + selW / 2.0;

    bool specchiato = targetX < monitorW / 2.0;
    double characterLeft = specchiato ? std::clamp(relLeft + selW + 12, 4.0, monitorW - dispW - 4.0)
                                       : std::clamp(relLeft - dispW - 12, 4.0, monitorW - dispW - 4.0);
    double characterTop = std::clamp(targetY - dispH / 2.0, 4.0, monitorH - dispH - 4.0);

    auto* state = new BlastState();
    state->dispW = dispW;
    state->dispH = dispH;
    if (specchiato) {
        state->mirroredOwned.reserve(cached.size());
        for (auto& f : cached) state->mirroredOwned.push_back(Mirror(f, dispW, dispH));
        state->frames = &state->mirroredOwned;
    } else {
        state->frames = &cached;
    }
    state->dopo = std::move(dopo);

    HINSTANCE instance = GetModuleHandle(nullptr);
    RegisterBlastClassOnce(instance);

    HWND hwnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE |
                                     WS_EX_TOPMOST,
                                 L"AD_Capture_Blast", L"", WS_POPUP, 0, 0, dispW, dispH, nullptr, nullptr, instance,
                                 nullptr);
    if (!hwnd) {
        auto callback = state->dopo;
        delete state;
        if (callback) callback();
        return;
    }
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = dispW;
    bmi.bmiHeader.biHeight = -dispH;  // top-down: same convention as the rest of the project
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    state->memDC = CreateCompatibleDC(nullptr);
    state->dibBitmap = CreateDIBSection(state->memDC, &bmi, DIB_RGB_COLORS, &state->dibBits, nullptr, 0);
    SelectObject(state->memDC, state->dibBitmap);

    int screenLeft = static_cast<int>(monitorBounds.left + std::lround(characterLeft));
    int screenTop = static_cast<int>(monitorBounds.top + std::lround(characterTop));
    MoveWindow(hwnd, screenLeft, screenTop, dispW, dispH, FALSE);

    double totalSeconds = kBaseTotalSeconds / std::clamp(velocita, 0.25, 4.0);
    state->frameIntervalMs = static_cast<UINT>(std::max(1.0, (totalSeconds * 1000.0) / kFrameCount));

    // Positive lead: the sound has already started, the character enters later.
    if (audioAttivo && anticipoAudioMs > 0) {
        SetTimer(hwnd, kTimerStart, static_cast<UINT>(anticipoAudioMs), nullptr);
        return;
    }
    DrawFrame(hwnd, state, 0);
    ShowWindow(hwnd, SW_SHOWNOACTIVATE);
    state->frameIndex = 1;  // frame 0 is already on screen
    SetTimer(hwnd, 1, state->frameIntervalMs, nullptr);
}

}  // namespace EnergyBlast
