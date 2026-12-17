#include "AlphaEngine.slangh"

float3 cameraAxis(float3 p, float3 n, float depth) {
    float3 dx = ddx(p);
    float3 dy = ddy(p);
    float3 slope = cross(n, dy) * ddx(depth) + cross(dx, n) * ddy(depth);
    float area = dot(dx, cross(dy, n));
    if (abs(area) < 1.0e-12) return n;
    slope /= area;
    return normalize(slope + n * sqrt(max(0.0, 1.0 - dot(slope, slope))));
}

float3 pavilion(float3 p, float3 ray, float3x3 frame) {
    float3 scale = float3(0.82, 0.51, 0.82);
    float3 a = p * scale;
    float3 b = ray * scale;
    float h = dot(a, b);
    float d = dot(b, b);
    float reach = (sqrt(max(0.0, h * h + d * (1.0 - dot(a, a)))) - h) / d;
    float3 q = p + reach * ray;
    float sector = atan2(q.x, q.z + 0.000001) * 1.27323954;
    float across = abs(2.0 * frac(sector) - 1.0);
    float band = q.y + 0.40 * across - 0.20 + 0.23 * q.z;
    float seam = abs(band) + 0.74 * across;
    float slope = seam > 1.26 ? 1.14 : 0.22;
    float phi = (floor(sector) + 0.5) * 0.78539816;
    float3 back = normalize(float3(sin(phi), sign(band) * slope, cos(phi)));
    float3 reflected = reflect(ray, back);
    float3 bounce = mul(frame, reflected);
    float3 inner = q + 1.55 * reflected;
    float sea = smoothstep(-0.24, 1.09, bounce.y + 0.47 * inner.x + 0.22 * inner.y - 0.22 * q.z);
    float flame = 1.0 - smoothstep(0.02, 0.65, abs(dot(inner, float3(0.67, 0.75, -0.33)) - 0.31));
    float line = 1.0 - smoothstep(0.0, 0.050, min(abs(band), abs(seam - 1.26)));
    float fire = pow(max(dot(bounce, float3(-0.56, 0.75, 0.35)), 0.0), 8.0);
    float honey = pow(max(dot(bounce, float3(0.85, 0.17, 0.50)), 0.0), 19.0);
    float3 body = lerp(float3(0.015, 0.04, 0.19), float3(0.0, 0.70, 0.59), sea);
    body += float3(0.13, 0.45, 0.55) * (flame + line * 0.64);
    float absorption = smoothstep(0.4, 2.8, reach);
    body *= 1.0 - float3(0.50, 0.31, 0.06) * absorption;
    return body + float3(0.39, 0.62, 0.91) * fire + float3(1.25, 0.51, 0.04) * honey;
}

float4 shade(float2 uv, float4 tint) {
    float3 p = alphaPosition;
    float3 n = normalize(alphaNormal);
    float depth = 1.0 / alphaFragCoord.w;
    float3 axis = cameraAxis(p, n, depth);
    float3 up = abs(axis.y) > 0.99 ? float3(0.0, 0.0, 1.0) : float3(0.0, 1.0, 0.0);
    float3 right = normalize(cross(up, axis));
    float3x3 frame = float3x3(right, cross(axis, right), axis);
    float3 eye = normalize((depth + dot(axis, p)) * axis - p);
    float3 r = mul(frame, reflect(-eye, n));
    float rim = pow(max(0.0, 1.0 - dot(n, eye)), 2.0);
    float3 glass = pavilion(p, refract(-eye, n, 0.62), frame);
    float height = smoothstep(-1.9, 1.9, p.y);
    float3 color = glass * (0.77 + height * 0.18);
    color += float3(0.05, 0.07, 0.21) * (1.0 - height);

    float sky = smoothstep(0.12, 1.27, r.y - 0.43 * r.x);
    float cool = 1.0 - smoothstep(0.02, 0.18, abs(dot(r, float3(0.91, 0.26, -0.26)) + 0.56));
    float strip = abs(dot(r, float3(0.85, 0.26, 0.46)) - 0.63);
    float edge = 1.0 - smoothstep(0.004, 0.025, strip);
    color += float3(0.18, 0.46, 0.73) * sky;
    color += float3(0.78, 0.91, 0.98) * cool * (0.07 + sky);
    color = lerp(color, float3(1.0, 0.81, 0.41), edge * 0.94);
    color += float3(0.18, 0.76, 1.03) * rim;
    color += float3(1.0, 0.71, 0.17) * 0.33 * (1.0 - smoothstep(0.005, 0.19, strip));
    float facet = abs(dot(r, float3(0.44, -0.85, 0.28)) - 0.79);
    color += float3(0.40, 0.92, 1.00) * (1.0 - smoothstep(0.001, 0.022, facet));
    return float4(color, 1.0) * tint;
}
