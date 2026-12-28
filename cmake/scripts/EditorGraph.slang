#include "AlphaEngine.slangh"
#include "GraphLighting.slangh"

// Packed by ShaderGpuPreview. The graph is ordered once on edit, never parsed on the GPU.
uniform float4 previewCode[128];
uniform float4 previewInfo; // count, plane, has albedo, output slot
uniform float4 previewLight;
uniform float4 previewEye; // XYZ eye, W HDR
uniform float4 previewScale;
uniform float4 previewOrigin;

#ifdef GRAPH_MAPS
Sampler2D normalMap;
Sampler2D metallicMap;
Sampler2D roughnessMap;
uniform float4 previewMaps;
#endif

float4 shade(float2 uv, float4 tint) {
    float2 xy = (uv - 0.5)*float2(2.35,-2.35);
    float z2 = 1.0-dot(xy,xy);
    bool plane = previewInfo.y > 0.5;
    float3 local = float3(xy, plane ? 0.0 : sqrt(max(z2,0.0)));
    float3 position = previewOrigin.xyz + local * previewScale.xyz;
    float3 N = plane ? float3(0,0,1) : graphSafe(local/previewScale.xyz);
    float3 V = graphSafe(previewEye.xyz-position);
    float3 delta = previewLight.xyz-position;
    float4 base = albedo.Sample(uv);
    if (previewInfo.z < 0.5) {
        float v = frac(dot(floor(uv*10),float2(0.5,0.5)))+0.3;
        base = float4(v,v,v,1);
    }
    float3 litNormal = N;
#ifdef GRAPH_MAPS
    float3 mapped = graphNormal(N,position,uv,normalMap.Sample(uv).xyz);
    if (previewMaps.x > 0.5) litNormal = mapped;
    float metal = metallicMap.Sample(uv).r;
    float rough = roughnessMap.Sample(uv).r;
#endif
    if (!plane && z2 < 0.0) return float4(float3(0.82,1.0,1.28)*(0.105+0.06*(1-uv.y)),1);
    float4 values[65];
    values[0] = 0;
    float4 surface = 0;
    for (int i = 0; i < int(previewInfo.x); ++i) {
        float4 instruction = previewCode[2*i];
        float4 p = previewCode[2*i+1];
        int op = int(instruction.x);
        float4 a = values[int(instruction.y)];
        float4 b = values[int(instruction.z)];
        float4 c = a;
        if (op == 0) c = p;
        else if (op == 1) c = tint;
        else if (op == 2) c = base;
        else if (op == 3) c = float4(uv,0,1);
        else if (op == 4) c = float4(N*0.5+0.5,1);
        else if (op == 5) c = lerp(a,b,frac(dot(floor(uv*p.x),float2(0.5,0.5)))*2.0);
        else if (op == 6) c = a+b;
        else if (op == 7) c = a*b;
        else if (op == 8) c = lerp(a,b,p.x);
        else if (op == 9) c.rgb = 1.0-a.rgb;
        else if (op == 10) c = saturate(a);
        else if (op == 11) c.rgb += p.y*pow(1.0-saturate(dot(N,V)),p.x);
        else if (op == 12) {
#ifdef GRAPH_MAPS
            if (previewMaps.y > 0.5) p.y = metal;
            if (previewMaps.z > 0.5) p.x = rough;
#endif
            c = graphBRDF(a,p,litNormal,V,delta);
        }
        else if (op == 13) {
            float3 ray = graphSafe(delta), center = float3(0.12,0.12,1.45)-local;
            float d = length(center-ray*dot(center,ray));
            float edge = 0.004+p.y*0.008;
            if (dot(center,ray)>0) c.rgb *= lerp(1.0-p.z,1.0,smoothstep(0.37-p.x-edge,0.37-p.x+edge,d));
        }
        else if (op == 14) surface = previewEye.w > 0.5 ? c : saturate(c);
        else if (op == 16) c = surface;
        else if (op == 17) c.rgb *= smoothstep(p.x,p.x+p.y,max(c.r,max(c.g,c.b)));
        else if (op == 19) c.rgb += b.rgb*p.x;
        else if (op == 20) c.rgb *= exp2(p.x);
        else if (op == 21) {
            float y = dot(c.rgb,float3(0.2126,0.7152,0.0722));
            c.rgb = (lerp(float3(y,y,y),c.rgb,p.y)-0.5)*p.x+0.5+float3(0.12,0,-0.12)*p.z;
        }
        else if (op == 22) c.rgb *= 1.0-p.x*smoothstep(p.y,0.71,length(uv-0.5));
        else if (op == 23) {
            float3 x = max(0.0,c.rgb*p.x);
            c.rgb = saturate((x*(2.51*x+0.03))/(x*(2.43*x+0.59)+0.14));
        }
        else if (op == 27) c = p;
        else if (op == 28) c = a-b;
        else if (op == 29) c = a*sign(b)/max(abs(b),0.00001);
        else if (op == 30) c = min(a,b);
        else if (op == 31) c = max(a,b);
        else if (op == 32) c = abs(a);
        else if (op == 33) c = sin(a);
        else if (op == 34) c = cos(a);
        else if (op == 35) c = frac(a);
        else if (op == 36) c = pow(clamp(abs(a),0.00001,100.0),clamp(b,-4.0,4.0));
        else if (op == 37) c = sqrt(max(a,0.0));
        else if (op == 38) c = float4(1,1,1,1)*dot(a,b);
        else if (op == 39) c = p;
        if (op >= 14 && op <= 26 && previewEye.w < 0.5) c = saturate(c);
        values[int(instruction.w)] = c;
    }
    return float4(values[int(previewInfo.w)].rgb,1);
}
