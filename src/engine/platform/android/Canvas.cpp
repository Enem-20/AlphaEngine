#include "Canvas.hpp"
#include "FilteredRow.hpp"
#include <Alpha/Engine/UI.hpp>
#include <Alpha/Engine/detail/FieldVisitor.hpp>
#include <Alpha/Engine/detail/MaterialSampling.hpp>
#if __has_include(<Alpha/Engine/GameMaterials.hpp>)
#include <Alpha/Engine/GameMaterials.hpp>
#endif
#include <algorithm>
#include <bit>
#include <limits>

namespace Alpha::Engine::Android {
namespace raster {

using Pixel = std::uint32_t;
static_assert(std::endian::native == std::endian::little);

constexpr Pixel rgba(unsigned rgb) {
    return 0xff000000u | ((rgb & 255) << 16) | (rgb & 0xff00) | ((rgb >> 16) & 255);
}

// Interpolate two pairs of channels in parallel, with 8 fractional bits.
constexpr Pixel mix(Pixel a, Pixel b, unsigned t) {
    constexpr Pixel pairs = 0x00ff00ff;
    const auto lo = ((a & pairs) * (256 - t) + (b & pairs) * t + 0x00800080) >> 8;
    const auto hi = ((a >> 8) & pairs) * (256 - t) + ((b >> 8) & pairs) * t + 0x00800080;
    return (lo & pairs) | (hi & ~pairs);
}

constexpr auto product = [](unsigned a, unsigned b) { return (a * b + 127) / 255; };

constexpr Pixel channels(Pixel a, Pixel b, auto combine) {
    auto at = [&](int shift) { return combine((a >> shift) & 255, (b >> shift) & 255) << shift; };
    return at(0) | at(8) | at(16) | 0xff000000u;
}

struct Paint {
    Pixel tint;
    MaterialBlend blend = MaterialBlend::Alpha;
    MaterialFilter filter = MaterialFilter::Nearest;
    const TexturePage* page{};
    std::array<float, 4> uv{0, 0, 1, 1};

    Status compose(const Material& m, const Material* base) {
        auto apply = [&](const Material& part) -> Status {
            if (!detail::validMaterialTint(part.r) || !detail::validMaterialTint(part.g) ||
                !detail::validMaterialTint(part.b) || !detail::validMaterialTint(part.a))
                return fail("Invalid canvas tint");
            auto scale = [&](float value, unsigned shift) {
                return unsigned(float((tint >> shift) & 255) * value + .5f) << shift;
            };
            tint = scale(part.r, 0) | scale(part.g, 8) | scale(part.b, 16) | scale(part.a, 24);
            return detail::composeMaterialUV(uv, part);
        };
        if (auto status = apply(m); !status) return status;
        if (base) {
            if (auto status = apply(*base); !status) return status;
        }
        const auto& mode = base && m.blend.empty() ? base->blend : m.blend;
        if (!mode.empty()) {
            auto value = detail::lowerCamelEnum<MaterialBlend>(mode);
            if (!value) return fail("Unknown canvas blend mode");
            blend = *value;
        }
        const auto& sampling = base && m.filter.empty() ? base->filter : m.filter;
        if (!sampling.empty()) {
            auto value = detail::lowerCamelEnum<MaterialFilter>(sampling);
            if (!value) return fail("Unknown canvas texture filter");
            filter = *value;
        } else if (!page) filter = MaterialFilter::Linear;
        return {};
    }

    void put(Pixel& out, Pixel color) const {
        const auto alpha = color >> 24;
        switch (blend) {
        case MaterialBlend::Alpha:
            if (!alpha) return;
            if (alpha < 255) {
                out = mix(out, color, alpha + (alpha >> 7)) | 0xff000000u;
                return;
            }
            [[fallthrough]];
        case MaterialBlend::Opaque:
            out = color | 0xff000000u;
            break;
        case MaterialBlend::Additive:
            if (alpha) out = channels(out, color, [=](unsigned d, unsigned s) {
                return std::min(255u, d + product(s, alpha));
            });
            break;
        case MaterialBlend::Premultiplied:
            out = channels(out, color, [=](unsigned d, unsigned s) {
                return std::min(255u, s + product(d, 255 - alpha));
            });
            break;
        case MaterialBlend::Multiply:
            // The light map stores glow in A. Only its RGB illuminates this pass.
            out = channels(out, color, product);
            break;
        case MaterialBlend::Screen:
            out = channels(out, color, [](unsigned d, unsigned s) { return s + product(d, 255 - s); });
            break;
        }
    }

