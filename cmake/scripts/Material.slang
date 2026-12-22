#include "AlphaEngine.slangh"

float ddx(float v) { return spirv_asm { result:$$float = OpDPdx $v; }; }
float ddy(float v) { return spirv_asm { result:$$float = OpDPdy $v; }; }
float fwidth(float v) { return spirv_asm { result:$$float = OpFwidth $v; }; }
vector<float, N> ddx<let N : int>(vector<float, N> v) {
    typedef vector<float, N> V;
    return spirv_asm { result:$$V = OpDPdx $v; };
}
vector<float, N> ddy<let N : int>(vector<float, N> v) {
    typedef vector<float, N> V;
    return spirv_asm { result:$$V = OpDPdy $v; };
}
vector<float, N> fwidth<let N : int>(vector<float, N> v) {
    typedef vector<float, N> V;
    return spirv_asm { result:$$V = OpFwidth $v; };
}

#include ALPHA_SOURCE
