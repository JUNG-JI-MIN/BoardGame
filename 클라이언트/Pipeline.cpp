#include "Pipeline.h"

#include <stdexcept>
#include <utility>

GraphicsPipeline::GraphicsPipeline(GraphicsPipelineState state) : state_(std::move(state)) {}

void GraphicsPipeline::Bind(ID3D11DeviceContext& context) const
{
    context.IASetInputLayout(state_.input.Get());
    context.IASetPrimitiveTopology(state_.topology);
    context.VSSetShader(state_.vertex.Get(), nullptr, 0);
    context.PSSetShader(state_.pixel.Get(), nullptr, 0);
    context.RSSetState(state_.rasterizer.Get());
    context.OMSetDepthStencilState(state_.depth.Get(), 0);
    context.OMSetBlendState(state_.blend.Get(), nullptr, 0xffffffff);
}

ComputePipeline::ComputePipeline(ID3D11Device& device, std::span<const std::byte> bytecode)
{
    if (FAILED(device.CreateComputeShader(bytecode.data(), bytecode.size(), nullptr, shader_.GetAddressOf()))) {
        throw std::runtime_error("Create compute shader");
    }
}

void ComputePipeline::Bind(ID3D11DeviceContext& context) const
{
    context.CSSetShader(shader_.Get(), nullptr, 0);
}

void ComputePipeline::Dispatch(ID3D11DeviceContext& context, UINT x, UINT y, UINT z) const
{
    Bind(context);
    context.Dispatch(x, y, z);
}
