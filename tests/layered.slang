struct Lighting {
    float3 colorGain;
    float strength;
    bool shine;
};

uniform int layer;
uniform Lighting light;
uniform float2 drift;
uniform float4 maskColor;
Sampler2D foam;
Sampler2D mapA;

float4 shade(float2 uv, float4 tint) {
    float4 surface = tint * albedo.Sample(uv);
    float4 pattern = foam.Sample(uv + drift * float(layer));
    float lighting = saturate(alphaNormal.z + 0.1 * alphaPosition.x);
    if (light.shine) surface.rgb += light.colorGain * light.strength;
    return surface * maskColor * lerp(pattern, mapA.Sample(uv), lighting);
}
