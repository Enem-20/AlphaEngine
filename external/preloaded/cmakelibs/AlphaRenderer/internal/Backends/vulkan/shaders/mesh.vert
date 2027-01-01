#version 450

layout(location = 0) in vec3 position;
layout(location = 1) in vec3 normal;
layout(location = 2) in vec2 uv;
#ifdef ALPHA_VULKAN_SKIN
#include "../../MeshSkin.glsl"
#endif
#ifdef ALPHA_MESH_INSTANCES
layout(location=3) in vec4 rowX;
layout(location=4) in vec4 rowY;
layout(location=5) in vec4 rowW;
layout(location=6) in vec4 tint;
layout(location=7) in vec4 rectangle;
layout(location=8) in vec4 lightXY;
layout(location=9) in vec4 lightZ;
#include "../../MeshIrradiance.glsl"
layout(push_constant) uniform View { float aspect; };
#else
layout(push_constant) uniform Mesh {
    vec4 rowX;
    vec4 rowY;
    vec4 rowW;
    vec4 color;
    vec4 uvRect;
} mesh;
#endif

#ifdef ALPHA_MESH_INSTANCES
layout(location = 0) out vec4 color;
#else
layout(location = 0) flat out vec4 color;
#endif
layout(location = 1) out vec2 texCoord;
#ifdef ALPHA_INDEXED_TEXTURES
layout(location = 10) in uint descriptorIndex;
layout(location = 4) flat out uint textureIndex;
#else
layout(location = 2) out vec3 alphaNormal;
layout(location = 3) out vec3 alphaPosition;
#endif

void main() {
#ifdef ALPHA_VULKAN_SKIN
    vec3 n=normal;
    vec4 p=vec4(skinVertex(position,n),1.0);
#else
    vec4 p = vec4(position, 1.0);
#endif
#ifdef ALPHA_MESH_INSTANCES
    float w = dot(rowW, p);
    gl_Position = vec4(dot(rowX * aspect, p), dot(rowY, p), w - 0.05, w);
    texCoord = rectangle.xy + vec2(uv.x, 1.0 - uv.y) * rectangle.zw;
    color = vec4(meshIrradiance(normal, lightXY, lightZ, tint.rgb), tint.a);
#else
    float w = dot(mesh.rowW, p);
    gl_Position = vec4(dot(mesh.rowX, p), dot(mesh.rowY, p), w - 0.05, w);
    texCoord = mesh.uvRect.xy + vec2(uv.x, 1.0 - uv.y) * mesh.uvRect.zw;
    color = mesh.color;
#endif
#ifdef ALPHA_INDEXED_TEXTURES
    textureIndex = descriptorIndex;
#else
    #ifdef ALPHA_VULKAN_SKIN
        alphaNormal = n;
    #else
        alphaNormal = normal;
    #endif
    alphaPosition = p.xyz;
#endif
}
