#version 450

layout(location = 0) in float depth;
#ifdef ALPHA_CUTOUT
layout(location = 1) in vec2 texCoord;
layout(set=0,binding=0) uniform sampler2D albedo;
layout(push_constant) uniform Mask { layout(offset=80) vec2 alpha; };
#endif

void main() {
#ifdef ALPHA_CUTOUT
    if (texture(albedo, texCoord).a * alpha.x < alpha.y) discard;
#endif
    if (depth < 0.0 || depth >= 1.0) discard;
    gl_FragDepth = depth;
}
