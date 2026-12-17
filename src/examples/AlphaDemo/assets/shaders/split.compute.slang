Sampler2D albedo;
[format("rgba8")] RWTexture2D<float4> colors;
[format("rgba8")] RWTexture2D<float4> highlights;
[[vk::push_constant]] float4 params;

[shader("compute")]
[numthreads(8, 8, 1)]
void main(uint3 tid : SV_DispatchThreadID) {
    uint w, h;
    colors.GetDimensions(w, h);
    if (tid.x >= w || tid.y >= h) return;
    float2 pixel = 1.0 / float2(w, h);
    float2 uv = (float2(tid.xy) + 0.5) * pixel;
    colors[tid.xy] = albedo.SampleLevel(uv, 0);

    float2 d = 0.25 * pixel;
    float3 rgb = (albedo.SampleLevel(uv - d, 0).rgb + albedo.SampleLevel(uv + d, 0).rgb +
        albedo.SampleLevel(uv + float2(d.x, -d.y), 0).rgb +
        albedo.SampleLevel(uv + float2(-d.x, d.y), 0).rgb) * 0.25;
    float peak = max(rgb.r, max(rgb.g, rgb.b));
    highlights[tid.xy] = float4(rgb * smoothstep(params.x, params.y, peak), 1);
}
