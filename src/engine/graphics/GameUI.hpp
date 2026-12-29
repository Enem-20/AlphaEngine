#pragma once

#include <Alpha/Engine/FixedUI.hpp>
#include <Alpha/Engine/WidgetNames.hpp>
#include <Alpha/Engine/detail/ObjectCreations.hpp>
#include <Alpha/Engine/GameScene.hpp>
#include <Alpha/Engine/GameLimits.hpp>
#include <Alpha/Engine/GameFrame.hpp>
#if ALPHA_PACKED_GAME
#include <Alpha/Engine/GameInput.hpp>
#include <Alpha/Engine/GameMaterials.hpp>
#endif

namespace Alpha::Engine::UI {

using Label = FixedText;
using Icon = FixedImage;

struct PanelPainter {
    GameFrame& frame;
    int x{}, y{};

    bool operator()(int left, int top, int w, int h, unsigned rgb) const {
        return frame.fill(x+left, y+top, w, h, rgb);
    }

#if !ALPHA_PS1
    const Brush* last{};
    const Material* style{};

    bool paint(const Brush& brush, Pixels area, Pixels crop, unsigned rgba) {
        if (crop.empty()) return true;
        const bool full = area.x == crop.x && area.y == crop.y &&
                          area.width == crop.width && area.height == crop.height && (rgba & 255) == 255;
        if (!full || last != &brush) {
            Material m;
            m.source = brush.material;
            if (!full) {
                m.a = float(rgba & 255) / 255;
                m.offsetU = float(crop.x - area.x) / area.width;
                m.offsetV = float(crop.y - area.y) / area.height;
                m.scaleU = float(crop.width) / area.width;
                m.scaleV = float(crop.height) / area.height;
            }
            style = frame.style(static_cast<Material&&>(m));
            last = full ? &brush : nullptr;
        }
        return frame.fill(x+crop.x, y+crop.y, crop.width, crop.height, rgba >> 8, {.material=style});
    }
#endif
};

class GameCanvas {
    friend class WidgetStorage;
    friend class WidgetTree;
    using Storage = detail::GameScenePolicy<GameLimits::widgets, GameLimits::dynamic, Icon, Label, Brush, Group, Separator, Row, Grid, Flow>;
    using Page = BasicScene<Storage, Canvas, RectTransform, Icon, Label, Button, ProgressBar, Slider, Brush, Group, Separator, Row, Grid, Flow>;
    using Position = std::conditional_t<Page::capacity <= 256, unsigned char, unsigned>;
    struct Handles {
        detail::GameBuffer<unsigned, GameLimits::dynamic ? 0 : GameLimits::widgets> ids;
        unsigned count{};
        Handles* next{};
        void* context{};
        void (*changed)(void*){};
        std::unique_ptr<WidgetNames> names;
        void (*removing)(GameCanvas&, Handles&){};
        bool custom{}, accessed{};
        bool published() const { return names && !names->screen().empty(); }
    };
    using Creations = detail::ObjectCreations<unsigned, GameLimits::dynamic ? 0 : GameLimits::widgets>;
    Creations creations_;
#if ALPHA_EDITOR && !ALPHA_PS1
    friend class LiveWidgets;
#endif
    Handles* trees_{};
    struct Entry {
        Position position;
        bool removed{}, custom{};
#if ALPHA_EDITOR && !ALPHA_PS1
        bool locked{};
#endif
        Entry() noexcept : position{} {}
    };
    detail::GameBuffer<Entry, GameLimits::dynamic ? 0 : GameLimits::widgets> positions_;
    Position& position(unsigned id) { return positions_[Page::slot(id)].position; }
    Page page_;
    Handles* screen(std::string_view name) {
        if (!name.empty())
            for (auto* tree = trees_; tree; tree = tree->next)
                if (tree->published() && tree->names->screen() == name && writable(*tree)) return tree;
        return nullptr;
    }
    Handles* owner(unsigned id) {
        if (!findObject(id)) return nullptr;
        const auto i = position(id);
        for (auto* tree = trees_; tree; tree = tree->next)
            if (i < tree->count && tree->ids[i] == id) return tree;
        return nullptr;
    }
    void disconnect(Handles& host, auto&& removed) {
        if (!host.published()) return;
        for (auto* guest = trees_; guest; guest = guest->next) {
            if (guest == &host) continue;
            for (unsigned i = 0; i < guest->count; ++i) {
                auto* rect = page_.findObject(guest->ids[i])->getComponent<RectTransform>();
                if (!rect || !rect->parent || rect->parent > ~0u) continue;
                const auto id = unsigned(rect->parent);
                if (!page_.findObject(id)) continue;
                const auto at = position(id);
                if (at < host.count && host.ids[at] == id && removed(id)) rect->parent = 0;
            }
        }
    }
    bool acceptsParent(const Handles& tree, unsigned child, decltype(RectTransform::parent) parent) {
        if (parent > ~0u) return false;
        if (parent) {
            auto* target = owner(unsigned(parent));
            if (!target || (target != &tree && !target->published())) return false;
        }
        for (unsigned left = size(); parent; --left) {
            if (!left || child == parent || parent > ~0u) return false;
            auto* object = findObject(unsigned(parent));
            if (!object) return false;
            const auto* rect = object->getComponent<RectTransform>();
            if (!rect) return object->getComponent<Canvas>() != nullptr;
            parent = rect->parent;
        }
        return true;
    }
    void removeBranch(Handles& tree, unsigned first) noexcept {
        auto entry = [&](unsigned i) -> Entry& { return positions_[Page::slot(tree.ids[i])]; };
        entry(first).removed = true;
        bool changed;
        do {
            changed = false;
            for (unsigned i = 0; i < tree.count; ++i) {
                if (entry(i).removed) continue;
                auto* rect = page_.findObject(tree.ids[i])->getComponent<RectTransform>();
                if (!rect || !rect->parent || rect->parent > ~0u) continue;
                const auto parent = unsigned(rect->parent);
                if (!page_.findObject(parent)) continue;
                const unsigned index = position(parent);
                if (index < tree.count && tree.ids[index] == parent && entry(index).removed)
                    changed = entry(i).removed = true;
            }
        } while (changed);
        if (tree.removing) tree.removing(*this, tree);
        unsigned keep{};
        for (unsigned i = 0; i < tree.count; ++i) {
            const auto id = tree.ids[i];
            if (entry(i).removed) {
                entry(i).removed = false;
                (void)page_.destroyObject(*page_.findObject(id));
            } else {
                position(id) = keep;
                tree.ids[keep++] = id;
            }
        }
        tree.count = keep;
        if (tree.changed) tree.changed(tree.context);
    }
    void attach(Handles& tree) {
        tree.next = trees_;
        trees_ = &tree;
    }

