#version 450

layout(push_constant) uniform Quad {
    vec4 xy01;
    vec4 xy23;
    vec4 rgba;
    vec4 uv;
    vec2 pixelToNdc;
} quad;

layout(location = 0) flat out vec4 color;
layout(location = 1) out vec2 texCoord;
layout(location = 2) out vec3 alphaNormal;
layout(location = 3) out vec3 alphaPosition;

void main() {
    const int indices[6] = int[](0, 1, 2, 2, 3, 0);
    const vec2 uv[4] = vec2[](vec2(0, 0), vec2(1, 0), vec2(1, 1), vec2(0, 1));
    vec2 corners[4] = vec2[](quad.xy01.xy, quad.xy01.zw, quad.xy23.xy, quad.xy23.zw);
    int corner = indices[gl_VertexIndex];
    gl_Position = vec4(corners[corner] * quad.pixelToNdc - 1.0, 0.0, 1.0);
    if (gl_InstanceIndex == 1) {
        vec2 triangleUV[3] = vec2[](quad.uv.xy, quad.uv.zw, quad.xy23.zw);
        texCoord = triangleUV[corner];
    } else {
        texCoord = quad.uv.xy + uv[corner] * quad.uv.zw;
    }
    color = quad.rgba;
    alphaNormal = vec3(0, 0, 1);
    alphaPosition = vec3(texCoord, 0);
}
