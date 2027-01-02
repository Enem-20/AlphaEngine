#pragma once

#include <Alpha/Contracts/Rectangle.hpp>
#include <cstring>
#include <Alpha/Contracts/ComponentView.hpp>
#include <Alpha/Contracts/Transform.hpp>
#if !ALPHA_PS1
#include <memory>
#include <span>
#include <tuple>
#endif

namespace Alpha::Engine {
struct Sprite {
    static constexpr auto type = "Alpha.Sprite.v1";
    unsigned char u{}, v{};
    unsigned short w{}, h{};
    unsigned char scale = 1;
    unsigned tint = 0xffffff;
};

constexpr std::uint16_t pixel(unsigned rgb) {
    return 0x8000 | ((rgb >> 19) & 31) | ((rgb >> 6) & 0x3e0) | ((rgb << 7) & 0x7c00);
}

struct TexturePage {
    const std::uint16_t* pixels{};
    unsigned width{}, height{}, revision{};
    const std::uint8_t* rgba{};
#if ALPHA_PS1
    const std::uint8_t* mask{};
    const void* source{};
    void (*readRow)(const void*, unsigned, std::uint16_t*) noexcept{};
    constexpr void expandMaskRow(unsigned y, std::uint16_t* out) const {
        const auto* row = mask + y * ((width + 7) / 8);
        for (unsigned x = 0; x < width; ++x)
            out[x] = row[x >> 3] & (1u << (x & 7)) ? 0xffff : 0;
    }
#endif
    constexpr bool operator==(const TexturePage&) const = default;
    static constexpr std::uint16_t pack(const std::uint8_t* p) noexcept {
        return p[3] < 128 ? 0 : pixel((unsigned(p[0]) << 16) | (unsigned(p[1]) << 8) | p[2]);
    }
    static constexpr void expand(std::uint16_t p, std::uint8_t* out) noexcept {
        for (unsigned i = 0; i < 3; ++i) {
            const auto five = (p >> (5 * i)) & 31u;
            out[i] = static_cast<std::uint8_t>((five << 3) | (five >> 2));
        }
        out[3] = p ? 255 : 0;
    }
    void copyRow(unsigned y, std::uint16_t* out) const noexcept {
#if ALPHA_PS1
        if (mask) return expandMaskRow(y, out);
        if (readRow) return readRow(source, y, out);
#endif
        if (pixels) std::memcpy(out, pixels + y * width, width * sizeof(*out));
        else for (unsigned x = 0; x < width; ++x)
            out[x] = pack(rgba + 4 * (y * width + x));
    }
    void copyRgba(std::uint8_t* out) const noexcept {
        if (rgba) std::memcpy(out, rgba, width * height * 4);
#if ALPHA_PS1
        else if (mask || readRow) {
            alignas(4) std::uint16_t row[256];
            for (unsigned y = 0; y < height; ++y) {
                copyRow(y, row);
                for (unsigned x = 0; x < width; ++x)
                    expand(row[x], out + 4 * (y * width + x));
            }
        }
#endif
        else for (unsigned i = 0; i < width * height; ++i) expand(pixels[i], out + 4 * i);
    }
    constexpr bool valid() const {
        unsigned sources = unsigned(bool(pixels)) + unsigned(bool(rgba));
#if ALPHA_PS1
        if (bool(source) != bool(readRow)) return false;
        sources += unsigned(bool(mask)) + unsigned(bool(readRow));
#else
        if (rgba) return sources == 1 && width && height && revision && width <= UINT16_MAX &&
                         height <= UINT16_MAX && std::uint64_t(width) * height <= UINT32_MAX / 4;
#endif
        if (sources != 1) return false;
        return width && height && width <= 256 && height <= 256 && revision;
    }
};

namespace detail {
constexpr unsigned modulate(unsigned color, unsigned tint) noexcept {
    if (tint == 0xffffff) return color;
    if (color == 0xffffff) return tint;
    auto channel = [&](unsigned shift) {
        const unsigned product = ((color >> shift) & 255) * ((tint >> shift) & 255) + 127;
        return ((product + 1 + (product >> 8)) >> 8) << shift;
    };
    return channel(16) | channel(8) | channel(0);
}
}

struct DrawSurface {
    unsigned short page{};
#if ALPHA_PS1
    unsigned char blend{};
#else
    const Material* material{};
    ComponentReader components{};
#endif
};

struct DrawCommand {
    struct Point { short x{}, y{}; };
    struct TriangleUV {
        struct Texel { unsigned char u, v; };
        Texel corners[3]{};
        bool mapped{};
    };
    Point points[4]{};
    unsigned color{};
    unsigned char u{}, v{};
    unsigned short w{}, h{};
    DrawSurface surface{};
    TriangleUV mapping{};
#if !ALPHA_PS1 || ALPHA_SCENE_MIXED
    enum class Layer : unsigned char {
        Default, Projected, Canvas,
#if !ALPHA_PS1
        // Screen coordinates of the UI::Canvas window supplied by surface.components.
        Window,
#endif
    };
    Layer layer{};
#endif
    bool textured() const noexcept { return w != 0; }
};

#if !ALPHA_PS1
class FrameCapture;
struct MeshRenderer;
struct MeshTint;
struct CameraView;
struct RenderTexture;
struct RenderMask;
namespace Levels {
struct Primitive3D;
struct PrimitiveMaterial;
}
struct Camera3D;
struct Drawable;
struct GraphicsProfile;
struct RenderLayer;
struct VertexAttributes;

struct RenderObject {
    std::uint64_t id;
    const Transform* transform;
    ComponentReader components;
    std::tuple<const Rectangle*, const MeshRenderer*, const Camera3D*, const Drawable*,
               const GraphicsProfile*, const RenderLayer*, const Material*, const VertexAttributes*, const MeshTint*,
               const CameraView*, const RenderMask*, const RenderTexture*, const Levels::Primitive3D*,
               const Levels::PrimitiveMaterial*> inputs;

