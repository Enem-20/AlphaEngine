StructuredBuffer<float4> pixels;
[format("rgba8")] RWTexture2D<float4> result;

[shader("compute")]
[numthreads(8, 8, 1)]
void main(uint3 tid : SV_DispatchThreadID) {
    uint w, h;
    result.GetDimensions(w, h);
    if (tid.x >= w || tid.y >= h) return;
    result[tid.xy] = pixels[tid.y * w + tid.x];
}
