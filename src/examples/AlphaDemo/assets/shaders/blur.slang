#include "AlphaEngine.slangh"

float4 shade(float2 uv, float4 params) {
    float2 stepUV = params.xy * fwidth(uv);
    float3 sum = albedo.Sample(uv).rgb * 0.227027;
    sum += (albedo.Sample(uv - 1.384615 * stepUV).rgb +
            albedo.Sample(uv + 1.384615 * stepUV).rgb) * 0.316216;
    sum += (albedo.Sample(uv - 3.230769 * stepUV).rgb +
            albedo.Sample(uv + 3.230769 * stepUV).rgb) * 0.0702705;
    return float4(sum, 1.0);
}
