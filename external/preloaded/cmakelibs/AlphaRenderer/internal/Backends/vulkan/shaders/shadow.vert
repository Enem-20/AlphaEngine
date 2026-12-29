#version 450

layout(location = 0) in vec3 position;
layout(push_constant) uniform Shadow {
    vec4 rowX;
    vec4 rowY;
    vec4 rowW;
    vec4 rowDepth;
};
layout(location = 0) out float depth;

void main() {
    vec4 p = vec4(position, 1.0);
    float w = dot(rowW, p);
    gl_Position = vec4(dot(rowX, p), dot(rowY, p), w - 0.0001, w);
    depth = dot(rowDepth, p);
}