    Pixel texel(unsigned index) const {
        Pixel pixel;
        if (page->rgba) std::memcpy(&pixel, page->rgba + index * 4, 4);
        else TexturePage::expand(page->pixels[index], reinterpret_cast<std::uint8_t*>(&pixel));
        return pixel;
    }

    void sample(Pixel& out, Pixel value) const {
        if (tint != 0xffffffffu) {
            const auto alpha = product(value >> 24, tint >> 24);
            value = (channels(value, tint, product) & 0xffffff) | (alpha << 24);
        }
        put(out, value);
    }
};

struct Tap {
    unsigned first, second, weight;
    static Tap at(float coord, unsigned size, bool linear) {
        const float t = std::clamp(coord - (linear ? .5f : 0.f), 0.f, float(size - 1));
        const auto i = unsigned(t);
        return {i, std::min(i + 1, size - 1), unsigned((t - float(i)) * 256 + .5f)};
    }
};

Pixel bilinear(const Paint& paint, Tap x, unsigned top, unsigned bottom, unsigned weight) {
    const auto a = mix(paint.texel(top + x.first), paint.texel(top + x.second), x.weight);
    const auto b = mix(paint.texel(bottom + x.first), paint.texel(bottom + x.second), x.weight);
    return mix(a, b, weight);
}

struct Vertex {
    int x, y;
    float u, v;
};

struct Target {
    Pixel* pixels;
    int width, height, stride;
    std::vector<Tap>& columns;
    std::vector<Pixel>& scratch;
    int firstRow{};

    Pixel* row(int y) const { return pixels + std::size_t(y) * stride; }

    // Fog and lighting use a small grid stretched over the viewport. Keep its
    // two filtered rows so a source row is interpolated horizontally only once.
    void upscale(int l, int t, int r, int b, Vertex a, float dv, const Paint& paint) const {
        if (scratch.size() < 2u * width) scratch.resize(2u * width);
        struct Line {
            Pixel* pixels;
            unsigned index = ~0u;
        } top{scratch.data()}, bottom{scratch.data() + width};
        auto filter = [&](Line& line, unsigned y) {
            if (line.index == y) return;
            line.index = y;
            const auto offset = y * paint.page->width;
            for (int x = l; x < r; ++x) {
                const auto u = columns[x];
                line.pixels[x] = mix(paint.texel(offset + u.first), paint.texel(offset + u.second), u.weight);
            }
        };
        for (int y = t; y < b; ++y) {
            const auto v = Tap::at(a.v + (y - a.y + .5f) * dv, paint.page->height, true);
            if (v.first == bottom.index || v.second == top.index) std::swap(top, bottom);
            filter(top, v.first);
            filter(bottom, v.second);
            auto* out = row(y);
            auto color = [&](int x) { return mix(top.pixels[x], bottom.pixels[x], v.weight); };
            int start = l;
#if defined(__ARM_NEON)
            auto blend = [&]<MaterialBlend mode>() {
                return filtered::composite<mode>(out, top.pixels, bottom.pixels, v.weight, paint.tint, l, r);
            };
            if (paint.blend == MaterialBlend::Multiply && paint.tint == 0xffffffffu)
                start = blend.template operator()<MaterialBlend::Multiply>();
            else if (paint.blend == MaterialBlend::Additive)
                start = blend.template operator()<MaterialBlend::Additive>();
            else if (paint.blend == MaterialBlend::Alpha && paint.tint == 0xffffffffu)
                start = blend.template operator()<MaterialBlend::Alpha>();
#endif
            if (paint.blend == MaterialBlend::Multiply && paint.tint == 0xffffffffu) {
                for (int x = start; x < r; ++x) out[x] = channels(out[x], color(x), product);
            } else {
                for (int x = start; x < r; ++x) paint.sample(out[x], color(x));
            }
        }
    }

