#include "PngWriter.h"
#include <wincodec.h>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;

bool SaveBitmapAsPng(HBITMAP bitmap, const std::wstring& path) {
    BITMAP info{};
    if (!GetObject(bitmap, sizeof(info), &info)) return false;

    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    bool comInitializedHere = SUCCEEDED(hr);

    bool ok = false;
    {
        // The COM interfaces live in this block: they are released (and the file
        // closed) before CoUninitialize, not after.
        ComPtr<IWICImagingFactory> factory;
        if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                        IID_PPV_ARGS(&factory)))) {
            // BGR without alpha: the shot comes from the screen (alpha channel at
            // zero, not meaningful), a PNG with alpha 0 would come out
            // transparent everywhere. The PNG encoder does not write 32bppBGR: we
            // go through a WIC bitmap and WriteSource, which converts by itself
            // (writing 32-bit pixels "by hand" into a 24-bit frame
            // shifted every row and the file came out with green stripes).
            ComPtr<IWICBitmap> source;
            ComPtr<IWICStream> stream;
            factory->CreateStream(&stream);
            if (SUCCEEDED(factory->CreateBitmapFromMemory(
                    info.bmWidth, info.bmHeight, GUID_WICPixelFormat32bppBGR, info.bmWidthBytes,
                    info.bmWidthBytes * info.bmHeight, static_cast<BYTE*>(info.bmBits), &source)) &&
                stream && SUCCEEDED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE))) {
                ComPtr<IWICBitmapEncoder> encoder;
                factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder);
                if (encoder && SUCCEEDED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache))) {
                    ComPtr<IWICBitmapFrameEncode> frame;
                    if (SUCCEEDED(encoder->CreateNewFrame(&frame, nullptr)) && SUCCEEDED(frame->Initialize(nullptr)) &&
                        SUCCEEDED(frame->WriteSource(source.Get(), nullptr)) && SUCCEEDED(frame->Commit()) &&
                        SUCCEEDED(encoder->Commit())) {
                        ok = true;
                    }
                }
            }
        }
    }

    if (comInitializedHere) CoUninitialize();
    return ok;
}
