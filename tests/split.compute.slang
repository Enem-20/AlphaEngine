Sampler2D albedo;
[format("rgba8")] RWTexture2D<float4> colors;
[format("rgba8")] RWTexture2D<float4> luminance;
[[vk::push_constant]] float4 params;

[shader("compute")]
[numthreads(8, 8, 1)]
void main(uint3 tid : SV_DispatchThreadID) {
    uint w, h;
    colors.GetDimensions(w, h);
    if (tid.x >= w || tid.y >= h) return;
    float4 value = albedo.SampleLevel((float2(tid.xy) + 0.5) / float2(w, h), 0);
    colors[tid.xy] = value * params;
    float luma = dot(value.rgb, float3(0.2126, 0.7152, 0.0722));
    luminance[tid.xy] = float4(luma, luma, luma, 1);
}
