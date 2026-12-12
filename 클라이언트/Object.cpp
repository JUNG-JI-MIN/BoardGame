#include "Object.h"

void Mesh::Bind(ID3D11DeviceContext& context) const
{
    constexpr UINT stride = sizeof(RoomVertex);
    constexpr UINT offset = 0;
    context.IASetVertexBuffers(0, 1, vertices_.GetAddressOf(), &stride, &offset);
    context.IASetIndexBuffer(indices_.Get(), DXGI_FORMAT_R32_UINT, 0);
}

void Mesh::Draw(ID3D11DeviceContext& context) const
{
    context.DrawIndexed(indexCount_, 0, 0);
}

void Material::Bind(ID3D11DeviceContext& context) const
{
    ID3D11ShaderResourceView* textures[]{albedo.Get(), normal.Get()};
    context.PSSetConstantBuffers(2, 1, parameters.GetAddressOf());
    context.PSSetShaderResources(0, ARRAYSIZE(textures), textures);
}

void RenderBindings::Draw(ID3D11DeviceContext& context, const Mesh& mesh, const Material* material,
                          ID3D11Buffer& constants)
{
    if (mesh_ != &mesh) {
        mesh.Bind(context);
        mesh_ = &mesh;
    }
    if (material && material_ != material) {
        material->Bind(context);
        material_ = material;
    }
    if (constants_ != &constants) {
        ID3D11Buffer* buffer = &constants;
        context.VSSetConstantBuffers(1, 1, &buffer);
        context.PSSetConstantBuffers(1, 1, &buffer);
        constants_ = &constants;
    }
    mesh.Draw(context);
}

Object::Object(const RoomObject& object, const Mesh* mesh, const Material* material,
                           Microsoft::WRL::ComPtr<ID3D11Buffer> constants)
    : mesh_(mesh), material_(material), constants_(std::move(constants)),
      seat_(object.seat)
{
    if (object.head) headBase_ = ModelConstants{object.world, object.normal, object.tint, object.surface};
}

void Object::Draw(ID3D11DeviceContext& context, RenderBindings& bindings,
                        const DirectX::XMFLOAT4X4* headTransform, std::uint64_t poseRevision) const
{
    if (headBase_ && headTransform && poseRevision_ != poseRevision) {
        using namespace DirectX;
        auto data = *headBase_;
        const auto world = XMLoadFloat4x4(&data.world) * XMLoadFloat4x4(headTransform);
        XMStoreFloat4x4(&data.world, world);
        XMStoreFloat4x4(&data.normal, XMMatrixTranspose(XMMatrixInverse(nullptr, world)));
        context.UpdateSubresource(constants_.Get(), 0, nullptr, &data, 0, 0);
        poseRevision_ = poseRevision;
    }
    bindings.Draw(context, *mesh_, material_, *constants_.Get());
}
