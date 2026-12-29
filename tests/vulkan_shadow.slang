Sampler2D depthAtlas;
Sampler2D skyCube;
Sampler2D lightGrid;

float4 shade(float2 uv, float4 tint) {
    return float4(depthAtlas.Sample(uv).r, skyCube.Sample(uv).g, lightGrid.Sample(uv).b, 1.0);
}
