#include "RoomRenderer.h"
#include "LobbyScene.h"
#include "ChessScene.h"
#include "OmokScene.h"
#include "RummikubScene.h"
#include "RoomGeometry.h"
#include "RoomResources.h"
#include "RoomShadowData.h"

#include <d2d1.h>
#include <d3d11.h>
#include <dwrite.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <format>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

using Microsoft::WRL::ComPtr;
using namespace DirectX;

namespace {
constexpr DXGI_FORMAT BackFormat = DXGI_FORMAT_B8G8R8A8_UNORM;

void Check(HRESULT result, std::string_view operation)
{
    if (FAILED(result)) {
        throw std::runtime_error(std::format("{} (0x{:08X})", operation, static_cast<unsigned>(result)));
    }
}

struct FrameConstants {
    XMFLOAT4X4 viewProjection;
    XMFLOAT4 eye;
    XMFLOAT4 lampPosition;
    XMFLOAT4 lampColor;
    XMFLOAT4 shadowOrigin;
    XMFLOAT4 shadowInverseExtent;
};

static_assert(sizeof(FrameConstants) % 16 == 0 && sizeof(ModelConstants) % 16 == 0);

struct SeatLayout {
    std::vector<Object> chairs;
    std::array<std::vector<Object>, lobby::MaxRoomSeats> players;
};

struct HeadTransform {
    RoomHeadPose pose{};
    XMFLOAT4X4 matrix{};
    std::uint64_t revision = 0;
};

struct ViewportRay { XMFLOAT3 start, end; };
struct PlayerLink { std::size_t seat; D2D1_RECT_F area; };
using Occupancy = std::array<bool, lobby::MaxRoomSeats>;

bool SamePosition(const XMFLOAT3& a, const XMFLOAT3& b)
{
    return a.x == b.x && a.y == b.y && a.z == b.z;
}

}

class RoomRenderer::Resources {
public:
    explicit Resources(HWND viewport);
    void Resize(UINT width, UINT height);
    RoomWorld World(std::size_t capacity, std::optional<lobby::Game> game, bool preview) const;
    void BeginFrame(const LobbyView& lobby, const RoomCamera& camera, std::span<const RoomHeadPose> headPoses);
    void SetPipeline(RoomPass pass);
    void Draw(const Object& object);
    void Draw(const RoomObject& object);
    bool EndFrame(const LobbyView& lobby, int hiddenSeat, bool showPlayerLinks,
                  std::span<const RoomWorldLabel> labels, std::optional<RoomKeyHint> keyHint);
    bool DrawCanvas(const LobbyView& lobby, const RoomCanvas& draw);
    RoomCamera Camera() const { return camera_; }
    std::optional<XMFLOAT3> PointOnPlane(POINT point, float height) const;
    std::optional<std::size_t> PlayerAt(POINT point) const;

private:
    void CreateDevice(HWND viewport);
    void CreateFrameResources();
    void LoadBakedShadows();
    void CreateAssets();
    Object UploadObject(const RoomObject& object);
    std::vector<Object> UploadObjects(std::span<const RoomObject> objects);
    void UpdateHead(std::size_t index, RoomHeadPose pose, std::size_t capacity, bool layoutChanged);
    void CreateText();
    void CreateTargets();
    void CreateTextTarget();
    ComPtr<ID3D11Buffer> Buffer(UINT bytes, UINT bind, const void* data = nullptr, bool writable = false);
    Mesh UploadMesh(const RoomMeshData& mesh);
    ComPtr<ID3D11ShaderResourceView> LoadDds(UINT resourceId, DXGI_FORMAT format);
    void SetViewport(UINT width, UINT height);
    const Mesh& ResolveMesh(RoomMeshRef ref) const;
    const Material* ResolveMaterial(const RoomObject& object) const;
    std::vector<Mesh> LoadMeshResource(std::uint16_t id);
    std::optional<ViewportRay> Ray(POINT point) const;
    void DrawOverlay(const LobbyView& lobby, CXMMATRIX viewProjection, int hiddenSeat, bool showPlayerLinks,
                     std::span<const RoomWorldLabel> labels, std::optional<RoomKeyHint> keyHint);
    void DrawKeyHint(const RoomKeyHint& hint);
    void DrawPlayerLinks(const LobbyView& lobby);
    void DrawLabel(std::wstring_view text, D2D1_RECT_F bounds, bool bubble);
    void LoadDefeatBadge();
    void DrawEmojis(const LobbyView& lobby);
    void DrawSettings(const SettingsPanel& settings);
    ComPtr<IDWriteTextFormat> settingsTitle_;
    void DrawEmoji(int id, float x, float y, float half, float opacity);
    std::array<ComPtr<ID2D1Bitmap>, lobby::EmojiCount> emojiImages_;
    void DrawDefeatBadge(std::size_t index, CXMMATRIX viewProjection, float opacity);

    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext> context_;
    ComPtr<IDXGISwapChain> swapChain_;
    ComPtr<ID3D11RenderTargetView> target_;
    ComPtr<ID3D11DepthStencilView> depth_;
    std::array<ComPtr<ID3D11ShaderResourceView>, room_shadows::LayoutCount> bakedShadows_;
    std::unique_ptr<RoomPipelines> pipelines_;
    std::optional<RoomPass> boundPass_;
    ComPtr<ID3D11SamplerState> sampler_;
    ComPtr<ID3D11SamplerState> visibilitySampler_;
    ComPtr<ID3D11Buffer> frameBuffer_;
    ComPtr<ID3D11Buffer> propBuffer_;
    Mesh box_;
    Mesh cylinder_;
    Mesh sphere_;
    std::unordered_map<std::uint16_t, std::vector<Mesh>> meshAssets_;
    std::array<Material, static_cast<std::size_t>(RoomMaterial::Count)> materials_;
    std::vector<Object> room_;
    std::array<SeatLayout, room_shadows::LayoutCount> layouts_;
    std::vector<Object> chessBoard_;
    std::vector<Object> chessStartingPieces_;
    std::vector<Object> omokBoard_;
    std::vector<Object> rummikubTable_;
    std::size_t seatCount_ = 0;
    RenderBindings bindings_;

    ComPtr<ID2D1Factory> textFactory_;
    ComPtr<IDWriteFactory> writeFactory_;
    ComPtr<IDWriteTextFormat> textFormat_;
    ComPtr<IDWriteTextFormat> iconFormat_;
    ComPtr<ID2D1RenderTarget> textTarget_;
    ComPtr<ID2D1SolidColorBrush> textBrush_;
    ComPtr<ID2D1SolidColorBrush> labelBrush_;
    ComPtr<ID2D1Bitmap> defeatBadge_;
    D2D1_SIZE_U defeatBadgeSize_{};
    std::vector<BYTE> defeatBadgePixels_;

