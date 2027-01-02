#pragma once

#include <Alpha/Engine/Game.hpp>
#include <Alpha/Engine/Display2D.hpp>
#include <Alpha/Engine/Point2D.hpp>
#if ALPHA_PS1
#include <bit>
#include <Alpha/Engine/FixedAtlas.hpp>
#include <Alpha/Engine/detail/CompactAtlas.hpp>
#include <Alpha/Engine/GameMaterial.hpp>
#else
#include <Alpha/Engine/WidgetCanvas.hpp>
#include <optional>
#endif

namespace Alpha::Engine {
class SpriteBatch2D {
    using Area = UI::WidgetArea;
    GameFrame* frame_{};
#if ALPHA_PS1
    using Atlas = FixedAtlas<3, detail::CompactAtlas>;
    Area viewport_{};
    Atlas atlas_;
    Atlas::Region regions_[GameMaterials::count + 1]{};
    unsigned short pages_[3]{};
#else
    std::optional<UI::WidgetCanvas> canvas_;
    Runtime* runtime_{};
#endif

  public:
    struct Placement {
        int l{}, t{}, r{}, b{};
        void prepare(Point2D centre, float width, float height, float unit) {
            float k = unit * 256;
            l = int((centre.x - width * .5f) * k);
            r = int((centre.x + width * .5f) * k);
            t = int((-centre.y - height * .5f) * k);
            b = int((-centre.y + height * .5f) * k);
        }
        Area project(int originX, int originY) const {
            int x = (originX + l) >> 8, y = (originY + t) >> 8;
            return {x, y, ((originX + r) >> 8) - x, ((originY + b) >> 8) - y};
        }
    };
    struct Crop { int x{}, y{}, w{}, h{}, cellWidth{}, cellHeight{}; };
    // Resolve an asset once per binding. The packed target needs just the
    // catalog index, while live scenes borrow the component until a rebind.
    class MaterialBinding {
#if ALPHA_PS1
        static constexpr unsigned missing = ~0u;
        unsigned index_;
      public:
        explicit MaterialBinding(const Material* source)
            : index_(source ? GameMaterials::index(source->sourceRef().path.c_str()) : missing) {}
        bool present() const { return index_ != missing; }
        unsigned index() const { return index_; }
#else
        const Material* source_;
      public:
        explicit MaterialBinding(const Material* source) : source_(source) {}
        bool present() const { return source_ != nullptr; }
        const Material* source() const { return source_; }
#endif
    };