    template<class T> const T* get() const noexcept { return std::get<const T*>(inputs); }
};
#endif

struct RenderFrame {
    TexturePage atlas;
    const DrawCommand* commands;
    unsigned count;
    std::uint32_t window{};
    const TexturePage* pages{};
    unsigned pageCount{};
#if ALPHA_PS1
    struct DrawOrder {
        unsigned canvas{}, scene{}, end{};
        constexpr bool valid(unsigned count) const noexcept {
            return canvas <= scene && scene <= end && end <= count;
        }
        constexpr unsigned index(unsigned i) const noexcept {
            if (i < canvas || i >= end) return i;
            const unsigned offset = i - canvas;
            return offset < end - scene ? scene + offset : i - (end - scene);
        }
    } order{};
    const DrawCommand& command(unsigned i) const noexcept { return commands[order.index(i)]; }
#else
    // Optional frame metadata travels through the ordinary retained object
    // list. Existing modules see an empty object and keep the same frame ABI.
    struct SplitViews {
        static constexpr auto type = "Alpha.RenderFrame.SplitViews.v1";
        struct View {
            int x{}, y{};
            unsigned width{}, height{};
            std::uint64_t camera{};
            bool operator==(const View&) const = default;
        } views[2];
        unsigned canvasWidth{}, canvasHeight{};
        RenderObject descriptor() const {
            static constexpr Transform identity{};
            return {0, &identity, {this, [](const void* self, const char* name) noexcept -> ComponentView {
                return std::strcmp(name, type) == 0 ? ComponentView{self} : ComponentView{};
            }}, {}};
        }
    };
    const RenderObject* objects{};
    unsigned objectCount{};
    const SplitViews* splitScreen() const noexcept {
        if (!objects) return nullptr;
        for (unsigned i = 0; i < objectCount; ++i) {
            if (objects[i].id) continue;
            const auto& reader = objects[i].components;
            if (!reader.find) continue;
            const auto* p = static_cast<const SplitViews*>(reader.find(reader.context, SplitViews::type).instance);
            if (p && p->canvasWidth && p->canvasHeight && p->views[0].width && p->views[0].height &&
                p->views[1].width && p->views[1].height) return p;
        }
        return nullptr;
    }
    std::shared_ptr<const void> styles{};
    std::span<const std::shared_ptr<const void>> retained{};
    struct MeshViewport {
        float scale{1}, x{}, y{};
        static MeshViewport fit(float x, float y, float w, float h, float width, float height) {
            if (w <= 0 || h <= 0 || width <= 0 || height <= 0) return {};
            return {h / height, (2 * x + w - width) / height, (2 * y + h - height) / height};
        }
        bool operator==(const MeshViewport&) const = default;
    } meshViewport{};
    FrameCapture* capture{};
#endif
    const TexturePage* texture(unsigned index) const noexcept {
        if (!index) return &atlas;
        return pages && index <= pageCount ? &pages[index - 1] : nullptr;
    }
};

}