    UINT width_ = 0;
    UINT height_ = 0;
    Occupancy pickSeats_{};
    std::array<HeadTransform, lobby::MaxRoomSeats> heads_;
    std::vector<PlayerLink> playerLinks_;
    RoomCamera camera_{{2.17f, 2.12f, 3.62f}, {0, 1.12f, 0}};
    XMFLOAT4X4 viewProjection_{};
    mutable std::optional<XMFLOAT4X4> inverseViewProjection_;
    bool hasFrame_ = false;
};

RoomRenderer::Resources::Resources(HWND viewport)
{
    RECT client{};
    GetClientRect(viewport, &client);
    width_ = static_cast<UINT>(std::max(1L, client.right));
    height_ = static_cast<UINT>(std::max(1L, client.bottom));
    CreateDevice(viewport);
    pipelines_ = std::make_unique<RoomPipelines>(*device_.Get());
    CreateFrameResources();
    LoadBakedShadows();
    CreateAssets();
    CreateText();
    LoadDefeatBadge();
    CreateTargets();
}

void RoomRenderer::Resources::CreateDevice(HWND viewport)
{
    DXGI_SWAP_CHAIN_DESC swap{};
    swap.BufferDesc.Width = width_;
    swap.BufferDesc.Height = height_;
    swap.BufferDesc.Format = BackFormat;
    swap.SampleDesc.Count = 1;
    swap.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    swap.BufferCount = 1;
    swap.OutputWindow = viewport;
    swap.Windowed = TRUE;
    swap.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
    constexpr D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    const auto create = [&](D3D_DRIVER_TYPE driver) {
        return D3D11CreateDeviceAndSwapChain(nullptr, driver, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
            &level, 1, D3D11_SDK_VERSION, &swap, swapChain_.ReleaseAndGetAddressOf(),
            device_.ReleaseAndGetAddressOf(), nullptr, context_.ReleaseAndGetAddressOf());
    };
    if (FAILED(create(D3D_DRIVER_TYPE_HARDWARE))) {
        Check(create(D3D_DRIVER_TYPE_WARP), "D3D11CreateDeviceAndSwapChain");
    }
    ComPtr<IDXGIFactory> factory;
    if (SUCCEEDED(swapChain_->GetParent(IID_PPV_ARGS(factory.GetAddressOf())))) {
        factory->MakeWindowAssociation(GetAncestor(viewport, GA_ROOT), DXGI_MWA_NO_ALT_ENTER);
    }
}

void RoomRenderer::Resources::CreateFrameResources()
{
    frameBuffer_ = Buffer(sizeof(FrameConstants), D3D11_BIND_CONSTANT_BUFFER);
    propBuffer_ = Buffer(sizeof(ModelConstants), D3D11_BIND_CONSTANT_BUFFER);
    D3D11_SAMPLER_DESC sample{};
    sample.Filter = D3D11_FILTER_ANISOTROPIC;
    sample.AddressU = sample.AddressV = sample.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    sample.MaxAnisotropy = 8;
    sample.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sample.MaxLOD = D3D11_FLOAT32_MAX;
    Check(device_->CreateSamplerState(&sample, sampler_.GetAddressOf()), "Create material sampler");
    sample.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
    sample.AddressU = sample.AddressV = sample.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sample.MaxAnisotropy = 1;
    Check(device_->CreateSamplerState(&sample, visibilitySampler_.GetAddressOf()), "Create baked visibility sampler");
}

void RoomRenderer::Resources::LoadBakedShadows()
{
    using namespace room_shadows;
    static_assert(MinSeats == lobby::DuelSeats && MaxSeats == lobby::MaxRoomSeats);
    const auto module = GetModuleHandleW(nullptr);
    const auto resource = FindResourceW(module, MAKEINTRESOURCEW(IDR_ROOM_SHADOWS), RT_RCDATA);
    const auto data = resource ? LoadResource(module, resource) : nullptr;
    const auto* bytes = data ? static_cast<const std::uint8_t*>(LockResource(data)) : nullptr;
    if (!bytes || SizeofResource(module, resource) != sizeof(Header) + LayoutCount * VolumeBytes ||
        std::memcmp(bytes, Header.data(), sizeof(Header)) != 0) {
        throw std::runtime_error("Missing or invalid baked room shadows");
    }
    bytes += sizeof(Header);
    D3D11_TEXTURE3D_DESC desc{};
    desc.Width = Width;
    desc.Height = Height;
    desc.Depth = Depth;
    desc.MipLevels = 1;
    desc.Format = DXGI_FORMAT_R8_UNORM;
    desc.Usage = D3D11_USAGE_IMMUTABLE;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    for (auto& view : bakedShadows_) {
        const D3D11_SUBRESOURCE_DATA init{bytes, Width, Width * Height};
        ComPtr<ID3D11Texture3D> texture;
        Check(device_->CreateTexture3D(&desc, &init, texture.GetAddressOf()), "Upload baked room shadows");
        Check(device_->CreateShaderResourceView(texture.Get(), nullptr, view.GetAddressOf()), "Read baked room shadows");
        bytes += VolumeBytes;
    }
}

ComPtr<ID3D11Buffer> RoomRenderer::Resources::Buffer(UINT bytes, UINT bind, const void* data, bool writable)
{
    D3D11_BUFFER_DESC desc{};
    desc.ByteWidth = bytes;
    desc.Usage = data && !writable ? D3D11_USAGE_IMMUTABLE : D3D11_USAGE_DEFAULT;
    desc.BindFlags = bind;
    D3D11_SUBRESOURCE_DATA init{};
    init.pSysMem = data;
    ComPtr<ID3D11Buffer> buffer;
    Check(device_->CreateBuffer(&desc, data ? &init : nullptr, buffer.GetAddressOf()), "Create GPU buffer");
    return buffer;
}

Mesh RoomRenderer::Resources::UploadMesh(const RoomMeshData& mesh)
{
    return {Buffer(static_cast<UINT>(mesh.vertices.size() * sizeof(RoomVertex)),
                   D3D11_BIND_VERTEX_BUFFER, mesh.vertices.data()),
            Buffer(static_cast<UINT>(mesh.indices.size() * sizeof(std::uint32_t)),
                   D3D11_BIND_INDEX_BUFFER, mesh.indices.data()), static_cast<UINT>(mesh.indices.size())};
}