    void release(Handles& tree) {
        disconnect(tree, [](unsigned) { return true; });
        tree.names.reset();
        tree.removing = nullptr;
        while (tree.count) {
            if (auto* object = page_.findObject(tree.ids[--tree.count]))
                (void)page_.destroyObject(*object);
        }
    }

    void detach(Handles& tree) {
        release(tree);
        auto** link = &trees_;
        while (*link != &tree) link = &(*link)->next;
        *link = tree.next;
    }

    bool writable(const Handles& tree) const {
        return !tree.count || !creations_.hidden(tree.ids[0]);
    }

    bool canResize(const Handles& tree) const {
#if ALPHA_EDITOR && !ALPHA_PS1
        if (tree.count && positions_[Page::slot(tree.ids[0])].locked) return false;
#endif
        return writable(tree);
    }

    Pixels viewport_{};
    FixedUI<GameLimits::dynamic ? 0 : GameLimits::widgets> layout_;
public:
    using Object = Page::Object;
    static constexpr bool anyType(auto&& match) { return Page::anyType(match); }
    static constexpr void eachType(auto&& visit) { Page::eachType(visit); }

    explicit GameCanvas(WindowId window = 1) : layout_(window) {}
private:
    Object* lookup(std::string_view screenName, std::string_view key, bool editable) {
        auto* tree = screen(screenName);
        if (!tree || !tree->count) return nullptr;
        const auto id = key.empty() ? tree->ids[0] : tree->names->lookup(key);
        if (id && editable && tree->custom) tree->accessed = true;
        return id ? findObject(id) : nullptr;
    }
public:
    Object* widget(std::string_view screenName, std::string_view key = {}) {
        return lookup(screenName, key, true);
    }
    bool reparent(unsigned child, unsigned parent) {
        auto* source = owner(child);
        if (!source || !acceptsParent(*source, child, parent)) return false;
        auto* object = findObject(child);
        auto* rect = object->getComponent<RectTransform>();
        if (!rect && object->getComponent<Canvas>())
            rect = object->addComponent(RectTransform{.width=0, .height=0, .relativeWidth=1, .relativeHeight=1});
        if (!rect) return false;
        rect->parent = parent;
        return true;
    }
    [[nodiscard]] Object* createObject() noexcept {
        if (!positions_.ensure(page_.size() + 1)) return nullptr;
        auto* object = creations_.create(*this, [&] { return page_.createObject(); });
        if (object) positions_[Page::slot(object->id())].custom = false;
        return object;
    }
    void requestFocus(std::uint32_t id) { layout_.requestFocus(id); }
    using Journal = Creations::Journal;
    Status withRollback(Journal& journal, auto&& action) {
        const auto previous = viewport_;
        auto result = creations_.run(*this, action, {&journal, &journal, [](const void* owner, unsigned id) {
            return !static_cast<const Journal*>(owner)->contains(id);
        }});
        if (!result) viewport_ = previous;
        return result;
    }
    Status destroyObject(unsigned id) {
        auto* object = findObject(id);
        if (!object || !destroyObject(*object)) return fail("Unknown widget");
        return {};
    }
    [[nodiscard]] bool destroyObject(Object& object) noexcept {
        const auto id = object.id();
        if (findObject(id) != &object) return false;
#if ALPHA_EDITOR && !ALPHA_PS1
        if (positions_[Page::slot(id)].locked) return false;
#endif
        const unsigned i = position(id);
        for (auto* tree = trees_; tree; tree = tree->next) {
            if (i >= tree->count || tree->ids[i] != id) continue;
            removeBranch(*tree, i);
            return true;
        }
        return page_.destroyObject(object);
    }
    Object* findObject(unsigned id) noexcept { return creations_.hidden(id) ? nullptr : page_.findObject(id); }
    const Object* findObject(unsigned id) const noexcept { return creations_.hidden(id) ? nullptr : page_.findObject(id); }
    void setViewport(Pixels bounds) noexcept { viewport_ = bounds; }
    Pixels viewport() const noexcept { return viewport_; }
    unsigned size() const noexcept { return page_.size(); }
    std::uint32_t focus() const noexcept { return layout_.focus(); }

