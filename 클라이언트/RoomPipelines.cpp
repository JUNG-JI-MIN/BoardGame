#include "RoomPipelines.h"
#include "RoomGeometry.h"
#include "RoomResources.h"

#include <d3dcompiler.h>
#include <stdexcept>
#include <string>
#include <utility>

using Microsoft::WRL::ComPtr;

namespace {
void Check(HRESULT result, const char* operation)
{
    if (FAILED(result)) throw std::runtime_error(operation);
}

ComPtr<ID3DBlob> Compile(const char* entry, const char* profile)
{
    const auto module = GetModuleHandleW(nullptr);
    const auto source = FindResourceW(module, MAKEINTRESOURCEW(IDR_ROOM_SHADER), RT_RCDATA);
    const auto resource = source ? LoadResource(module, source) : nullptr;
    const auto* bytes = resource ? LockResource(resource) : nullptr;
    if (!bytes) throw std::runtime_error("Room.hlsl is missing from the executable");
    ComPtr<ID3DBlob> shader;
    ComPtr<ID3DBlob> diagnostics;
    const auto result = D3DCompile(bytes, SizeofResource(module, source), "Room.hlsl", nullptr, nullptr, entry, profile,
        D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, shader.GetAddressOf(), diagnostics.GetAddressOf());
    if (FAILED(result) && diagnostics) {
        throw std::runtime_error(std::string(entry) + ": " +
                                 static_cast<const char*>(diagnostics->GetBufferPointer()));
    }
    Check(result, entry);
    return shader;
}

GraphicsPipelineState WithPixel(ID3D11Device& device, GraphicsPipelineState state, const char* entry)
{
    const auto code = Compile(entry, "ps_5_0");
    Check(device.CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr,
                                   state.pixel.ReleaseAndGetAddressOf()), entry);
    return state;
}

GraphicsPipelineState RoomGeometryState(ID3D11Device& device)
{
    const auto code = Compile("MainVS", "vs_5_0");
    GraphicsPipelineState state;
    Check(device.CreateVertexShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, state.vertex.GetAddressOf()),
          "Create room vertex shader");
    const D3D11_INPUT_ELEMENT_DESC elements[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(RoomVertex, position), D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(RoomVertex, normal), D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, offsetof(RoomVertex, uv), D3D11_INPUT_PER_VERTEX_DATA, 0}
    };
    Check(device.CreateInputLayout(elements, ARRAYSIZE(elements), code->GetBufferPointer(), code->GetBufferSize(),
                                   state.input.GetAddressOf()), "Create room input layout");
    return state;
}

GraphicsPipelineState OutlineState(ID3D11Device& device, GraphicsPipelineState state)
{
    const auto code = Compile("OutlineVS", "vs_5_0");
    Check(device.CreateVertexShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr,
                                    state.vertex.ReleaseAndGetAddressOf()), "Create outline vertex shader");
    D3D11_RASTERIZER_DESC raster{};
    raster.FillMode = D3D11_FILL_SOLID;
    raster.CullMode = D3D11_CULL_FRONT;
    raster.DepthClipEnable = TRUE;
    Check(device.CreateRasterizerState(&raster, state.rasterizer.GetAddressOf()), "Create outline rasterizer");
    return WithPixel(device, std::move(state), "OutlinePS");
}

struct TransparencyState {
    ComPtr<ID3D11BlendState> blend;
    ComPtr<ID3D11DepthStencilState> depth;
};

TransparencyState Transparency(ID3D11Device& device)
{
    TransparencyState state;
    D3D11_BLEND_DESC blend{};
    auto& target = blend.RenderTarget[0];
    target.BlendEnable = TRUE;
    target.SrcBlend = D3D11_BLEND_SRC_ALPHA;
    target.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    target.BlendOp = D3D11_BLEND_OP_ADD;
    target.SrcBlendAlpha = D3D11_BLEND_ONE;
    target.DestBlendAlpha = D3D11_BLEND_ZERO;
    target.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    target.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    Check(device.CreateBlendState(&blend, state.blend.GetAddressOf()), "Create transparent blend state");
    D3D11_DEPTH_STENCIL_DESC depth{};
    depth.DepthEnable = TRUE;
    depth.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    depth.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
    Check(device.CreateDepthStencilState(&depth, state.depth.GetAddressOf()), "Create transparent depth state");
    return state;
}

GraphicsPipelineState WithTransparency(GraphicsPipelineState state, const TransparencyState& transparency)
{
    state.blend = transparency.blend;
    state.depth = transparency.depth;
    return state;
}

class TexturedPipeline final : public GraphicsPipeline {
public:
    TexturedPipeline(ID3D11Device& device, const GraphicsPipelineState& geometry)
        : GraphicsPipeline(WithPixel(device, geometry, "RoomPS")) {}
    TexturedPipeline(const TexturedPipeline& opaque, const TransparencyState& transparency)
        : GraphicsPipeline(WithTransparency(opaque.State(), transparency)) {}
};

class ToonPipeline final : public GraphicsPipeline {
public:
    ToonPipeline(ID3D11Device& device, const GraphicsPipelineState& geometry)
        : GraphicsPipeline(WithPixel(device, geometry, "ToonPS")) {}
    ToonPipeline(const ToonPipeline& opaque, const TransparencyState& transparency)
        : GraphicsPipeline(WithTransparency(opaque.State(), transparency)) {}
};

class OutlinePipeline final : public GraphicsPipeline {
public:
    OutlinePipeline(ID3D11Device& device, const GraphicsPipelineState& geometry)
        : GraphicsPipeline(OutlineState(device, geometry)) {}
};
}

RoomPipelines::RoomPipelines(ID3D11Device& device)
{
    const auto geometry = RoomGeometryState(device);
    const auto transparency = Transparency(device);
    auto room = std::make_unique<TexturedPipeline>(device, geometry);
    auto toon = std::make_unique<ToonPipeline>(device, geometry);
    passes_[static_cast<std::size_t>(RoomPass::Outline)] = std::make_unique<OutlinePipeline>(device, geometry);
    passes_[static_cast<std::size_t>(RoomPass::Transparent)] = std::make_unique<TexturedPipeline>(*room, transparency);
    passes_[static_cast<std::size_t>(RoomPass::TransparentToon)] =
        std::make_unique<ToonPipeline>(*toon, transparency);
    passes_[static_cast<std::size_t>(RoomPass::Textured)] = std::move(room);
    passes_[static_cast<std::size_t>(RoomPass::Toon)] = std::move(toon);
}
