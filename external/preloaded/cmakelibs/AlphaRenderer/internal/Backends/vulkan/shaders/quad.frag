#version 450

layout(constant_id = 0) const bool srgbAttachment = false;
layout(set = 0, binding = 0) uniform sampler2D image;
#ifdef ALPHA_MESH_INSTANCES
layout(location = 0) in vec4 color;
#else
layout(location = 0) flat in vec4 color;
#endif
layout(location = 1) in vec2 texCoord;
layout(location = 0) out vec4 outColor;

vec3 toLinear(vec3 rgb) {
    return mix(pow((rgb + 0.055) / 1.055, vec3(2.4)),
               rgb / 12.92, lessThanEqual(rgb, vec3(0.04045)));
}

void main() {
    outColor = texture(image, texCoord) * color;
    if (srgbAttachment) outColor.rgb = toLinear(outColor.rgb);
}
