#include "../../VisibilityGrid.hpp"

layout(std430, set = 0, binding = 3) readonly buffer VisibilityDepth {
    float cells[];
} visibilityDepth;

// ndcMin/Max enclose the projected object in aspect-independent X/W, Y/W.
// Use the smallest mip with at most two touched cells along each axis.
bool occluded(vec2 ndcMin, vec2 ndcMax, float nearestW) {
    if (!(nearestW > ALPHA_DEPTH_NEAR + 0.0001 && nearestW < 1e9) ||
        !all(lessThanEqual(ndcMin, ndcMax))) return false;
    const ivec2 size = ivec2(ALPHA_DEPTH_WIDTH, ALPHA_DEPTH_HEIGHT);
    const float scale = 0.5 * float(ALPHA_DEPTH_HEIGHT);
    const float pad = ALPHA_DEPTH_INSET + 0.0001;
    vec2 lo = ndcMin * scale + vec2(size) * 0.5 - pad;
    vec2 hi = ndcMax * scale + vec2(size) * 0.5 + pad;
    if (!all(greaterThan(lo, vec2(0))) || !all(lessThan(hi, vec2(size)))) return false;
    ivec2 first = ivec2(lo), last = ivec2(hi);
    ivec2 delta = last - first;
    int level = min(findMSB(max(0, max(delta.x, delta.y) - 1)) + 1, findMSB(size.y));
    first >>= level;
    last >>= level;
    int stride = size.x >> level;
    int offset = (size.x * size.y - stride * (size.y >> level)) * 4 / 3;
    int row0 = offset + first.y * stride;
    int row1 = offset + last.y * stride;
    float depth = min(min(visibilityDepth.cells[row0 + first.x], visibilityDepth.cells[row0 + last.x]),
                      min(visibilityDepth.cells[row1 + first.x], visibilityDepth.cells[row1 + last.x]));
    // Include a guard for the minimum supported depth attachment precision.
    return depth > ALPHA_DEPTH_NEAR / nearestW + 4.0 / 65535.0;
}