ComPtr<ID3D11ShaderResourceView> RoomRenderer::Resources::LoadDds(UINT resourceId, DXGI_FORMAT format)
{
    const auto module = GetModuleHandleW(nullptr);
    const auto resource = FindResourceW(module, MAKEINTRESOURCEW(resourceId), RT_RCDATA);
    const auto handle = resource ? LoadResource(module, resource) : nullptr;
    const auto* bytes = handle ? static_cast<const BYTE*>(LockResource(handle)) : nullptr;
    // The room assets use single-level RGBA8 DDS files with a DX10 header.
    std::array<UINT, 37> header{};
    const auto length = resource ? SizeofResource(module, resource) : 0;
    if (!bytes || length < sizeof(header)) throw std::runtime_error("Missing DDS texture");
    std::memcpy(header.data(), bytes, sizeof(header));
    const UINT width = header[4], height = header[3];
    if (header[0] != 0x20534444 || header[1] != 124 || header[19] != 32 || header[21] != 0x30315844 ||
        header[32] != static_cast<UINT>(format) || header[33] != 3 || header[35] != 1 || header[7] > 1 ||
        !width || !height || width > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION || height > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION ||
        length - sizeof(header) != static_cast<std::uint64_t>(width) * height * 4) {
        throw std::runtime_error("Unsupported or incomplete room DDS texture");
    }
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = width;
    desc.Height = height;
    desc.ArraySize = desc.SampleDesc.Count = 1;
    desc.Format = format;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    desc.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
    ComPtr<ID3D11Texture2D> texture;
    Check(device_->CreateTexture2D(&desc, nullptr, texture.GetAddressOf()), "Create material texture");
    context_->UpdateSubresource(texture.Get(), 0, nullptr, bytes + sizeof(header), width * 4, 0);
    ComPtr<ID3D11ShaderResourceView> view;
    Check(device_->CreateShaderResourceView(texture.Get(), nullptr, view.GetAddressOf()), "Create material view");
    context_->GenerateMips(view.Get());
    return view;
}

void RoomRenderer::Resources::CreateAssets()
{
    box_ = UploadMesh(MakeBoxMesh());
    cylinder_ = UploadMesh(MakeCylinderMesh());
    sphere_ = UploadMesh(MakeSphereMesh());
    constexpr std::uint16_t chessMeshes = IDR_CHESS_MESHES;
    meshAssets_.emplace(chessMeshes, LoadMeshResource(chessMeshes));
    constexpr std::uint16_t rummikubGlyphs = IDR_RUMMIKUB_GLYPHS;
    meshAssets_.emplace(rummikubGlyphs, LoadMeshResource(rummikubGlyphs));
    std::unordered_map<unsigned, ComPtr<ID3D11ShaderResourceView>> textures;
    const auto loadTexture = [&](unsigned id, DXGI_FORMAT format) {
        auto [texture, inserted] = textures.try_emplace(id);
        if (inserted) texture->second = LoadDds(id, format);
        return texture->second;
    };
    for (const auto& definition : RoomMaterialDefinitions) {
        const XMFLOAT4 parameters{definition.roughness, definition.metalness, 0, 0};
        materials_[static_cast<std::size_t>(definition.slot)] = {
            loadTexture(definition.albedo, DXGI_FORMAT_R8G8B8A8_UNORM_SRGB),
            loadTexture(definition.normal, DXGI_FORMAT_R8G8B8A8_UNORM),
            Buffer(sizeof(parameters), D3D11_BIND_CONSTANT_BUFFER, &parameters)};
    }
    room_ = UploadObjects(MakeRoomObjects());
    for (std::size_t count = room_shadows::MinSeats; count <= room_shadows::MaxSeats; ++count) {
        auto& layout = layouts_[count - room_shadows::MinSeats];
        for (const auto& object : MakeSeatObjects(count)) {
            auto& group = object.seat < 0 ? layout.chairs : layout.players[static_cast<std::size_t>(object.seat)];
            group.push_back(UploadObject(object));
        }
    }
    chessBoard_ = UploadObjects(ChessBoardGeometry());
    chessStartingPieces_ = UploadObjects(ChessStartingPieces());
    omokBoard_ = UploadObjects(OmokBoardPreview());
    rummikubTable_ = UploadObjects(RummikubTableGeometry());
    playerLinks_.reserve(lobby::MaxRoomSeats);
}

Object RoomRenderer::Resources::UploadObject(const RoomObject& object)
{
    const ModelConstants data{object.world, object.normal, object.tint, object.surface};
    return {object, &ResolveMesh(object.mesh), ResolveMaterial(object),
            Buffer(sizeof(data), D3D11_BIND_CONSTANT_BUFFER, &data, object.head)};
}

std::vector<Object> RoomRenderer::Resources::UploadObjects(std::span<const RoomObject> objects)
{
    std::vector<Object> result;
    result.reserve(objects.size());
    for (const auto& object : objects) {
        result.push_back(UploadObject(object));
    }
    return result;
}

RoomWorld RoomRenderer::Resources::World(std::size_t capacity, std::optional<lobby::Game> game, bool preview) const
{
    const auto& layout = layouts_.at(capacity - room_shadows::MinSeats);
    RoomWorld world{room_, layout.chairs, std::span{layout.players}.first(capacity), {}, {}};
    if (game == lobby::Game::Chess) {
        world.board = chessBoard_;
        if (preview) world.startingPieces = chessStartingPieces_;
    } else if (game == lobby::Game::Omok) {
        world.board = omokBoard_;
    } else if (game == lobby::Game::Rummikub) {
        world.board = rummikubTable_;
    }
    return world;
}

void RoomRenderer::Resources::CreateText()
{
    Check(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, textFactory_.GetAddressOf()), "Create Direct2D factory");
    Check(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                              reinterpret_cast<IUnknown**>(writeFactory_.GetAddressOf())), "Create DirectWrite factory");
    Check(writeFactory_->CreateTextFormat(L"맑은 고딕", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
        DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 14, L"ko-KR", textFormat_.GetAddressOf()),
        "Create player label font");
    Check(textFormat_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER), "Align player labels");
    Check(textFormat_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER), "Align player labels vertically");
    Check(textFormat_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP), "Set player label wrapping");
    const DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
    ComPtr<IDWriteInlineObject> ellipsis;
    Check(writeFactory_->CreateEllipsisTrimmingSign(textFormat_.Get(), ellipsis.GetAddressOf()), "Create label ellipsis");
    Check(textFormat_->SetTrimming(&trim, ellipsis.Get()), "Trim player labels");
    Check(writeFactory_->CreateTextFormat(L"Segoe UI Emoji", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
        DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 29, L"ko-KR", iconFormat_.GetAddressOf()),
        "Create key hint icon font");
    Check(writeFactory_->CreateTextFormat(L"맑은 고딕", nullptr, DWRITE_FONT_WEIGHT_BOLD,
        DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 23, L"ko-KR", settingsTitle_.GetAddressOf()),
        "Create settings font");
    settingsTitle_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    settingsTitle_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    Check(iconFormat_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER), "Align key hint icon");
    Check(iconFormat_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER), "Align key hint icon vertically");
}

