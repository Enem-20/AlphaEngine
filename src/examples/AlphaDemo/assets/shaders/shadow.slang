#include "AlphaEngine.slangh"

float4 shade(float2 uv, float4 tint) {
    float z = saturate(0.05 / alphaFragCoord.w);
    return float4(z, z, z, 1.0);
}
