#include "Material.slang"

#ifndef ALPHA_GL
struct AlphaMesh {
    float4 rowX, rowY, rowW, color, uvRect;
};
[[vk::push_constant]] ConstantBuffer<AlphaMesh> alphaMesh;
#endif

[shader("vertex")]
AlphaVertex main(
#ifdef ALPHA_GL
    [[vk::location(0)]] float3 alphaVertex : POSITION,
    [[vk::location(1)]] float4 alphaColor : COLOR,
    [[vk::location(2)]] float3 alphaProjection : TEXCOORD1,
    [[vk::location(3)]] float2 alphaTexCoord : TEXCOORD0,
    [[vk::location(4)]] float3 alphaVertexNormal : NORMAL,
    [[vk::location(5)]] float4 alphaRowX : TEXCOORD2,
    [[vk::location(6)]] float4 alphaRowY : TEXCOORD3,
    [[vk::location(7)]] float4 alphaRowW : TEXCOORD4,
    [[vk::location(8)]] float4 alphaRect : TEXCOORD5
#  ifdef ALPHA_ATTRIBUTES
    , [[vk::location(9)]] VertexAttributes extra
#  endif
#else
    [[vk::location(0)]] float3 alphaVertex : POSITION,
    [[vk::location(1)]] float3 alphaVertexNormal : NORMAL,
    [[vk::location(2)]] float2 alphaTexCoord : TEXCOORD
#  ifdef ALPHA_ATTRIBUTES
    , [[vk::location(3)]] VertexAttributes extra
#  endif
#endif
) {
    float3 p = alphaVertex;
    float3 n = alphaVertexNormal;
    float2 uv = alphaTexCoord;
#ifdef ALPHA_ATTRIBUTES
    deform(p, n, uv, extra);
#else
    deform(p, n, uv);
#endif
    AlphaVertex result;
    float4 v = float4(p, 1.0);
#ifdef ALPHA_GL
    float w = dot(alphaRowW, v);
    result.position = float4(dot(alphaRowX, v), -dot(alphaRowY, v), w - 0.1, w);
    if (alphaProjection.z < 0.0) result.position.y = -result.position.y;
    result.tint = alphaColor;
    float4 rect = alphaRect;
#else
    float w = dot(alphaMesh.rowW, v);
    result.position = float4(dot(alphaMesh.rowX, v), dot(alphaMesh.rowY, v), w - 0.05, w);
    result.tint = alphaMesh.color;
    float4 rect = alphaMesh.uvRect;
#endif
    result.uv = rect.xy + float2(uv.x, 1.0-uv.y) * rect.zw;
    result.normal = n;
    result.local = p;
    return result;
}