void RoomRenderer::Resources::CreateTextTarget()
{
    ComPtr<IDXGISurface> surface;
    Check(swapChain_->GetBuffer(0, IID_PPV_ARGS(surface.GetAddressOf())), "Get text overlay surface");
    const auto props = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(BackFormat, D2D1_ALPHA_MODE_IGNORE), 96, 96);
    Check(textFactory_->CreateDxgiSurfaceRenderTarget(surface.Get(), &props, textTarget_.ReleaseAndGetAddressOf()),
          "Create text overlay target");
    Check(textTarget_->CreateSolidColorBrush(D2D1::ColorF(0.96f, 0.92f, 0.84f),
         textBrush_.ReleaseAndGetAddressOf()), "Create text brush");
    Check(textTarget_->CreateSolidColorBrush(D2D1::ColorF(0.10f, 0.095f, 0.093f, 0.89f),
         labelBrush_.ReleaseAndGetAddressOf()), "Create label background brush");
    const auto bitmap = D2D1::BitmapProperties(D2D1::PixelFormat(BackFormat, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96);
    for (int id = 1; id <= lobby::EmojiCount; ++id) {
        const auto& png = EmojiPixels(id);
        Check(textTarget_->CreateBitmap(D2D1::SizeU(png.width, png.height), png.bytes.data(), png.width * 4,
              &bitmap, emojiImages_[id - 1].ReleaseAndGetAddressOf()), "Create emoji bitmap");
    }
    Check(textTarget_->CreateBitmap(defeatBadgeSize_, defeatBadgePixels_.data(), defeatBadgeSize_.width * 4,
                                    &bitmap, defeatBadge_.ReleaseAndGetAddressOf()), "Create defeat billboard bitmap");
}

void RoomRenderer::Resources::LoadDefeatBadge()
{
    auto png = LoadEmbeddedPng(IDR_DEFEAT_BADGE);
    defeatBadgeSize_ = D2D1::SizeU(png.width, png.height);
    defeatBadgePixels_ = std::move(png.bytes);
}

void RoomRenderer::Resources::CreateTargets()
{
    ComPtr<ID3D11Texture2D> back;
    Check(swapChain_->GetBuffer(0, IID_PPV_ARGS(back.GetAddressOf())), "Get D3D11 back buffer");
    Check(device_->CreateRenderTargetView(back.Get(), nullptr, target_.GetAddressOf()), "Create back buffer view");
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = width_;
    desc.Height = height_;
    desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
    desc.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
    desc.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    ComPtr<ID3D11Texture2D> depth;
    Check(device_->CreateTexture2D(&desc, nullptr, depth.GetAddressOf()), "Create room depth buffer");
    Check(device_->CreateDepthStencilView(depth.Get(), nullptr, depth_.GetAddressOf()), "Create room depth view");
    CreateTextTarget();
}

void RoomRenderer::Resources::Resize(UINT width, UINT height)
{
    if (width == 0 || height == 0 || (width == width_ && height == height_)) {
        return;
    }
    context_->ClearState();
    emojiImages_ = {};
    defeatBadge_.Reset();
    labelBrush_.Reset();
    textBrush_.Reset();
    textTarget_.Reset();
    depth_.Reset();
    target_.Reset();
    Check(swapChain_->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, 0), "Resize room swap chain");
    width_ = width;
    height_ = height;
    hasFrame_ = false;
    CreateTargets();
}

void RoomRenderer::Resources::SetViewport(UINT width, UINT height)
{
    const D3D11_VIEWPORT viewport{0, 0, static_cast<float>(width), static_cast<float>(height), 0, 1};
    context_->RSSetViewports(1, &viewport);
}

void RoomRenderer::Resources::SetPipeline(RoomPass pass)
{
    if (boundPass_ != pass) {
        pipelines_->Get(pass).Bind(*context_.Get());
        boundPass_ = pass;
    }
}

void RoomRenderer::Resources::Draw(const Object& object)
{
    const auto* head = object.Seat() >= 0 ? &heads_[static_cast<std::size_t>(object.Seat())] : nullptr;
    object.Draw(*context_.Get(), bindings_, head ? &head->matrix : nullptr, head ? head->revision : 0);
}

const Mesh& RoomRenderer::Resources::ResolveMesh(RoomMeshRef ref) const
{
    switch (ref.shape) {
    case RoomShape::Asset: return meshAssets_.at(ref.resource).at(ref.index);
    case RoomShape::Sphere: return sphere_;
    case RoomShape::Cylinder: return cylinder_;
    default: return box_;
    }
}

const Material* RoomRenderer::Resources::ResolveMaterial(const RoomObject& object) const
{
    return object.seat >= 0 || object.toon ? nullptr : &materials_[static_cast<std::size_t>(object.material)];
}

std::vector<Mesh> RoomRenderer::Resources::LoadMeshResource(std::uint16_t id)
{
    const auto module = GetModuleHandleW(nullptr);
    const auto resource = FindResourceW(module, MAKEINTRESOURCEW(id), RT_RCDATA);
    const auto data = resource ? LoadResource(module, resource) : nullptr;
    const auto* raw = data ? static_cast<const char*>(LockResource(data)) : nullptr;
    if (!raw) {
        throw std::runtime_error("Missing 3D mesh resource");
    }
    std::string_view bytes(raw, SizeofResource(module, resource));
    if (!bytes.starts_with("BGM1")) {
        throw std::runtime_error("Invalid 3D mesh resource header");
    }
    bytes.remove_prefix(4);
    const auto read = [&bytes](void* target, std::size_t length) {
        if (bytes.size() < length) {
            throw std::runtime_error("Truncated 3D mesh resource");
        }
        std::memcpy(target, bytes.data(), length);
        bytes.remove_prefix(length);
    };
    static_assert(sizeof(RoomVertex) == sizeof(float) * 8);
    std::uint32_t count = 0;
    read(&count, sizeof(count));
    if (count == 0 || count > 64) {
        throw std::runtime_error("Invalid 3D mesh count");
    }
    std::vector<Mesh> meshes;
    meshes.reserve(count);
    for (std::uint32_t index = 0; index < count; ++index) {
        std::uint32_t vertices = 0;
        std::uint32_t indices = 0;
        read(&vertices, sizeof(vertices));
        read(&indices, sizeof(indices));
        if (vertices == 0 || indices == 0 || indices % 3 != 0 ||
            static_cast<std::size_t>(vertices) * sizeof(RoomVertex) +
                    static_cast<std::size_t>(indices) * sizeof(std::uint32_t) > bytes.size()) {
            throw std::runtime_error("Invalid 3D mesh size");
        }
        RoomMeshData mesh;
        mesh.vertices.resize(vertices);
        mesh.indices.resize(indices);
        read(mesh.vertices.data(), mesh.vertices.size() * sizeof(RoomVertex));
        read(mesh.indices.data(), mesh.indices.size() * sizeof(std::uint32_t));
        if (std::any_of(mesh.indices.begin(), mesh.indices.end(), [vertices](auto i) { return i >= vertices; })) {
            throw std::runtime_error("A 3D mesh index is out of range");
        }
        meshes.push_back(UploadMesh(mesh));
    }
    if (!bytes.empty()) {
        throw std::runtime_error("Unexpected data after 3D meshes");
    }
    return meshes;
}

