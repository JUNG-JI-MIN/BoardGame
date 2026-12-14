#include "Emoji.h"
#include "RoomResources.h"
#include <wincodec.h>
#include <d3d11.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

using Microsoft::WRL::ComPtr;

namespace {
void Check(HRESULT result, const char* operation)
{
    if (FAILED(result)) throw std::runtime_error(operation);
}
}

float EmojiWheel::Radius(float width, float height)
{
    return std::min(164.f, std::min(width, height) * .29f);
}

void EmojiWheel::Open(POINT cursor, float width, float height, const EmojiSlots& equipped)
{
    slots = equipped;
    origin = cursor;
    active = true;
    opened = Clock::now();
    selected = -1;
    radius = Radius(width, height);
    constexpr float pi = std::numbers::pi_v<float>;
    start = 0;
    step = 2 * pi / slots.size();

    // Near an edge, fan into the available space without moving the cursor.
    const float x = static_cast<float>(cursor.x), y = static_cast<float>(cursor.y);
    const float distance = std::min({x, width - x, y, height - y});
    if (distance >= 132.f) {
        radius = std::min(radius, distance / 1.4f);
        return;
    }
    const float margin = radius * 1.37f;
    const bool side = std::min(x, width - x) < margin;
    const bool end = std::min(y, height - y) < margin;
    if (!side && !end) return;
    const float inward = std::atan2(side ? (x < width/2 ? 1.f : -1.f) : 0.f,
                                    end ? (y < height/2 ? -1.f : 1.f) : 0.f);
    radius = std::min(std::min(width, height) * .48f, side && end ? 280.f : 202.f);
    if (side != end) {
        const float available = side ? std::min(y, height-y) : std::min(x, width-x);
        radius = std::min(radius, available * .82f);
    }
    step = (side && end ? pi/2 : pi) / slots.size();
    start = inward - 4 * step;
}

void EmojiWheel::Point(POINT cursor)
{
    const float dx = static_cast<float>(cursor.x - origin.x);
    const float dy = static_cast<float>(cursor.y - origin.y);
    selected = -1;
    if (std::hypot(dx, dy) < radius * .30f) return;
    const float direction = std::atan2(dx, -dy);
    for (int i = 0; i < static_cast<int>(slots.size()); ++i) {
        const float delta = std::remainder(direction - Angle(i), 2 * std::numbers::pi_v<float>);
        if (std::abs(delta) <= step * .5f) {
            if (slots[i]) selected = i;
            break;
        }
    }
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
