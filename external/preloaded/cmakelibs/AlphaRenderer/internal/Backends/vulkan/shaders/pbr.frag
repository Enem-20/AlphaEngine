#version 450
layout(constant_id = 0) const bool srgbAttachment = false;
layout(set=0,binding=0) uniform sampler2D albedo;
layout(set=1,binding=0,std140) uniform Material { vec4 params[60]; };
layout(set=1,binding=1) uniform sampler2D depthAtlas;
layout(set=1,binding=2) uniform sampler2D skyCube;
#ifdef ALPHA_CLUSTERED
layout(set=1,binding=3) uniform sampler2D lightGrid;
#endif
#ifdef ALPHA_BAKED
#ifdef ALPHA_CLUSTERED
layout(set=1,binding=4) uniform sampler2D lightAtlas;
#else
layout(set=1,binding=3) uniform sampler2D lightAtlas;
#endif
#endif
layout(location=0) flat in vec4 alphaTint;
layout(location=1) in vec2 alphaUV;
layout(location=2) in vec3 alphaNormal;
layout(location=3) in vec3 alphaPosition;
layout(location=0) out vec4 outputColor;
#define ALPHA_PBR_VULKAN
#include "../../MeshPbr.glsl"
void main() {
    outputColor = shade(alphaUV,alphaTint);
    if (srgbAttachment) outputColor.rgb = linearize(outputColor.rgb);
}
