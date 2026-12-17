#version 450

layout(location = 0) in vec3 position;
layout(location = 1) in vec3 normal;
layout(location = 2) in vec2 uv;
layout(push_constant) uniform Mesh {
    vec4 rowX;
    vec4 rowY;
    vec4 rowW;
    vec4 color;
    vec4 uvRect;
} mesh;

layout(location = 0) flat out vec4 color;
layout(location = 1) out vec2 texCoord;
layout(location = 2) out vec3 alphaNormal;
layout(location = 3) out vec3 alphaPosition;

void main() {
    vec4 p = vec4(position, 1.0);
    float w = dot(mesh.rowW, p);
    gl_Position = vec4(dot(mesh.rowX, p), dot(mesh.rowY, p), w - 0.05, w);
    texCoord = mesh.uvRect.xy + vec2(uv.x, 1.0 - uv.y) * mesh.uvRect.zw;
    color = mesh.color;
    alphaNormal = normal;
    alphaPosition = position;
}
