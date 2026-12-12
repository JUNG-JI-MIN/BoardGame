#pragma once

#include <d3d11.h>
#include <wrl/client.h>
#include <cstddef>
#include <span>

class Pipeline {
public:
    virtual ~Pipeline() = default;
    virtual void Bind(ID3D11DeviceContext& context) const = 0;
};

struct GraphicsPipelineState {
    Microsoft::WRL::ComPtr<ID3D11InputLayout> input;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> vertex;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> pixel;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> rasterizer;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> depth;
    Microsoft::WRL::ComPtr<ID3D11BlendState> blend;
    D3D11_PRIMITIVE_TOPOLOGY topology = D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
};

class GraphicsPipeline : public Pipeline {
public:
    void Bind(ID3D11DeviceContext& context) const override;

protected:
    explicit GraphicsPipeline(GraphicsPipelineState state);
    const GraphicsPipelineState& State() const { return state_; }

private:
    GraphicsPipelineState state_;
};

class ComputePipeline : public Pipeline {
public:
    ComputePipeline(ID3D11Device& device, std::span<const std::byte> bytecode);
    void Bind(ID3D11DeviceContext& context) const override;
    void Dispatch(ID3D11DeviceContext& context, UINT x, UINT y, UINT z) const;

private:
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> shader_;
};
