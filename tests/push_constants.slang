struct Effect {
    float gain;
    float3 color;
};

[[vk::push_constant]] ConstantBuffer<Effect> effect;
uniform float opacity;

float4 shade(float2 uv, float4 tint) {
    return tint * float4(effect.color * effect.gain, opacity);
}
