#version 450

layout(location = 0) in vec3 position;
#ifdef ALPHA_VULKAN_SKIN
#define ALPHA_DEPTH_SKIN
#include "../../MeshSkin.glsl"
#endif
#ifdef ALPHA_CUTOUT
layout(location = 2) in vec2 uv;
layout(location = 1) out vec2 texCoord;
#endif
layout(push_constant) uniform Shadow {
    vec4 rowX;
    vec4 rowY;
    vec4 rowW;
    vec4 rowDepth;
#ifdef ALPHA_CUTOUT
    vec4 uvRect;
#endif
};
layout(location = 0) out float depth;

void main() {
#ifdef ALPHA_VULKAN_SKIN
    vec3 n=vec3(0);
    vec4 p=vec4(skinVertex(position,n),1.0);
#else
    vec4 p = vec4(position, 1.0);
#endif
    float w = dot(rowW, p);
    gl_Position = vec4(dot(rowX, p), dot(rowY, p), w - 0.0001, w);
    depth = dot(rowDepth, p);
#ifdef ALPHA_CUTOUT
    texCoord = uvRect.xy + vec2(uv.x, 1.0 - uv.y) * uvRect.zw;
#endif
}