    void rectangle(Vertex a, Vertex c, const Paint& paint) const {
        const int l = std::max(0, std::min(a.x, c.x)), r = std::min(width, std::max(a.x, c.x));
        const int t = std::max(firstRow, std::min(a.y, c.y)), b = std::min(height, std::max(a.y, c.y));
        if (l >= r || t >= b) return;
        if (!paint.page) {
            if (paint.blend == MaterialBlend::Opaque ||
                (paint.blend == MaterialBlend::Alpha && paint.tint >> 24 == 255)) {
                for (int y = t; y < b; ++y) std::fill(row(y) + l, row(y) + r, paint.tint | 0xff000000u);
            } else {
                for (int y = t; y < b; ++y)
                    for (int x = l; x < r; ++x) paint.put(row(y)[x], paint.tint);
            }
            return;
        }

        // Widgets, fonts and CPU light maps reuse the same horizontal taps on every row.
        const bool linear = paint.filter == MaterialFilter::Linear;
        const auto pitch = paint.page->width;
        const float du = (c.u - a.u) / (c.x - a.x), dv = (c.v - a.v) / (c.y - a.y);
        if (columns.size() < unsigned(r)) columns.resize(width);
        for (int x = l; x < r; ++x)
            columns[x] = Tap::at(a.u + (x - a.x + .5f) * du, pitch, linear);
        if (linear && r - l >= 32 && b - t >= 8 && std::abs(dv) < 1)
            return upscale(l, t, r, b, a, dv, paint);
        for (int y = t; y < b; ++y) {
            Pixel* out = row(y);
            auto v = Tap::at(a.v + (y - a.y + .5f) * dv, paint.page->height, linear);
            const auto top = v.first * pitch, bottom = v.second * pitch;
            if (linear) {
                for (int x = l; x < r; ++x)
                    paint.sample(out[x], bilinear(paint, columns[x], top, bottom, v.weight));
            } else {
                for (int x = l; x < r; ++x)
                    paint.sample(out[x], paint.texel(top + columns[x].first));
            }
        }
    }

    // The top-left rule assigns shared edges to exactly one triangle, including
    // translucent and additive quads. Evaluate at pixel centres.
    struct Edge {
        std::int64_t value;
        int dx, dy, threshold;
        Edge(Vertex a, Vertex b, int x, int y)
            : value(std::int64_t(b.x - a.x) * (2 * (y - a.y) + 1) -
                    std::int64_t(b.y - a.y) * (2 * (x - a.x) + 1)),
              dx(2 * (a.y - b.y)), dy(2 * (b.x - a.x)),
              threshold(dx > 0 || (!dx && dy > 0) ? 0 : 1) {}
    };

    void triangle(Vertex a, Vertex b, Vertex c, const Paint& paint) const {
        const int l = std::max(0, std::min({a.x, b.x, c.x}));
        const int r = std::min(width, std::max({a.x, b.x, c.x}));
        const int t = std::max(firstRow, std::min({a.y, b.y, c.y}));
        const int end = std::min(height, std::max({a.y, b.y, c.y}));
        if (l >= r || t >= end) return;
        const auto area = std::int64_t(b.x - a.x) * (c.y - a.y) - std::int64_t(b.y - a.y) * (c.x - a.x);
        if (!area) return;
        if (area < 0) std::swap(b, c);
        Edge e0(b, c, l, t), e1(c, a, l, t), e2(a, b, l, t);
        const float inv = .5f / float(std::abs(area));
        const bool linear = paint.filter == MaterialFilter::Linear;
        for (int y = t; y < end; ++y) {
            auto* out = row(y);
            auto i = e0.value, j = e1.value, k = e2.value;
            for (int x = l; x < r; ++x, i += e0.dx, j += e1.dx, k += e2.dx) {
                if (i < e0.threshold || j < e1.threshold || k < e2.threshold) continue;
                if (!paint.page) {
                    paint.put(out[x], paint.tint);
                    continue;
                }
                const unsigned pitch = paint.page->width;
                auto u = Tap::at((float(i) * a.u + float(j) * b.u + float(k) * c.u) * inv, pitch, linear);
                auto v = Tap::at((float(i) * a.v + float(j) * b.v + float(k) * c.v) * inv, paint.page->height, linear);
                const auto top = v.first * pitch;
                paint.sample(out[x], linear ? bilinear(paint, u, top, v.second * pitch, v.weight)
                                            : paint.texel(top + u.first));
            }
            e0.value += e0.dy;
            e1.value += e1.dy;
            e2.value += e2.dy;
        }
    }

