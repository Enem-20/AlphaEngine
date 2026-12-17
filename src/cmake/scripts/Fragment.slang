#include "Material.slang"

[shader("fragment")]
float4 main([[vk::location(0)]] nointerpolation float4 alphaTint : COLOR,
            [[vk::location(1)]] float2 alphaUV : TEXCOORD0,
            [[vk::location(2)]] float3 normal : TEXCOORD1,
            [[vk::location(3)]] float3 position : TEXCOORD2,
            float4 coord : SV_Position) : SV_Target {
    alphaNormal = normal;
    alphaPosition = position;
    alphaFragCoord = coord;
    float4 color = shade(alphaUV, alphaTint);
    if (alphaSrgb) {
        float3 rgb = color.rgb;
        color.rgb = select(rgb <= 0.04045, rgb / 12.92, pow((rgb + 0.055) / 1.055, 2.4));
    }
    return color;
}
