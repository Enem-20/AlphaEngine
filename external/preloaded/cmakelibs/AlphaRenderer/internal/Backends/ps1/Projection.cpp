#include "Ps1MeshBackend.hpp"
#include <psxgte.h>
#include <inline_c.h>

namespace Alpha::Engine::detail {
namespace {
constexpr unsigned unit = 4096;
constexpr unsigned screen = 256;

bool enableProjection() {
    auto enabled = [] {
        unsigned status;
        asm volatile("mfc0 %0,$12; nop" : "=r"(status));
        return bool(status & (1u << 30));
    };
    if (enabled()) return true;
    InitGeom();
    return enabled();
}

template<unsigned Register>
void control(int value) {
    constexpr unsigned ctc2 = 0x48c80000u | (Register << 11);
    asm volatile("move $8,%0; .word %1" :: "r"(value), "i"(ctc2) : "$8", "memory");
}

template<unsigned Bits>
bool fixed(float number, short& out, unsigned limit = 2 * unit) {
    const unsigned bits = __builtin_bit_cast(unsigned, number);
    const unsigned exponent = bits >> 23 & 255;
    if (exponent < 126 - Bits) {
        out = 0;
        return true;
    }
    if (exponent >= 142 - Bits) return false;
    const auto shift = 150 - Bits - exponent;
    const auto mantissa = (bits & 0x7fffffu) | 0x800000u;
    const auto magnitude = (mantissa + (1u << (shift - 1))) >> shift;
    if (magnitude > limit) return false;
    out = short(bits >> 31 ? -int(magnitude) : int(magnitude));
    return true;
}

bool column(Vec3 axis, float scale, short* matrix) {
    if (scale != 1) {
        axis.x *= scale;
        axis.y *= scale;
        axis.z *= scale;
    }
    return fixed<4>(axis.x, matrix[0]) && fixed<4>(axis.y, matrix[3]) && fixed<12>(axis.z, matrix[6]);
}

bool projectTriple(const SVECTOR* vertices, DrawCommand::Point* points, unsigned* depths) {
    constexpr unsigned rtpt = 0x4a280030u;
    constexpr unsigned cfc2 = 0x4848f800u;
    asm volatile("" ::: "memory");
    gte_ldv3c(vertices);
    asm volatile("nop; nop; .word %0" :: "i"(rtpt) : "memory");
    gte_stsxy3c(points);
    gte_stsz3c(depths);
    unsigned flags;
    asm volatile(".word %1; nop; move %0,$8" : "=r"(flags) : "i"(cfc2) : "$8","memory");
    return !(flags & ~0x1000u);
}
}

static bool project(const MeshProjection& lens, const auto* vertices, unsigned count, ProjectedVertex* output) {
    if (!vertices || !output || !count || lens.width > 640 || lens.height > 512 ||
        !(lens.nearPlane > 0 && lens.nearPlane < 8 && lens.farPlane > 2)) return false;
    short m[9], tx, ty, tz;
    if (!column(lens.x, lens.scale.x, m) || !column(lens.y, lens.scale.y, m+1) ||
        !column(lens.z, lens.scale.z, m+2) ||
        !fixed<4>(lens.p.x, tx, 32767) || !fixed<4>(lens.p.y, ty, 32767) ||
        !fixed<12>(lens.p.z, tz, 32767)) return false;
    const unsigned nearLimit = unsigned(lens.nearPlane * unit) + 10;
    const unsigned minimum = nearLimit < 2 * unit ? 2 * unit : nearLimit;
    const unsigned maximum = lens.farPlane > 8 ? 32767 : unsigned(lens.farPlane * unit) - 10;
    if (minimum > maximum || !enableProjection()) return false;
    auto pair = [&](unsigned i) { return int(unsigned(m[i+1]) << 16 | static_cast<unsigned short>(m[i])); };
    control<0>(pair(0));
    control<1>(pair(2));
    control<2>(pair(4));
    control<3>(pair(6));
    control<4>(m[8]);
    control<5>(tx);
    control<6>(ty);
    control<7>(tz);
    control<24>((lens.width + 1) << 15);
    control<25>((lens.height + 1) << 15);
    control<26>(screen);

    for (unsigned i = 0; i < count;) {
        alignas(4) SVECTOR input[3];
        const unsigned n = count - i < 3 ? count - i : 3;
        for (unsigned j = 0; j < n; ++j) {
            const auto& v = vertices[i+j];
            auto& f = input[j];
            if (!fixed<12>(v.x, f.vx) || !fixed<12>(v.y, f.vy) || !fixed<12>(v.z, f.vz)) return false;
            f.pad = 0;
        }
        for (unsigned j = n; j < 3; ++j) input[j] = input[0];
        alignas(4) DrawCommand::Point points[3];
        unsigned depths[3];
        if (!projectTriple(input, points, depths)) return false;
        for (unsigned j = 0; j < n; ++j) {
            auto p = points[j];
            if (depths[j] < minimum || depths[j] > maximum ||
                p.x <= 1 || p.y <= 1 || unsigned(p.x) + 1 >= lens.width || unsigned(p.y) + 1 >= lens.height)
                return false;
            output[i+j] = {p.x, p.y, depths[j]};
        }
        i += n;
    }
    return true;
}

bool projectMesh(const MeshProjection& lens, const Vec3* vertices, unsigned count, ProjectedVertex* output) {
    return project(lens, vertices, count, output);
}

bool projectMesh(const MeshProjection& lens, const ModelVertex* vertices, unsigned count, ProjectedVertex* output) {
    return project(lens, vertices, count, output);
}
}