void RoomRenderer::Resources::Draw(const RoomObject& object)
{
    const ModelConstants constants{object.world, object.normal, object.tint, object.surface};
    context_->UpdateSubresource(propBuffer_.Get(), 0, nullptr, &constants, 0, 0);
    bindings_.Draw(*context_.Get(), ResolveMesh(object.mesh), ResolveMaterial(object), *propBuffer_.Get());
}

void RoomRenderer::Resources::DrawLabel(std::wstring_view text, D2D1_RECT_F bounds, bool bubble)
{
    labelBrush_->SetColor(bubble ? D2D1::ColorF(0.97f, 0.88f, 0.72f, 0.97f)
                               : D2D1::ColorF(0.08f, 0.068f, 0.06f, 0.86f));
    textBrush_->SetColor(bubble ? D2D1::ColorF(0.15f, 0.10f, 0.09f) : D2D1::ColorF(0.98f, 0.93f, 0.85f));
    textTarget_->FillRoundedRectangle(D2D1::RoundedRect(bounds, 5, 5), labelBrush_.Get());
    bounds.left += 6;
    bounds.right -= 6;
    textTarget_->DrawText(text.data(), static_cast<UINT32>(text.size()), textFormat_.Get(), bounds,
                          textBrush_.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
}

void RoomRenderer::Resources::DrawDefeatBadge(std::size_t index, CXMMATRIX viewProjection, float opacity)
{
    const auto face = RoomSeatPoint(index, seatCount_, 1.30f, 0.10f);
    const auto world = XMVector3TransformCoord(XMLoadFloat3(&face), XMLoadFloat4x4(&heads_[index].matrix));
    XMFLOAT4 clip;
    XMStoreFloat4(&clip, XMVector4Transform(XMVectorSetW(world, 1), viewProjection));
    if (clip.w <= 0.08f || clip.z < 0 || clip.z > clip.w) {
        return;
    }
    const float screenWidth = static_cast<float>(width_);
    const float screenHeight = static_cast<float>(height_);
    const float x = (0.5f + 0.5f * clip.x / clip.w) * screenWidth;
    const float y = (0.5f - 0.5f * clip.y / clip.w) * screenHeight;
    if (x < 0 || x > screenWidth || y < 0 || y > screenHeight) {
        return;
    }
    // Keep the image facing the local camera and scale it like a small world-space quad.
    const auto texture = defeatBadge_->GetSize();
    const float focalLength = screenHeight / (2 * std::tan(XMConvertToRadians(camera_.fov) / 2));
    const float height = std::clamp(0.48f * focalLength / clip.w, 28.0f, 105.0f);
    const float width = height * texture.width / texture.height;
    const float left = x + width * 1.42f < screenWidth ? x + width * 0.42f : x - width * 1.42f;
    const float top = std::clamp(y - height * 0.56f, 0.0f, std::max(0.0f, screenHeight - height));
    const auto rect = D2D1::RectF(left, top, left + width, top + height);
    textTarget_->DrawBitmap(defeatBadge_.Get(), rect, opacity, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
}

void RoomRenderer::Resources::DrawPlayerLinks(const LobbyView& lobby)
{
    const auto& room = *lobby.Room();
    const auto count = std::count_if(room.seats.begin(), room.seats.end(), [&](const auto& seat) {
        return seat.id != 0 && seat.id != room.self;
    });
    if (count == 0) {
        return;
    }
    const float step = std::min(168.0f, (static_cast<float>(width_) - 24) / static_cast<float>(count));
    float x = (static_cast<float>(width_) - step * static_cast<float>(count)) * 0.5f;
    for (std::size_t index = 0; index < room.seats.size(); ++index) {
        const auto& seat = room.seats[index];
        if (seat.id == 0 || seat.id == room.self) {
            continue;
        }
        const auto area = D2D1::RectF(x + 4, 14, x + step - 4, 44);
        DrawLabel(lobby.LookLabel(index), area, false);
        playerLinks_.push_back({index, area});
        x += step;
    }
}

void RoomRenderer::Resources::DrawKeyHint(const RoomKeyHint& hint)
{
    const float center = static_cast<float>(width_) - 65;
    const float bottom = static_cast<float>(height_) - 22;
    const auto key = D2D1::RoundedRect(D2D1::RectF(center - 43, bottom - 29, center + 43, bottom), 6, 6);
    const auto icon = D2D1::RectF(center - 27, bottom - 69, center + 27, bottom - 30);
    labelBrush_->SetColor(D2D1::ColorF(0.09f, 0.075f, 0.064f, 0.92f));
    textTarget_->FillRoundedRectangle(key, labelBrush_.Get());
    textBrush_->SetColor(hint.enabled ? D2D1::ColorF(1.0f, 0.83f, 0.47f)
                                     : D2D1::ColorF(0.70f, 0.67f, 0.62f));
    textTarget_->DrawRoundedRectangle(key, textBrush_.Get(), 1.4f);
    textTarget_->DrawText(hint.key.data(), static_cast<UINT32>(hint.key.size()), textFormat_.Get(), key.rect,
                          textBrush_.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
    const auto options = hint.enabled ? D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT : D2D1_DRAW_TEXT_OPTIONS_NONE;
    textTarget_->DrawText(hint.icon.data(), static_cast<UINT32>(hint.icon.size()), iconFormat_.Get(), icon,
                          textBrush_.Get(), options);
}

static std::pair<float, float> ReactionAnimation(const LobbyView::Reaction& reaction)
{
    const float t = std::chrono::duration<float>(LobbyView::Clock::now() - reaction.started).count();
    const float alpha = std::clamp((2.f - t) * 4, 0.f, 1.f);
    const float spring = 1 - std::exp(-10.f * t) * std::cos(22.f * t);
    return {spring * alpha, alpha};
}

void RoomRenderer::Resources::DrawEmoji(int id, float x, float y, float half, float opacity)
{
    if (half <= 0) return;
    textTarget_->DrawBitmap(emojiImages_[id - 1].Get(), D2D1::RectF(x - half, y - half, x + half, y + half), opacity);
}

void RoomRenderer::Resources::DrawEmojis(const LobbyView& lobby)
{
    const auto* room = lobby.Room();
    if (!room || !room->playing) return;
    const float h = static_cast<float>(height_);
    auto& canvas = *textTarget_.Get();
    auto* brush = labelBrush_.Get();
    const auto circle = [&](float x, float y, float r, UINT32 color, float opacity) {
        brush->SetColor(D2D1::ColorF(color, opacity));
        canvas.FillEllipse(D2D1::Ellipse({x, y}, r, r), brush);
    };
    const auto text = [&](const std::wstring& value, float x, float y, UINT32 color, float opacity) {
        textBrush_->SetColor(D2D1::ColorF(color, opacity));
        canvas.DrawText(value.data(), static_cast<UINT32>(value.size()), textFormat_.Get(),
                        D2D1::RectF(x - 34, y - 12, x + 34, y + 12), textBrush_.Get());
    };

    const float step = std::min(78.f, (h - 76.f) / lobby::MaxRoomSeats);
    float y = 54 + step / 2;
    for (const auto& reaction : lobby.Reactions()) {
        const auto seat = std::find_if(room->seats.begin(), room->seats.end(),
                                       [&](const auto& s) { return s.id == reaction.player; }) - room->seats.begin();
        const auto [scale, alpha] = ReactionAnimation(reaction);
        const float r = step * .38f * scale;
        if (r <= .1f) continue;
        const float x = 14 + step * .40f;
        brush->SetColor(D2D1::ColorF(0x171922, .82f * alpha));
        canvas.FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x - r, y - r, x + 3.1f*r, y + r), r, r), brush);
        // Match the block head, hair and jacket in AddChair. Seats can share a skin.
        const auto block = [&](float left, float top, float right, float bottom, UINT32 color) {
            brush->SetColor(D2D1::ColorF(color, alpha));
            canvas.FillRectangle(D2D1::RectF(x + r*left, y + r*top, x + r*right, y + r*bottom), brush);
        };
        circle(x, y, .83f*r, seat == 0 ? 0x278779 : 0x95416A, alpha);
        block(-.52f, -.47f, .52f, .49f, seat == 0 ? 0xF0B08C : 0xC88763);
        block(-.56f, -.61f, .56f, -.31f, 0x28232D);
        if (seat == 1) block(.05f, -.79f, .43f, -.48f, 0x28232D);
        for (float eye : {-.22f, .22f}) block(eye - .06f, -.10f, eye + .06f, .07f, 0x28232D);
        circle(x + .56f*r, y + .53f*r, .38f*r, 0x10141A, alpha);
        text(std::to_wstring(seat + 1), x + .56f*r, y + .53f*r, 0xFFF3D3, alpha);
        DrawEmoji(reaction.id, x + 2*r, y, r, alpha);
        y += step;
    }

    const auto& wheel = lobby.wheel;
    if (!wheel.active) return;
    const float cx = static_cast<float>(wheel.origin.x), cy = static_cast<float>(wheel.origin.y);
    const float t = std::chrono::duration<float>(EmojiWheel::Clock::now() - wheel.opened).count();
    const float progress = std::clamp(t / .19f, 0.f, 1.f);
    const float u = progress - 1;
    const float radius = wheel.radius * (1 + 2.4f*u*u*u + 1.4f*u*u);
    if (radius < 1) return;
    if (wheel.step > .5f) {
        circle(cx, cy, radius * 1.37f, 0x10141E, .80f * progress);
        brush->SetColor(D2D1::ColorF(0xF5DCAC, .45f * progress));
        canvas.DrawEllipse(D2D1::Ellipse({cx, cy}, radius * 1.37f, radius * 1.37f), brush, 1.5f);
    }
    const int count = static_cast<int>(wheel.slots.size());
    for (int i = 0; i < count; ++i) {
        const float angle = wheel.Angle(i);
        const float x = cx + radius * std::sin(angle), py = cy - radius * std::cos(angle);
        const bool hot = i == wheel.selected;
        const float r = radius * std::min(.30f, wheel.step * .45f) * (hot ? 1.14f : 1.f);
        if (hot) {
            brush->SetColor(D2D1::ColorF(0xFFD17A, progress));
            canvas.DrawLine({cx, cy}, {x, py}, brush, 3);
        }
        circle(x, py, r, hot ? 0xFFCC71 : 0x535768, progress);
        circle(x, py, r * .94f, hot ? 0x664528 : 0x272B38, progress);
        if (wheel.slots[i]) DrawEmoji(wheel.slots[i], x, py, r * .89f, progress);
    }
    circle(cx, cy, radius * .30f, 0x292D37, progress);
    circle(cx, cy, radius * .045f, 0xFFE1A2, progress);
}

