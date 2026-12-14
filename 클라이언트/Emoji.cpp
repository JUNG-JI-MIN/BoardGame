#include "Emoji.h"
#include "RoomResources.h"
#include <wincodec.h>
#include <d3d11.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <numbers>
#include <stdexcept>
#include <string>

using Microsoft::WRL::ComPtr;

namespace {
void Check(HRESULT result, const char* operation)
{
    if (FAILED(result)) throw std::runtime_error(operation);
}
}

int EmojiWheel::Count() const
{
    return static_cast<int>(std::find(slots.begin(), slots.end(), 0) - slots.begin());
}

float EmojiWheel::Radius(float width, float height)
{
    return std::min(164.f, std::min(width, height) * .29f);
}

void EmojiWheel::Point(float dx, float dy, float radius)
{
    const int count = Count();
    if (!count || std::hypot(dx, dy) < radius * .30f) {
        selected = -1;
        return;
    }
    const float turns = std::atan2(dx, -dy) / (2 * std::numbers::pi_v<float>);
    selected = (static_cast<int>(std::round(turns * count)) + count) % count;
}

PngPixels LoadEmbeddedPng(int resourceId)
{
    PngPixels png;
    struct ComApartment {
        HRESULT result = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        ~ComApartment() { if (SUCCEEDED(result)) CoUninitialize(); }
    } apartment;
    if (apartment.result != RPC_E_CHANGED_MODE) {
        Check(apartment.result, "Initialize image decoder");
    }
    const auto module = GetModuleHandleW(nullptr);
    const auto resource = FindResourceW(module, MAKEINTRESOURCEW(resourceId), RT_RCDATA);
    const auto data = resource ? LoadResource(module, resource) : nullptr;
    auto* bytes = data ? static_cast<BYTE*>(LockResource(data)) : nullptr;
    if (!bytes) {
        throw std::runtime_error("Missing image");
    }

    ComPtr<IWICImagingFactory> factory;
    Check(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                           IID_PPV_ARGS(factory.GetAddressOf())), "Create image decoder");
    ComPtr<IWICStream> stream;
    Check(factory->CreateStream(stream.GetAddressOf()), "Create image stream");
    Check(stream->InitializeFromMemory(bytes, SizeofResource(module, resource)), "Read image from resources");
    ComPtr<IWICBitmapDecoder> decoder;
    Check(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnLoad,
                                           decoder.GetAddressOf()), "Decode image");
    ComPtr<IWICBitmapFrameDecode> frame;
    Check(decoder->GetFrame(0, frame.GetAddressOf()), "Read image frame");
    ComPtr<IWICFormatConverter> converter;
    Check(factory->CreateFormatConverter(converter.GetAddressOf()), "Create image converter");
    Check(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone,
                                nullptr, 0, WICBitmapPaletteTypeCustom), "Convert image with alpha");
    Check(converter->GetSize(&png.width, &png.height), "Read image dimensions");
    constexpr UINT maxDimension = D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION;
    if (png.width == 0 || png.height == 0 ||
        png.width > maxDimension || png.height > maxDimension) {
        throw std::runtime_error("Invalid dimensions");
    }
    const UINT pitch = png.width * 4;
    const UINT size = pitch * png.height;
    png.bytes.resize(size);
    Check(converter->CopyPixels(nullptr, pitch, size, png.bytes.data()), "Read pixels");
    return png;
}

const PngPixels& EmojiPixels(int id)
{
    static_assert(IDR_EMOJI_16 - IDR_EMOJI_01 + 1 == lobby::EmojiCount);
    static std::array<PngPixels, lobby::EmojiCount> images;
    auto& image = images.at(id - 1);
    if (image.bytes.empty()) image = LoadEmbeddedPng(IDR_EMOJI_01 + id - 1);
    return image;
}

void DrawEmojiButton(const DRAWITEMSTRUCT& item, const EmojiSlots& slots)
{
    const int id = item.CtlID - IDC_EMOJI_FIRST + 1;
    const auto it = std::find(slots.begin(), slots.end(), id);
    const bool picked = it != slots.end();
    const HDC dc = item.hDC;
    RECT rect = item.rcItem;
    const auto brush = static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
    SetDCBrushColor(dc, picked ? RGB(28, 122, 112) : RGB(209, 211, 213));
    FillRect(dc, &rect, brush);
    InflateRect(&rect, -2, -2);
    SetDCBrushColor(dc, picked ? RGB(217, 245, 235) : RGB(255, 255, 255));
    FillRect(dc, &rect, brush);
    const auto& png = EmojiPixels(id);
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = png.width;
    info.bmiHeader.biHeight = -static_cast<LONG>(png.height);
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HBITMAP bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    HDC source = CreateCompatibleDC(dc);
    if (bitmap && source) {
        std::memcpy(bits, png.bytes.data(), png.bytes.size());
        const auto old = SelectObject(source, bitmap);
        const int edge = rect.bottom - rect.top - 2;
        AlphaBlend(dc, (rect.right + rect.left - edge) / 2, rect.top + 1, edge, edge,
                   source, 0, 0, png.width, png.height, {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA});
        SelectObject(source, old);
    }
    if (source) DeleteDC(source);
    if (bitmap) DeleteObject(bitmap);
    if (picked) {
        const auto number = std::to_wstring(1 + (it - slots.begin()));
        SetTextColor(dc, RGB(255, 255, 255));
        SetBkColor(dc, RGB(28, 122, 112));
        TextOutW(dc, 2, 2, number.c_str(), 1);
    }
    if (item.itemState & ODS_FOCUS) DrawFocusRect(dc, &rect);
}
