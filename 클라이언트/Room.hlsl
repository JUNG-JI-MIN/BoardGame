cbuffer Frame : register(b0)
{
    row_major float4x4 ViewProjection;
    float4 Eye;
    float4 LampPosition;
    float4 LampColor;
    float4 ShadowOrigin;
    float4 ShadowInverseExtent;
};

cbuffer Model : register(b1)
{
    row_major float4x4 World;
    row_major float4x4 NormalWorld;
    float4 Tint;
    // UV scale, metalness, emissive strength.
    float4 Material;
};

Texture2D<float4> AlbedoMap : register(t0);
cbuffer SurfaceParameters : register(b2)
{
    float Roughness;
    float Metalness;
    float2 Padding;
};

Texture2D<float4> NormalMap : register(t1);
Texture3D<float> BakedVisibility : register(t2);
SamplerState SurfaceSampler : register(s0);
SamplerState VisibilitySampler : register(s1);

struct Vertex
{
    float3 position : POSITION;
    float3 normal : NORMAL;
    float2 uv : TEXCOORD;
};

struct Surface
{
    float4 position : SV_Position;
    float3 world : TEXCOORD0;
    float3 normal : TEXCOORD1;
    float2 uv : TEXCOORD2;
};

Surface MainVS(Vertex input)
{
    Surface output;
    float4 world = mul(float4(input.position, 1), World);
    output.position = mul(world, ViewProjection);
    output.world = world.xyz;
    output.normal = normalize(mul(float4(input.normal, 0), NormalWorld).xyz);
    output.uv = input.uv * Material.xy;
    return output;
}

float4 OutlineVS(Vertex input) : SV_Position
{
    return mul(mul(float4(input.position * 1.07, 1), World), ViewProjection);
}

float4 OutlinePS() : SV_Target
{
    return float4(0.085, 0.057, 0.067, 1);
}

float Visibility(float3 world, float3 normal)
{
    float3 uvw = (world + normal * 0.045 - ShadowOrigin.xyz) * ShadowInverseExtent.xyz;
    return BakedVisibility.SampleLevel(VisibilitySampler, uvw, 0);
}

float3 MappedNormal(Surface input, float3 normal, float3 detail)
{
    float3 dx = ddx(input.world);
    float3 dy = ddy(input.world);
    float2 uvDX = ddx(input.uv);
    float2 uvDY = ddy(input.uv);
    float3 tangent = cross(dy, normal) * uvDX.x + cross(normal, dx) * uvDY.x;
    float3 bitangent = cross(dy, normal) * uvDX.y + cross(normal, dx) * uvDY.y;
    float invScale = rsqrt(max(1e-8, max(dot(tangent, tangent), dot(bitangent, bitangent))));
    return normalize(normal * detail.z + (tangent * detail.x + bitangent * detail.y) * invScale);
}

float3 EncodeColor(float3 hdr)
{
    float3 mapped = max(hdr, 0) / (1 + max(hdr, 0));
    return pow(saturate(mapped), 1.0 / 2.2);
}

float4 RoomPS(Surface input) : SV_Target
{
    const float pi = 3.14159265;
    float3 base = AlbedoMap.Sample(SurfaceSampler, input.uv).rgb * Tint.rgb;
    float3 surface = NormalMap.Sample(SurfaceSampler, input.uv).rgb;
    float3 geometric = normalize(input.normal);
    float3 n = MappedNormal(input, geometric, surface * 2 - 1);
    float3 toLight = LampPosition.xyz - input.world;
    float distance2 = dot(toLight, toLight);
    float3 l = normalize(toLight);
    float3 v = normalize(Eye.xyz - input.world);
    float3 h = normalize(l + v);
    float falloff = rcp(1 + distance2);
    float nDotL = saturate(dot(n, l));
    float nDotV = max(saturate(dot(n, v)), 1e-3);
    float nDotH = saturate(dot(n, h));
    float metal = max(Material.z, Metalness);
    float roughness = max(0.04, Roughness);
    float alpha2 = pow(roughness, 4);
    float denominator = nDotH * nDotH * (alpha2 - 1) + 1;
    float distribution = alpha2 / max(pi * denominator * denominator, 1e-4);
    float k = (roughness + 1) * (roughness + 1) / 8;
    float geometry = (nDotV / (nDotV * (1 - k) + k)) * (nDotL / (nDotL * (1 - k) + k));
    float3 f0 = lerp(float3(0.04, 0.04, 0.04), base, metal);
    float3 fresnel = f0 + (1 - f0) * pow(1 - saturate(dot(h, v)), 5);
    float3 specular = distribution * geometry * fresnel / max(4 * nDotV * nDotL, 1e-3);
    float3 diffuse = (1 - fresnel) * (1 - metal) * base / pi;
    float shadow = Visibility(input.world, geometric);
    float3 ambient = base * (0.17 + 0.12 * saturate(n.y)) * float3(0.78, 0.88, 1.0);
    float3 fill = base * float3(0.20, 0.22, 0.25) * saturate(dot(n, normalize(float3(-0.55, 0.45, 0.7))));
    float3 lit = ambient + fill + (diffuse + specular) * LampColor.rgb * nDotL * falloff * shadow;
    lit += Tint.rgb * Material.w;
    return float4(EncodeColor(lit), Tint.a);
}

float4 ToonPS(Surface input) : SV_Target
{
    float3 n = normalize(input.normal);
    float3 l = normalize(LampPosition.xyz - input.world);
    float3 v = normalize(Eye.xyz - input.world);
    float shade = saturate(dot(n, l)) * lerp(0.55, 1.0, Visibility(input.world, n));
    float band = shade > 0.62 ? 1.12 : (shade > 0.23 ? 0.76 : 0.46);
    float rim = smoothstep(0.62, 0.82, 1 - saturate(dot(n, v)));
    float3 color = Tint.rgb * band + float3(0.18, 0.22, 0.32) * rim * 0.29;
    return float4(pow(saturate(color), 1.0 / 2.2), 1);
}