void RoomRenderer::Resources::DrawSettings(const SettingsPanel& settings)
{
    if (!settings.open) return;
    context_->OMSetRenderTargets(0, nullptr, nullptr);
    textTarget_->BeginDraw();
    settings.Draw(*textTarget_.Get(), labelBrush_.Get(), textFormat_.Get(), settingsTitle_.Get(),
        [this](int id, float x, float y, float half, float opacity) { DrawEmoji(id, x, y, half, opacity); });
    const auto result = textTarget_->EndDraw();
    if (result == D2DERR_RECREATE_TARGET) CreateTextTarget();
    else Check(result, "Draw settings panel");
}

void RoomRenderer::Resources::DrawOverlay(const LobbyView& lobby, CXMMATRIX viewProjection, int hiddenSeat,
                                          bool showPlayerLinks, std::span<const RoomWorldLabel> labels,
                                          std::optional<RoomKeyHint> keyHint)
{
    playerLinks_.clear();
    const auto* room = lobby.Room();
    if (!room) {
        return;
    }
    context_->OMSetRenderTargets(0, nullptr, nullptr);
    textTarget_->BeginDraw();
    for (std::size_t index = 0; index < room->seats.size(); ++index) {
        const auto& seat = room->seats[index];
        if (seat.id == 0 || static_cast<int>(index) == hiddenSeat) {
            continue;
        }
        if (const float opacity = lobby.DefeatOpacity(seat.id); opacity > 0) {
            DrawDefeatBadge(index, viewProjection, opacity);
        }
        const auto namePosition = RoomSeatPoint(index, seatCount_, 1.57f);
        XMFLOAT4 clip;
        XMStoreFloat4(&clip, XMVector4Transform(XMVectorSetW(XMLoadFloat3(&namePosition), 1), viewProjection));
        if (clip.w <= 0.05f || clip.z < 0 || clip.z > clip.w) {
            continue;
        }
        const float x = (0.5f + 0.5f * clip.x / clip.w) * static_cast<float>(width_);
        const float y = (0.5f - 0.5f * clip.y / clip.w) * static_cast<float>(height_);
        if (x < 0 || x > static_cast<float>(width_) || y < 0 || y > static_cast<float>(height_)) {
            continue;
        }
        DrawLabel(lobby.SeatLabel(index), D2D1::RectF(x - 85, y - 23, x + 85, y), false);
        float top = y - 27;
        for (auto bubble = lobby.Bubbles().rbegin(); bubble != lobby.Bubbles().rend(); ++bubble) {
            if (bubble->player == seat.id) {
                DrawLabel(bubble->text, D2D1::RectF(x - 105, top - 25, x + 105, top), true);
                top -= 29;
            }
        }
        for (const auto& reaction : lobby.Reactions()) {
            if (reaction.player != seat.id) continue;
            const auto [scale, opacity] = ReactionAnimation(reaction);
            const float half = std::clamp(100.f / clip.w, 24.f, 48.f);
            DrawEmoji(reaction.id, x, std::max(half, top - half), half * scale, opacity);
        }
    }
    for (const auto& label : labels) {
        XMFLOAT4 clip;
        XMStoreFloat4(&clip, XMVector4Transform(XMVectorSetW(XMLoadFloat3(&label.anchor), 1), viewProjection));
        if (clip.w <= 0.05f || clip.z < 0 || clip.z > clip.w ||
            std::abs(clip.x) > clip.w || std::abs(clip.y) > clip.w) continue;
        const float halfWidth = std::min(label.width, static_cast<float>(width_)) * 0.5f;
        const float x = std::clamp((0.5f + 0.5f * clip.x / clip.w) * static_cast<float>(width_),
                                   halfWidth, static_cast<float>(width_) - halfWidth);
        const float y = (0.5f - 0.5f * clip.y / clip.w) * static_cast<float>(height_);
        DrawLabel(label.text, D2D1::RectF(x - halfWidth, y - 11, x + halfWidth, y + 11), label.highlighted);
    }
    if (showPlayerLinks) {
        DrawPlayerLinks(lobby);
    }
    if (keyHint) DrawKeyHint(*keyHint);
    DrawEmojis(lobby);
    const HRESULT result = textTarget_->EndDraw();
    if (result == D2DERR_RECREATE_TARGET) {
        CreateTextTarget();
    } else {
        Check(result, "Draw player labels");
    }
}

