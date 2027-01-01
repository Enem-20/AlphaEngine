#version 450

#ifdef ALPHA_SPRITE_INSTANCES
layout(location = 0) in vec4 xy01;
layout(location = 1) in vec4 xy23;
layout(location = 2) in vec4 rgba;
layout(location = 3) in vec4 uvRect;
layout(push_constant) uniform Projection {
    layout(offset = 64) vec2 pixelToNdc;
};
#else
layout(push_constant) uniform Quad {
    vec4 xy01;
    vec4 xy23;
    vec4 rgba;
    vec4 uvRect;
    vec2 pixelToNdc;
};
#endif

layout(location = 0) flat out vec4 color;
layout(location = 1) out vec2 texCoord;
#ifdef ALPHA_INDEXED_TEXTURES
layout(location = 4) in uint descriptorIndex;
layout(location = 4) flat out uint textureIndex;
#else
layout(location = 2) out vec3 alphaNormal;
layout(location = 3) out vec3 alphaPosition;
#endif

void main() {
    const int indices[9] = int[](0, 1, 2, 2, 3, 0, 0, 1, 2);
    const vec2 uv[4] = vec2[](vec2(0, 0), vec2(1, 0), vec2(1, 1), vec2(0, 1));
    vec2 corners[4] = vec2[](xy01.xy, xy01.zw, xy23.xy, xy23.zw);
    int corner = indices[gl_VertexIndex];
    gl_Position = vec4(corners[corner] * pixelToNdc - 1.0, 0.0, 1.0);
    if (gl_VertexIndex >= 6) {
        vec2 triangleUV[3] = vec2[](uvRect.xy, uvRect.zw, xy23.zw);
        texCoord = triangleUV[corner];
    } else {
        texCoord = uvRect.xy + uv[corner] * uvRect.zw;
    }
    color = rgba;
#ifdef ALPHA_INDEXED_TEXTURES
    textureIndex = descriptorIndex;
#else
    alphaNormal = vec3(0, 0, 1);
    alphaPosition = vec3(texCoord, 0);
#endif
}