    void draw(const DrawCommand& cmd, const Paint& paint, Camera2D camera) const {
        auto vertex = [&](unsigned index, float u, float v) {
            const auto p = cmd.points[index];
            auto project = [&](int value, float origin) {
                constexpr float limit = 1 << 22;
                return int(std::round(std::clamp((value - origin) * camera.zoom, -limit, limit)));
            };
            int x = p.x, y = p.y;
            if (cmd.layer == DrawCommand::Layer::Default && camera != Camera2D{}) {
                x = project(x, camera.x);
                y = project(y, camera.y);
            }
            return Vertex{x, y, paint.uv[0] + u * paint.uv[2], paint.uv[1] + v * paint.uv[3]};
        };
        if (cmd.mapping.mapped) {
            auto mapped = [&](unsigned i) {
                const auto uv = cmd.mapping.corners[i];
                if (!cmd.textured()) return vertex(i, uv.u / 255.f, uv.v / 255.f);
                auto local = [](int value, int start, int size) {
                    return float(std::clamp(value - start, 0, size)) / size;
                };
                return vertex(i, local(uv.u, cmd.u, cmd.w), local(uv.v, cmd.v, cmd.h));
            };
            triangle(mapped(0), mapped(1), mapped(2), paint);
            return;
        }
        auto a = vertex(0, 0, 0), b = vertex(1, 1, 0), c = vertex(2, 1, 1), d = vertex(3, 0, 1);
        if (a.x == d.x && b.x == c.x && a.y == b.y && c.y == d.y) rectangle(a, c, paint);
        else {
            triangle(a, b, d, paint);
            triangle(b, c, d, paint);
        }
    }
};

}

using namespace raster;

struct Canvas::Cache {
    struct Band {
        std::vector<Tap> columns;
        std::vector<Pixel> scratch;
    };
    struct Layer {
        const DrawCommand* command;
        Paint paint;
    };
    std::array<Band, 4> bands;
    std::vector<Layer> layers;
#if __has_include(<Alpha/Engine/GameMaterials.hpp>)
    // Stable IDs come from the packer. A sprite's source and an explicit UI
    // texture can reference the same image without decoding it twice.
    struct Entry {
        std::unique_ptr<Material> base;
        std::shared_ptr<const void> owner;
        TexturePage page;
    };
    std::vector<Entry> materials;
    GameAssets assets;

    Status bind(Paint& paint, const Material& m) {
        if (materials.empty()) materials.resize(GameMaterials::count + 1);
        const Material* base = nullptr;
        const auto source = m.sourceRef();
        if (!source.path.empty()) {
            const MaterialHandle id{GameMaterials::index(source.path.c_str())};
            if (!id) return fail("Unknown canvas material " + source.path);
            auto& slot = materials[id.value()];
            if (!slot.base) {
                auto description = GameMaterials::describe<Material>(source.path.c_str());
                if (!description) return fail(description.error());
                slot.base = std::make_unique<Material>(std::move(*description));
            }
            base = slot.base.get();
        }
        if (auto status = paint.compose(m, base); !status) return status;
        const auto& texture = (m.texture.empty() && base ? base : &m)->textureRef().path;
        if (texture.empty()) return {};
        const TextureHandle id{GameMaterials::index(texture.c_str())};
        if (!id) return fail("Unknown canvas texture " + texture);
        auto& slot = materials[id.value()];
        if (!slot.owner) {
            if (!assets.isOpen()) {
                if (auto status = assets.open(); !status) return status;
            }
            auto loaded = GameMaterials::resolve(texture.c_str(), [&]<class Page>(const char* path) -> Status {
                auto image = std::make_shared<Page>();
                if (auto status = image->load(assets, path); !status) return status;
                slot.page = image->texture();
                slot.owner = std::move(image);
                return {};
            });
            if (!loaded) return loaded;
        }
        paint.page = &slot.page;
        return {};
    }
#else
    Status bind(Paint&, const Material&) { return fail("Canvas texture requires packed materials"); }
#endif