void RoomRenderer::Resources::UpdateHead(std::size_t index, RoomHeadPose pose, std::size_t capacity, bool layoutChanged)
{
    auto& head = heads_[index];
    if (!layoutChanged && head.pose.pitch == pose.pitch && head.pose.yaw == pose.yaw) {
        return;
    }
    head.pose = pose;
    ++head.revision;
    if (pose.pitch == 0 && pose.yaw == 0) {
        XMStoreFloat4x4(&head.matrix, XMMatrixIdentity());
        return;
    }
    const auto pivot = RoomSeatPoint(index, capacity, 1.13f, 0.025f);
    const float facing = RoomSeatFacing(index, capacity);
    const auto transform = XMMatrixTranslation(-pivot.x, -pivot.y, -pivot.z) * XMMatrixRotationY(-facing) *
                           XMMatrixRotationRollPitchYaw(pose.pitch, pose.yaw, 0) *
                           XMMatrixRotationY(facing) * XMMatrixTranslation(pivot.x, pivot.y, pivot.z);
    XMStoreFloat4x4(&head.matrix, transform);
}

void RoomRenderer::Resources::BeginFrame(const LobbyView& lobby, const RoomCamera& camera,
                                         std::span<const RoomHeadPose> headPoses)
{
    const auto* room = lobby.Room();
    const std::size_t capacity = room ? room->capacity : lobby::DuelSeats;
    const bool changed = capacity != seatCount_;
    seatCount_ = capacity;
    pickSeats_.fill(false);
    for (std::size_t index = 0; index < capacity; ++index) {
        const bool occupied = room && room->seats[index].id != 0;
        pickSeats_[index] = occupied && room->seats[index].id != room->self;
        const auto pose = occupied && index < headPoses.size() ? headPoses[index] : RoomHeadPose{};
        UpdateHead(index, pose, capacity, changed);
    }

    if (!hasFrame_ || camera.fov != camera_.fov || camera.minimumHorizontalFov != camera_.minimumHorizontalFov ||
        !SamePosition(camera.eye, camera_.eye) ||
        !SamePosition(camera.target, camera_.target)) {
        camera_ = camera;
        const auto eye = XMVectorSet(camera.eye.x, camera.eye.y, camera.eye.z, 1);
        const auto view = XMMatrixLookAtLH(eye, XMLoadFloat3(&camera.target), XMVectorSet(0, 1, 0, 0));
        const float aspect = static_cast<float>(width_) / static_cast<float>(height_);
        const auto horizontal = XMConvertToRadians(camera.minimumHorizontalFov);
        const auto vertical = std::max(XMConvertToRadians(camera.fov), 2.0f * std::atan(std::tan(horizontal * 0.5f) / aspect));
        const auto projection = XMMatrixPerspectiveFovLH(vertical, aspect, 0.10f, 30.0f);
        FrameConstants frame{};
        XMStoreFloat4x4(&frame.viewProjection, view * projection);
        inverseViewProjection_.reset();
        viewProjection_ = frame.viewProjection;
        XMStoreFloat4(&frame.eye, eye);
        frame.lampPosition = room_shadows::Lamp;
        frame.lampColor = {29, 18, 9.6f, 1};
        frame.shadowOrigin = room_shadows::Origin;
        constexpr auto extent = room_shadows::Extent;
        frame.shadowInverseExtent = {1 / extent.x, 1 / extent.y, 1 / extent.z, 0};
        context_->UpdateSubresource(frameBuffer_.Get(), 0, nullptr, &frame, 0, 0);
    }
    context_->VSSetConstantBuffers(0, 1, frameBuffer_.GetAddressOf());
    context_->PSSetConstantBuffers(0, 1, frameBuffer_.GetAddressOf());

    constexpr float clear[]{0.025f, 0.021f, 0.018f, 1};
    context_->OMSetRenderTargets(1, target_.GetAddressOf(), depth_.Get());
    context_->ClearRenderTargetView(target_.Get(), clear);
    context_->ClearDepthStencilView(depth_.Get(), D3D11_CLEAR_DEPTH, 1, 0);
    SetViewport(width_, height_);
    const auto& baked = bakedShadows_[capacity - room_shadows::MinSeats];
    context_->PSSetShaderResources(2, 1, baked.GetAddressOf());
    ID3D11SamplerState* samplers[]{sampler_.Get(), visibilitySampler_.Get()};
    context_->PSSetSamplers(0, ARRAYSIZE(samplers), samplers);
    bindings_ = {};
    boundPass_.reset();
}

