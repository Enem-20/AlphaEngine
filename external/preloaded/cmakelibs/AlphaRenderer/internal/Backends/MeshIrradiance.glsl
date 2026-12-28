// Six local-axis samples packed as exact 24-bit integers in float instance attributes.
vec3 rgb24(float value) {
    uint c = uint(value);
    return vec3((c >> 16) & 255u, (c >> 8) & 255u, c & 255u) * (1.0/255.0);
}
vec3 meshIrradiance(vec3 n, vec4 xy, vec4 z, vec3 fallback) {
    float length2 = dot(n,n);
    if (z.z == 0.0 || !(length2 > 1e-12)) return fallback;
    vec3 weights = (n*n) / length2;
    return weights.x * rgb24(n.x >= 0.0 ? xy.x : xy.y)
         + weights.y * rgb24(n.y >= 0.0 ? xy.z : xy.w)
         + weights.z * rgb24(n.z >= 0.0 ? z.x : z.y);
}
