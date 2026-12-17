#include "AlphaEngine.slangh"

uniform float brightness;

float4 shade(float2 uv, float4 tint) {
    return albedo.Sample(uv) * tint * float4(brightness, brightness, brightness, 1);
}
