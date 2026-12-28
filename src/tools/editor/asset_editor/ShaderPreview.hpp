#pragma once
#include "ShaderCompiler.hpp"
#include <cstdint>

namespace Editor::Shaders {
class Preview {
    static float sat(float x) { return std::clamp(x, 0.f, 1.f); }
    static float smooth(float a, float b, float x) {
        float t = sat((x - a) / (b - a));
        return t * t * (3 - 2 * t);
    }
    static float sq(float x) { return x * x; }
    static float dot(Vector a, Vector b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
    static Vector add(Vector a, Vector b, float t = 1) {
        for (unsigned i = 0; i < 4; ++i) a[i] += b[i] * t;
        return a;
    }
    static Vector unit(Vector v) {
        float k = 1 / std::sqrt(std::max(dot(v, v), 1e-10f));
        return {v[0] * k, v[1] * k, v[2] * k, 0};
    }
    static Vector mix(Vector a, Vector b, float t) { return add(a, add(b, a, -1), t); }
    static Vector pbr(Vector a, Vector p, Vector normal, Vector view, Vector delta) {
        auto l = unit(delta), h = unit(add(l, view));
        float nl = sat(dot(normal, l)), nv = std::max(.001f, sat(dot(normal, view)));
        float r = std::max(p[0], .045f), a2 = sq(sq(r)), d = 1 + sq(sat(dot(normal, h))) * (a2 - 1);
        float D = a2 / std::max(3.14159265f * sq(d), 1e-7f), k = sq(r + 1) / 8;
        float G = nl / (nl * (1 - k) + k) * nv / (nv * (1 - k) + k);
        float f = std::pow(1 - sat(dot(view, h)), 5.f);
        float radiance = nl * p[3] * 36 / std::max(dot(delta, delta), .01f);
        for (int i = 0; i < 3; ++i) {
            float al = std::pow(std::max(0.f, a[i]), 2.2f);
            float F = std::lerp(std::lerp(.04f, al, p[1]), 1.f, f);
            float direct =
                (al * (1 - F) * (1 - p[1]) / 3.14159265f + D * G * F / std::max(4 * nl * nv, .0001f)) * radiance;
            a[i] = std::pow(std::max(0.f, direct + al * p[2]), 1 / 2.2f);
        }
        return a;
    }
    using Plan = std::vector<const Node*>;
    static Vector surface(float u, float v, bool plane, const Plan& ops, Vector light) {
        float x = 2.35f * (u - .5f), y = 2.35f * (.5f - v), z2 = 1 - x * x - y * y;
        if (!plane && z2 < 0) {
            float c = .105f + .06f * (1 - v);
            return {c * .82f, c, c * 1.28f, 1};
        }
        Vector n = plane ? Vector{0, 0, 1} : Vector{x, y, std::sqrt(z2)};
        auto pos = plane ? Vector{x, y, 0} : n;
        auto delta = add(light, pos, -1), eye = unit(add({0, 0, 5}, pos, -1));
        std::array<Vector, Graph::limit + 1> colors;
        for (const auto* node : ops) {
            auto p = node->values;
            auto sample = [&](int i) { return node->inputs[i] ? colors[node->inputs[i]] : Vector{}; };
            auto a = sample(0), b = sample(1);
            auto& out = colors[node->id];
            switch (node->op) {
            case Op::Color:
                out = p;
                break;
            case Op::Tint:
                out = {1, 1, 1, 1};
                break;
            case Op::Texture: {
                float c = ((int(u * 10) + int(v * 10)) & 1) ? .8f : .34f;
                out = {c, c, c, 1};
                break;
            }
            case Op::UV:
                out = {u, v, 0, 1};
                break;
            case Op::Normal:
                out = {n[0] * .5f + .5f, n[1] * .5f + .5f, n[2] * .5f + .5f, 1};
                break;
            case Op::Checker:
                out = ((int(u * p[0]) + int(v * p[0])) & 1) ? b : a;
                break;
            case Op::Add:
                out = add(a, b);
                break;
            case Op::Multiply:
                for (int i = 0; i < 4; ++i) out[i] = a[i] * b[i];
                break;
            case Op::Blend:
                out = mix(a, b, p[0]);
                break;
            case Op::Invert:
                out = {1 - a[0], 1 - a[1], 1 - a[2], a[3]};
                break;
            case Op::Clamp:
                for (int i = 0; i < 4; ++i) out[i] = sat(a[i]);
                break;
            case Op::Fresnel:
                out = add(a, {1, 1, 1}, p[1] * std::pow(1 - sat(dot(n, eye)), p[0]));
                break;
            case Op::PBR:
                out = pbr(a, p, n, eye, delta);
                break;
            case Op::Shadow: {
                auto ray = unit(delta), center = add(Vector{.12f, .12f, 1.45f}, pos, -1);
                auto q = add(center, ray, -dot(center, ray));
                float r = .37f - p[0], edge = .004f + p[1] * .008f;
                float w = dot(ray, center) > 0 ? p[2] * (1 - smooth(r - edge, r + edge, std::sqrt(dot(q, q)))) : 0;
                out = mix(a, {0, 0, 0, a[3]}, w);
                break;
            }
            case Op::Material:
                return a;
            default:
                return {};
            }
        }
        return {};
    }
    using Image = std::vector<Vector>;
    static Vector post(const Node& n, const Image& src, const Image& aux, int x, int y) {
        auto pixel = [&](int dx, int dy) {
            return src[std::clamp(y + dy, 0, size - 1) * size + std::clamp(x + dx, 0, size - 1)];
        };
        auto c = pixel(0, 0), p = n.values;
        Vector yuv{.2126f, .7152f, .0722f};
        const float y0 = dot(c, yuv);
        if (n.op == Op::Antialias) {
            auto a = pixel(1, 0), b = pixel(-1, 0), e = pixel(0, 1), f = pixel(0, -1);
            float dx = std::abs(dot(add(a, b, -1), yuv)), dy = std::abs(dot(add(e, f, -1), yuv));
            return mix(c, dx > dy ? mix(e, f, .5f) : mix(a, b, .5f), p[1] * smooth(p[0], 2 * p[0], std::max(dx, dy)));
        }
        if (n.op == Op::Blur) {
            int dx = int(std::round(p[0])), dy = int(std::round(p[1]));
            auto nearPair = mix(pixel(dx, dy), pixel(-dx, -dy), .5f);
            auto farPair = mix(pixel(2 * dx, 2 * dy), pixel(-2 * dx, -2 * dy), .5f);
            return mix(c, mix(nearPair, farPair, .2f), .625f);
        }
        auto peak = std::max({c[0], c[1], c[2]});
        for (int i = 0; i < 3; ++i) {
            auto& a = c[i];
            switch (n.op) {
            case Op::Bright:
                a *= smooth(p[0], p[0] + p[1], peak);
                break;
            case Op::Bloom:
                a += aux[y * size + x][i] * p[0];
                break;
            case Op::Exposure:
                a *= std::exp2(p[0]);
                break;
            case Op::Grade:
                a = (std::lerp(y0, a, p[1]) - .5f) * p[0] + .5f + .12f * (1 - i) * p[2];
                break;
            case Op::Vignette:
                a *= 1 - p[0] * smooth(p[1], .71f, std::hypot(float(x) / size - .5f, float(y) / size - .5f));
                break;
            case Op::Tone:
                a = std::max(0.f, a * p[0]);
                a = sat(a * (2.51f * a + .03f) / (a * (2.43f * a + .59f) + .14f));
                break;
            default:
                break;
            }
        }
        return c;
    }

  public:
    static constexpr int size = 144;
    std::vector<std::uint8_t> rgba;
    unsigned revision{};
    Status update(const Graph& g, bool plane, bool effects) {
        if (auto valid = g.validate(); !valid) return valid;
        auto surfaceOrder = g.order(g.first(Op::Material)->id);
        if (!surfaceOrder) return fail(surfaceOrder.error());
        auto passes = g.order(g.first(Op::Screen)->id);
        if (effects && !passes) return fail(passes.error());
        Plan ops;
        for (int id : *surfaceOrder) ops.push_back(g.get(id));
        auto light = ShaderCompiler::light(g);
        std::array<Image, Graph::limit + 1> images;
        int target = g.first(Op::Scene) ? g.first(Op::Scene)->id : 0;
        auto& image = images[target];
        image.resize(size * size);
        auto store = [&](Vector color) {
            if (!g.hdr)
                for (auto& value : color) value = sat(value);
            return color;
        };
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x)
                image[y * size + x] = store(surface((x + .5f) / size, (y + .5f) / size, plane, ops, light));
        if (effects) {
            std::array<int, Graph::limit + 1> usage{};
            for (int id : *passes)
                for (int ref : g.get(id)->inputs)
                    if (ref) ++usage[ref];
            for (int id : *passes) {
                const auto& n = *g.get(id);
                if (n.op == Op::Scene || n.op == Op::Depth) continue;
                if (n.op == Op::Screen) {
                    target = n.inputs[0];
                    break;
                }
                auto& out = images[id];
                out.resize(size * size);
                for (int y = 0; y < size; ++y)
                    for (int x = 0; x < size; ++x)
                        out[y * size + x] = store(post(n, images[n.inputs[0]], images[n.inputs[1]], x, y));
                for (int ref : n.inputs)
                    if (ref && !--usage[ref]) Image{}.swap(images[ref]);
            }
        }
        rgba.resize(size * size * 4);
        for (int i = 0; i < size * size; ++i) {
            for (int j = 0; j < 3; ++j) rgba[i * 4 + j] = std::uint8_t(std::round(sat(images[target][i][j]) * 255.f));
            rgba[i * 4 + 3] = 255;
        }
        if (!++revision) ++revision;
        return {};
    }
};
}
