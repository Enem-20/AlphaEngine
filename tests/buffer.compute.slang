Sampler2D albedo;
RWStructuredBuffer<float4> pixels;

[shader("compute")]
[numthreads(8, 8, 1)]
void main(uint3 tid : SV_DispatchThreadID) {
    uint w, h;
    albedo.GetDimensions(w, h);
    if (tid.x >= w || tid.y >= h) return;
    pixels[tid.y * w + tid.x] = albedo.SampleLevel((float2(tid.xy) + 0.5) / float2(w, h), 0);
}
