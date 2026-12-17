struct Factors {
    float edges[3] : SV_TessFactor;
    float inside : SV_InsideTessFactor;
};

Factors factors(InputPatch<AlphaVertex, 3> patch) {
    Factors f;
    f.edges[0] = f.edges[1] = f.edges[2] = 3.0;
    f.inside = 3.0;
    return f;
}

[shader("hull")]
[domain("tri")]
[partitioning("integer")]
[outputtopology("triangle_cw")]
[outputcontrolpoints(3)]
[patchconstantfunc("factors")]
AlphaVertex hullMain(InputPatch<AlphaVertex, 3> patch, uint id : SV_OutputControlPointID) {
    return patch[id];
}

[shader("domain")]
[domain("tri")]
AlphaVertex domainMain(Factors factors, float3 bary : SV_DomainLocation, const OutputPatch<AlphaVertex, 3> patch) {
    AlphaVertex v = patch[0];
    v.position = patch[0].position * bary.x + patch[1].position * bary.y + patch[2].position * bary.z;
    v.uv = patch[0].uv * bary.x + patch[1].uv * bary.y + patch[2].uv * bary.z;
    return v;
}

float4 shade(float2 uv, float4 tint) { return float4(uv, 0.5, 1.0); }
