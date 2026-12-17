#include "AlphaEngine.slangh"

float luma(float3 rgb) {
    return dot(rgb, float3(0.299, 0.587, 0.114));
}

float4 shade(float2 uv, float4 settings) {
    float2 pixel = fwidth(uv);
    float4 center = albedo.Sample(uv);
    float m = luma(center.rgb);
    float nw = luma(albedo.Sample(uv - pixel).rgb);
    float ne = luma(albedo.Sample(uv + pixel * float2(1.0, -1.0)).rgb);
    float sw = luma(albedo.Sample(uv + pixel * float2(-1.0, 1.0)).rgb);
    float se = luma(albedo.Sample(uv + pixel).rgb);
    float lo = min(m, min(min(nw, ne), min(sw, se)));
    float hi = max(m, max(max(nw, ne), max(sw, se)));
    if (hi - lo < max(settings.y, settings.x * hi)) return center;

    float2 along = float2(sw + se - nw - ne, nw + sw - ne - se);
    float bias = max((nw + ne + sw + se) * 0.03125, 1.0 / 128.0);
    float span = max(0.0, settings.z);
    float2 stepUV = pixel * clamp(along / (min(abs(along.x), abs(along.y)) + bias), -span, span);
    float3 inner = 0.5 * (albedo.Sample(uv - stepUV / 6.0).rgb
                      + albedo.Sample(uv + stepUV / 6.0).rgb);
    float3 wide = 0.5 * inner + 0.25 * (albedo.Sample(uv - stepUV * 0.5).rgb
                                    + albedo.Sample(uv + stepUV * 0.5).rgb);
    float filtered = luma(wide);
    float3 aa = (filtered < lo || filtered > hi) ? inner : wide;
    return float4(lerp(center.rgb, aa, clamp(settings.w, 0.0, 1.0)), center.a);
}
