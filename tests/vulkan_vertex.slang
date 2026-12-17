uniform float shift;
void deform(inout float3 position, inout float3 normal, inout float2 uv) {
    position.x += albedo.SampleLevel(uv, 0).r * shift;
}

float4 shade(float2 uv, float4 tint) {
    return albedo.Sample(uv) * tint;
}