bool RoomRenderer::Resources::EndFrame(const LobbyView& lobby, int hiddenSeat, bool showPlayerLinks,
                                       std::span<const RoomWorldLabel> labels, std::optional<RoomKeyHint> keyHint)
{
    DrawOverlay(lobby, XMLoadFloat4x4(&viewProjection_), hiddenSeat, showPlayerLinks, labels, keyHint);
    DrawSettings(lobby.settings);
    const auto result = swapChain_->Present(1, 0);
    Check(result, "Present room frame");
    hasFrame_ = true;
    return result != DXGI_STATUS_OCCLUDED;
}

bool RoomRenderer::Resources::DrawCanvas(const LobbyView& lobby, const RoomCanvas& draw)
{
    hasFrame_ = false;
    context_->OMSetRenderTargets(0, nullptr, nullptr);
    textTarget_->BeginDraw();
    draw(*textTarget_.Get(), *writeFactory_.Get());
    DrawEmojis(lobby);
    const HRESULT composite = textTarget_->EndDraw();
    if (composite == D2DERR_RECREATE_TARGET) {
        CreateTextTarget();
        return false;
    }
    Check(composite, "Draw room canvas");
    DrawSettings(lobby.settings);
    const auto result = swapChain_->Present(1, 0);
    Check(result, "Present room canvas");
    return result != DXGI_STATUS_OCCLUDED;
}

std::optional<ViewportRay> RoomRenderer::Resources::Ray(POINT point) const
{
    if (!hasFrame_ || point.x < 0 || point.y < 0 || point.x >= static_cast<LONG>(width_) ||
        point.y >= static_cast<LONG>(height_)) {
        return std::nullopt;
    }
    const float x = 2 * static_cast<float>(point.x) / static_cast<float>(width_) - 1;
    const float y = 1 - 2 * static_cast<float>(point.y) / static_cast<float>(height_);
    if (!inverseViewProjection_) {
        XMFLOAT4X4 inverse;
        XMStoreFloat4x4(&inverse, XMMatrixInverse(nullptr, XMLoadFloat4x4(&viewProjection_)));
        inverseViewProjection_ = inverse;
    }
    const auto inverse = XMLoadFloat4x4(&*inverseViewProjection_);
    const auto nearPoint = XMVector3TransformCoord(XMVectorSet(x, y, 0, 1), inverse);
    const auto farPoint = XMVector3TransformCoord(XMVectorSet(x, y, 1, 1), inverse);
    ViewportRay ray;
    XMStoreFloat3(&ray.start, nearPoint);
    XMStoreFloat3(&ray.end, farPoint);
    return ray;
}

std::optional<XMFLOAT3> RoomRenderer::Resources::PointOnPlane(POINT point, float height) const
{
    const auto ray = Ray(point);
    if (!ray) {
        return std::nullopt;
    }
    const auto nearPoint = XMLoadFloat3(&ray->start);
    const auto line = XMLoadFloat3(&ray->end) - nearPoint;
    const float vertical = XMVectorGetY(line);
    if (std::abs(vertical) < 0.00001f) {
        return std::nullopt;
    }
    const float distance = (height - XMVectorGetY(nearPoint)) / vertical;
    if (distance < 0 || distance > 1) {
        return std::nullopt;
    }
    XMFLOAT3 intersection;
    XMStoreFloat3(&intersection, nearPoint + line * distance);
    return intersection;
}

std::optional<std::size_t> RoomRenderer::Resources::PlayerAt(POINT point) const
{
    if (!hasFrame_) return std::nullopt;
    const auto x = static_cast<float>(point.x);
    const auto y = static_cast<float>(point.y);
    for (const auto& link : playerLinks_) {
        if (x >= link.area.left && x < link.area.right && y >= link.area.top && y < link.area.bottom) {
            return link.seat;
        }
    }
    const auto ray = Ray(point);
    if (!ray) return std::nullopt;
    const XMVECTOR start = XMLoadFloat3(&ray->start);
    const XMVECTOR direction = XMVector3Normalize(XMLoadFloat3(&ray->end) - start);
    float closest = D3D11_FLOAT32_MAX;
    std::optional<std::size_t> picked;
    for (std::size_t index = 0; index < pickSeats_.size(); ++index) {
        if (!pickSeats_[index]) {
            continue;
        }
        for (float height : {0.86f, 1.23f}) {
            const float radius = height < 1 ? 0.31f : 0.28f;
            const auto pointOnPlayer = RoomSeatPoint(index, seatCount_, height, 0.06f);
            const auto offset = XMLoadFloat3(&pointOnPlayer) - start;
            const float projected = XMVectorGetX(XMVector3Dot(offset, direction));
            const float distance2 = XMVectorGetX(XMVector3LengthSq(offset)) - projected * projected;
            if (projected >= 0 && distance2 < radius * radius) {
                const float hit = std::max(0.0f, projected - std::sqrt(radius * radius - distance2));
                if (hit < closest) {
                    closest = hit;
                    picked = index;
                }
            }
        }
    }
    return picked;
}

RoomRenderer::RoomRenderer(HWND viewport) : resources_(std::make_unique<Resources>(viewport)) {}
RoomRenderer::~RoomRenderer() = default;
void RoomRenderer::Resize(UINT width, UINT height) { resources_->Resize(width, height); }

RoomWorld RoomRenderer::World(std::size_t capacity, std::optional<lobby::Game> game, bool preview) const
{
    return resources_->World(capacity, game, preview);
}

void RoomRenderer::BeginFrame(const LobbyView& lobby, const RoomCamera& camera, std::span<const RoomHeadPose> headPoses)
{
    resources_->BeginFrame(lobby, camera, headPoses);
}

void RoomRenderer::SetPipeline(RoomPass pass) { resources_->SetPipeline(pass); }
void RoomRenderer::Draw(const Object& object) { resources_->Draw(object); }
void RoomRenderer::Draw(const RoomObject& object) { resources_->Draw(object); }

bool RoomRenderer::EndFrame(const LobbyView& lobby, int hiddenSeat, bool showPlayerLinks,
                            std::span<const RoomWorldLabel> labels, std::optional<RoomKeyHint> keyHint)
{
    return resources_->EndFrame(lobby, hiddenSeat, showPlayerLinks, labels, keyHint);
}

bool RoomRenderer::DrawCanvas(const LobbyView& lobby, const RoomCanvas& draw) { return resources_->DrawCanvas(lobby, draw); }

RoomCamera RoomRenderer::Camera() const { return resources_->Camera(); }
std::optional<XMFLOAT3> RoomRenderer::PointOnPlane(POINT point, float height) const { return resources_->PointOnPlane(point, height); }
std::optional<std::size_t> RoomRenderer::PlayerAt(POINT point) const { return resources_->PlayerAt(point); }