    static MaterialBinding material(const GameObject* object) {
        return MaterialBinding{object ? object->getComponent<Material>() : nullptr};
    }
    struct Image {
#if ALPHA_PS1
        Atlas::Region region{};
        explicit operator bool() const { return region.area.w != 0; }
#else
        const Material* source{};
        explicit operator bool() const { return source != nullptr; }
#endif
    };
    class Loader {
#if ALPHA_PS1
        GameAssets assets_;
        Result<AtlasRegion> readMaterial(Atlas& atlas, const char* path, detail::CompactAtlas::Image** slot) {
            if (!assets_.isOpen()) {
                if (auto result = open(); !result) return fail(result.error());
            }
            auto stream = assets_.stream(path);
            if (!stream) return fail(stream.error());
            auto image = detail::MaterialSource::open(*stream);
            if (!image) return fail(image.error());
            return atlas.insert(*image, slot);
        }
        Status loadMaterial(Atlas& atlas, AtlasRegion& region, unsigned index, const char* path) {
            static detail::CompactAtlas::Image* cache[GameMaterials::count + 1]{};
            auto& slot = cache[index];
            auto insert = [&] {
                return slot ? atlas.insert(detail::CompactAtlas::Resident{*slot}) : readMaterial(atlas, path, &slot);
            };
            auto added = insert();
            if (!added && assets_.discardReadBuffer()) added = insert();
            if (!added) return fail(added.error());
            region = *added;
            return {};
        }
#endif
      public:
        Status open() {
#if ALPHA_PS1
            return assets_.openBuffered();
#else
            return {};
#endif
        }
#if ALPHA_PS1
        // The CD/atlas setup path is only needed when a sprite first appears.
        [[gnu::cold]]
#endif
        Status load(SpriteBatch2D& batch, MaterialBinding binding, Image& image) {
            if (!binding.present()) return fail("Sprite material missing");
#if ALPHA_PS1
            const auto index = binding.index();
            if (!index) return fail("Sprite material not packed");
            auto& region = batch.regions_[index];
            if (!region.area.w) {
                auto* path = GameMaterials::texturePath(index);
                if (!path) return fail("Unknown material texture");
                if (auto s = loadMaterial(batch.atlas_, region, index, path); !s) return s;
            }
            image.region = region;
#else
            image.source = binding.source();
#endif
            return {};
        }
    };
#if ALPHA_PS1
  private:
    [[gnu::noinline]] Status loadRegion(MaterialBinding binding, Image& image) {
        Loader loader;
        return loader.load(*this, binding, image);
    }
  public:
#endif
    Status refresh(Image& image, MaterialBinding binding) {
#if ALPHA_PS1
        image = {};
        if (!binding.present()) return {};
        const auto index = binding.index();
        if (index && regions_[index].area.w) image.region = regions_[index];
        else return loadRegion(binding, image);
#else
        image.source = binding.source();
#endif
        return {};
    }
#if ALPHA_PS1
    auto& atlas() { return atlas_; }
    unsigned short page(unsigned index) const { return pages_[index]; }
#endif
    GameFrame& frame() const { return *frame_; }
    Status begin(GameFrame& frame, Area viewport, unsigned background) {
        frame_ = &frame;
#if ALPHA_PS1
        viewport_ = viewport;
        for (unsigned i = 0; i < atlas_.size(); ++i) {
            auto bound = frame.bind(atlas_.page(i));
            if (!bound) return fail(bound.error());
            pages_[i] = *bound;
        }
        if (background && !frame.fill(viewport.x, viewport.y, viewport.w, viewport.h, background))
            return fail("Cannot clear sprite viewport");
#else
        runtime_ = nullptr;
        static const UI::BitmapFont empty;
        canvas_.emplace(frame, viewport, empty);
        canvas_->box(viewport, background);
#endif
        return {};
    }
    Status begin(Runtime& runtime, Area viewport, unsigned background) {
        auto status = begin(runtime.draw(), viewport, background);
#if !ALPHA_PS1
        if (status) runtime_ = &runtime;
#endif
        return status;
    }
#if !ALPHA_PS1
    const Runtime* shaderRuntime() const { return runtime_; }
    auto* jobs() const { return runtime_ ? &runtime_->jobs() : nullptr; }
#endif
    bool draw(Image image, Area r, unsigned color, int frame = 0, unsigned columns = 1,
              bool flipX = false, bool flipY = false, float alpha = 1, Crop crop = {0,0,0,0,0,0}) {
        if (r.w <= 0 || r.h <= 0) return true;
#if ALPHA_PS1
        const auto opacity = std::bit_cast<unsigned>(alpha);
        if (!opacity || (opacity >> 31)) return true;
#else
        if (alpha <= 0) return true;
#endif
        if (!image || !columns || unsigned(frame) >= columns) return false;
#if ALPHA_PS1
        auto uv = image.region.area;
        unsigned width = columns == 1 ? uv.w : uv.w / columns;
        unsigned left = uv.u + width * frame, top = uv.v;
        if (crop.w) {
            if (crop.x < 0 || crop.y < 0 || crop.w < 1 || crop.h < 1 ||
                unsigned(crop.x + crop.w) > width || crop.y + crop.h > uv.h) return false;
            left += crop.x;
            top += crop.y;
            width = crop.w;
            uv.h = crop.h;
        }
        auto outside = [](int a, int size, int b, int extent) {
            return a < b ? unsigned(b) - unsigned(a) >= unsigned(size)
                         : unsigned(a) - unsigned(b) >= unsigned(extent);
        };
        if (outside(r.x, r.w, viewport_.x, viewport_.w) || outside(r.y, r.h, viewport_.y, viewport_.h)) return true;
        short l = short(r.x), t = short(r.y), right = short(r.x + r.w), bottom = short(r.y + r.h);
        if (flipX) std::swap(l, right);
        if (flipY) std::swap(t, bottom);
        if (opacity < 0x3f800000u) color = detail::modulate(color, unsigned(255 * alpha) * 0x010101);
        return frame_->submitScreenQuad({l, t}, {right, bottom}, color,
            {static_cast<unsigned char>(left), static_cast<unsigned char>(top), static_cast<unsigned short>(width), uv.h},
            {pages_[image.region.page]});
#else
        auto* material = image.source;
        if (alpha < 1) {
            Material faded = *material;
            faded.a *= alpha;
            material = frame_->style(std::move(faded));
        }
        float u = float(frame), v = 0, du = 1, dv = 1;
        if (crop.w) {
            if (crop.cellWidth <= 0 || crop.cellHeight <= 0) return false;
            u += float(crop.x) / crop.cellWidth;
            v = float(crop.y) / crop.cellHeight;
            du = float(crop.w) / crop.cellWidth;
            dv = float(crop.h) / crop.cellHeight;
        }
        canvas_->sprite(r, color, material, u + (flipX ? du : 0), v + (flipY ? dv : 0),
                        flipX ? -du : du, flipY ? -dv : dv);
        return canvas_->ok;
#endif
    }
#if !ALPHA_PS1
    auto& canvas() { return *canvas_; }
#endif
};
}