    template<class Painter, class Texture = decltype(nullptr)>
    [[nodiscard]] Status frame(int width, int height, Navigation keys, Painter&& painter, Texture&& texture = nullptr) {
        if (creations_.active()) return fail("Cannot draw during widget activation");
        unsigned painted{};
        for (auto* tree = trees_; tree; tree = tree->next) {
            if (tree->custom) painted += tree->count;
            if (!tree->names || !tree->names->sync) continue;
            if (auto status = tree->names->sync(tree->context, *tree->names); !status) return status;
        }
        if (painted && painted == size()) return {};
        auto custom = [&](unsigned id) { return painted && positions_[Page::slot(id)].custom; };
#if !ALPHA_PS1
        if constexpr (std::is_same_v<std::remove_cvref_t<Painter>, GameFrame>) {
            return painter.batch([&] {
                return layout_.frame(page_, width, height, keys, PanelPainter{painter}, texture, custom);
            });
        } else
#endif
        if constexpr (requires { painter.fill(0, 0, 1, 1, 0u); }) {
            auto fill = [&](int x, int y, int w, int h, unsigned rgb) { return painter.fill(x, y, w, h, rgb); };
            auto draw = [&] { return layout_.frame(page_, width, height, keys, fill, texture, custom); };
            if constexpr (requires { painter.batch(draw); }) return painter.batch(draw);
            else return draw();
        } else {
            return layout_.frame(page_, width, height, keys, painter, texture, custom);
        }
    }
};

#if ALPHA_PACKED_GAME
class SceneUI {
    FixedUI<GameLimits::dynamic ? 0 : GameLimits::widgets, Image, Text> layout_;

    static bool image(const char* name, Pixels area, Pixels crop, unsigned color, GameFrame& frame, auto& resources) {
        return bool(GameMaterials::resolve(name, [&]<class T>(const char* path) -> Status {
            auto texture = resources.template load<T>(path);
            if (!texture) return fail(texture.error());
            const auto page = (*texture)->texture();
            auto slot = frame.bind(page);
            if (!slot) return fail(slot.error());
            auto region = [](unsigned extent, unsigned size, unsigned offset, unsigned span,
                             unsigned char& start, unsigned short& length) {
                const unsigned first = offset * size / extent;
                const unsigned last = ((offset + span) * size + extent - 1) / extent;
                start = static_cast<unsigned char>(first);
                length = static_cast<unsigned short>(last - first);
            };
            Sprite uv;
            region(area.width, page.width, crop.x - area.x, crop.width, uv.u, uv.w);
            region(area.height, page.height, crop.y - area.y, crop.height, uv.v, uv.h);
            const Transform transform{.position={crop.x + .5f * crop.width, crop.y + .5f * crop.height, 0}};
            if (!frame.drawQuad(transform, crop.width, crop.height, detail::modulate(color, (*texture)->tint()),
                                uv, {.page=*slot})) return fail("UI: invalid image dimensions");
            return {};
        }));
    }

public:
    [[nodiscard]] Status frame(auto& scene, unsigned width, unsigned height, GameInput keys,
                               GameFrame& frame, auto&& resources) {
        if constexpr (requires { scene.template has<RectTransform>(); }) {
            if (!scene.template has<RectTransform>() && !scene.template has<Canvas>()) return {};
        }
        const Navigation navigation{keys.down(GameButton::Up),
            keys.down(GameButton::Down) || keys.down(GameButton::Select),
            keys.down(GameButton::Left), keys.down(GameButton::Right),
            keys.down(GameButton::Cross) || keys.down(GameButton::Start),
            keys.held(GameButton::Cross) || keys.held(GameButton::Start)};
        auto fill = [&](int x, int y, int w, int h, unsigned rgb) { return frame.fill(x, y, w, h, rgb); };
        auto draw = [&](const char* path, Pixels area, Pixels crop, unsigned rgb) {
            return image(path, area, crop, rgb, frame, resources);
        };
        return frame.batch([&] { return layout_.frame(scene, width, height, navigation, fill, draw); });
    }
};
#endif

}