    Status prepare(Paint& paint, const DrawCommand& cmd, const RenderFrame& frame) {
        if (cmd.textured()) {
            const auto* page = frame.texture(cmd.surface.page);
            if (!page || !page->valid() || !cmd.h || cmd.u + cmd.w > page->width || cmd.v + cmd.h > page->height)
                return fail("Canvas sprite outside texture page");
            paint.page = page;
            paint.uv = {float(cmd.u) / page->width, float(cmd.v) / page->height,
                        float(cmd.w) / page->width, float(cmd.h) / page->height};
        }
        if (const auto* m = cmd.surface.material) {
            auto status = m->source.empty() && m->texture.empty() ? paint.compose(*m, nullptr) : bind(paint, *m);
            if (!status) return status;
        }
        if (paint.page) {
            for (unsigned i = 0; i < 4; ++i) {
                paint.uv[i] *= i % 2 ? paint.page->height : paint.page->width;
                if (!(std::abs(paint.uv[i]) <= 1e12f)) return fail("Invalid canvas UV");
            }
        }
        return {};
    }
};

Canvas::Canvas() : cache_(std::make_unique<Cache>()) {}
Canvas::~Canvas() = default;

Status Canvas::render(const RenderFrame& frame, Pixel* rgbaPixels, int width, int height, int stride,
                      Camera2D camera, unsigned clearRgb, GameJobs* jobs) noexcept {
    if (!rgbaPixels || width < 1 || height < 1 || stride < width || width > UINT16_MAX || height > UINT16_MAX ||
        std::size_t(stride) > std::numeric_limits<std::size_t>::max() / sizeof(Pixel) / height ||
        (frame.count && !frame.commands) || (frame.pageCount && !frame.pages) || frame.pageCount > UINT16_MAX ||
        !std::isfinite(camera.x) || !std::isfinite(camera.y) || !std::isfinite(camera.zoom) || camera.zoom <= 0)
        return fail("Invalid canvas frame");
    if (frame.objectCount) return fail("Canvas requires CPU-projected geometry");
    // Resolve materials and component callbacks on the owner thread. Large
    // projected meshes stream directly, without duplicating their command list.
    const auto bands = jobs && frame.count && frame.count <= 2048 && height >= 128 && width >= 256
        ? std::min(jobs->workerCount(), cache_->bands.size()) : 1u;
    auto makeTarget = [&](unsigned index, int first, int end) {
        auto& band = cache_->bands[index];
        Target target{rgbaPixels, width, end, stride, band.columns, band.scratch, first};
        for (int y = first; y < end; ++y) std::fill_n(target.row(y), width, rgba(clearRgb));
        return target;
    };
    auto target = makeTarget(0, 0, bands > 1 ? 0 : height);
    auto& layers = cache_->layers;
    layers.clear();
    for (unsigned i = 0; i < frame.count; ++i) {
        const auto& command = frame.commands[i];
        const auto& reader = command.surface.components;
        if (command.layer == DrawCommand::Layer::Window) {
            const auto* canvas = reader.find
                ? static_cast<const UI::Canvas*>(reader.find(reader.context, UI::Canvas::type).instance) : nullptr;
            if (!canvas || !canvas->window) return fail("Window draw requires a target canvas");
            if (!canvas->visible || (frame.window && frame.window != canvas->window)) continue;
        } else if (reader.find && command.layer != DrawCommand::Layer::Default) {
            const auto* layer = static_cast<const RenderLayer*>(reader.find(reader.context, RenderLayer::type).instance);
            if (layer && !layer->visible) continue;
        }
        Paint paint{rgba(command.color)};
        if (auto status = cache_->prepare(paint, command, frame); !status) return status;
        if (bands > 1) layers.push_back({&command, paint});
        else target.draw(command, paint, camera);
    }
    if (bands <= 1) return {};
    auto status = jobs->parallelFor(bands, [&](std::size_t i) {
        auto part = makeTarget(i, height*i/bands, height*(i+1)/bands);
        for (const auto& layer : layers) part.draw(*layer.command, layer.paint, camera);
    }, 1);
    layers.clear();
    return status;
}

}
