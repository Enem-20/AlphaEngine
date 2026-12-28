#version 450
layout(constant_id=0) const bool srgbAttachment=false;
layout(set=0,binding=0) uniform sampler2D albedo;
layout(location=0) flat in vec4 setting;
layout(location=1) in vec2 uv;
layout(location=0) out vec4 result;
#define ALPHA_VK
#include "../../Film.glsl"
void main() {
    result=shade(uv,setting);
    if (srgbAttachment)
        result.rgb=mix(result.rgb/12.92,pow((result.rgb+.055)/1.055,vec3(2.4)),greaterThan(result.rgb,vec3(.04045)));
}
