uniform float intensity;
uniform float3x3 rotation;
uniform float weights[3];

struct VertexAttributes {
    float3 offset;
    float weight;
};

void deform(inout float3 position, inout float3 normal, inout float2 uv, VertexAttributes extra) {
    position += extra.offset * extra.weight * weights[2] + intensity;
    normal = mul(rotation, normal);
}

float4 shade(float2 uv, float4 tint) {
    return albedo.Sample(uv) * tint;
}

[shader("geometry")]
[maxvertexcount(3)]
void geometryMain(triangle AlphaVertex input[3], inout TriangleStream<AlphaVertex> output) {
    for (uint i = 0; i < 3; ++i) output.Append(input[i]);
    output.RestartStrip();
}
