#pragma once

#include "RoomGeometry.h"

#include <d3d11.h>
#include <wrl/client.h>
#include <optional>
#include <utility>

class Mesh final {
public:
    Mesh() = default;
    Mesh(Microsoft::WRL::ComPtr<ID3D11Buffer> vertices, Microsoft::WRL::ComPtr<ID3D11Buffer> indices, UINT count)
        : vertices_(std::move(vertices)), indices_(std::move(indices)), indexCount_(count) {}

    void Bind(ID3D11DeviceContext& context) const;
    void Draw(ID3D11DeviceContext& context) const;

private:
    Microsoft::WRL::ComPtr<ID3D11Buffer> vertices_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> indices_;
    UINT indexCount_ = 0;
};

struct Material {
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> albedo;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> normal;
    Microsoft::WRL::ComPtr<ID3D11Buffer> parameters;
    void Bind(ID3D11DeviceContext& context) const;
};

struct ModelConstants {
    DirectX::XMFLOAT4X4 world;
    DirectX::XMFLOAT4X4 normal;
    DirectX::XMFLOAT4 tint;
    DirectX::XMFLOAT4 material;
};

class RenderBindings final {
public:
    void Draw(ID3D11DeviceContext& context, const Mesh& mesh, const Material* material, ID3D11Buffer& constants);

private:
    const Mesh* mesh_ = nullptr;
    const Material* material_ = nullptr;
    const ID3D11Buffer* constants_ = nullptr;
};

class Object final {
public:
    Object(const RoomObject& object, const Mesh* mesh, const Material* material,
                 Microsoft::WRL::ComPtr<ID3D11Buffer> constants);

    int Seat() const { return seat_; }
    void Draw(ID3D11DeviceContext& context, RenderBindings& bindings, const DirectX::XMFLOAT4X4* headTransform,
              std::uint64_t poseRevision) const;

private:
    const Mesh* mesh_;
    const Material* material_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> constants_;
    std::optional<ModelConstants> headBase_;
    mutable std::uint64_t poseRevision_ = 0;
    int seat_;
};
