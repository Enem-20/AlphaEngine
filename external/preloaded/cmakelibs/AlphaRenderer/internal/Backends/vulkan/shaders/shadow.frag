#version 450

layout(location = 0) in float depth;

void main() {
    if (depth < 0.0 || depth >= 1.0) discard;
    gl_FragDepth = depth;
}
