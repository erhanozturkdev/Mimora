#include "ui/picture_file.h"

#ifdef _WIN32
#include <windows.h>
// After windows.h
#include <wincodec.h>
#include <wrl/client.h>
#endif

namespace mimora {

#ifdef _WIN32

QImage readPicture(const QString& path) {
    using Microsoft::WRL::ComPtr;
    constexpr UINT kLargestSide = 10000;

    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    QImage image;
    {
        ComPtr<IWICImagingFactory> factory;
        ComPtr<IWICBitmapDecoder> decoder;
        ComPtr<IWICBitmapFrameDecode> frame;
        ComPtr<IWICFormatConverter> converter;
        UINT width = 0, height = 0;
        const std::wstring file = path.toStdWString();
        if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                       IID_PPV_ARGS(&factory))) &&
            SUCCEEDED(factory->CreateDecoderFromFilename(
                file.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder)) &&
            SUCCEEDED(decoder->GetFrame(0, &frame)) &&
            SUCCEEDED(factory->CreateFormatConverter(&converter)) &&
            SUCCEEDED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppBGRA,
                                            WICBitmapDitherTypeNone, nullptr, 0.0,
                                            WICBitmapPaletteTypeCustom)) &&
            SUCCEEDED(converter->GetSize(&width, &height)) && width > 0 && height > 0 &&
            width <= kLargestSide && height <= kLargestSide) {
            QImage pixels(static_cast<int>(width), static_cast<int>(height), QImage::Format_ARGB32);
            if (!pixels.isNull() && SUCCEEDED(converter->CopyPixels(
                                        nullptr, static_cast<UINT>(pixels.bytesPerLine()),
                                        static_cast<UINT>(pixels.sizeInBytes()), pixels.bits()))) {
                image = pixels;
            }
        }
    }
    if (SUCCEEDED(com)) CoUninitialize();
    return image;
}

#else

QImage readPicture(const QString& path) {
    return QImage(path).convertToFormat(QImage::Format_ARGB32);
}

#endif

}  // namespace mimora
