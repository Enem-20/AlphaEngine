#include "AlphaEngine.slangh"
uniform float4 skinRows[6];
struct VertexAttributes {
    float4 alphaSkinJoints;
    float4 weights;
};
void deform(inout float3 p, inout float3 n, inout float2 uv, VertexAttributes skin) {
    float4 x = 0, y = 0, z = 0;
    [unroll] for (int i=0; i<4; ++i) {
        int row = 3 * int(skin.alphaSkinJoints[i]);
        x += skin.weights[i] * skinRows[row];
        y += skin.weights[i] * skinRows[row+1];
        z += skin.weights[i] * skinRows[row+2];
    }
    float4 v = float4(p,1);
    p = float3(dot(x,v),dot(y,v),dot(z,v));
    n = float3(dot(x.xyz,n),dot(y.xyz,n),dot(z.xyz,n));
    n *= rsqrt(max(dot(n,n),1e-12));
}
float4 shade(float2 uv, float4 tint) {
    return tint * albedo.Sample(uv);
}
