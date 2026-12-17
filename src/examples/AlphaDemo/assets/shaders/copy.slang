#include "AlphaEngine.slangh"

float4 shade(float2 uv, float4 params) {
    return albedo.Sample(uv);
}
