struct Paint {
    float4 factor;
};

[[vk::push_constant]] ConstantBuffer<Paint> paint;

float4 shade(float2 uv, float4 tint) {
    return tint * paint.factor;
}
