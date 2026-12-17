#include "Font.hpp"
#include <Alpha/Engine/UI.hpp>
#include <algorithm>
#include <cmath>
#include <optional>
#include <tuple>

namespace Alpha::Engine::UI {
namespace {

using Id = std::uint64_t;

struct Area {
    float x{}, y{}, width{}, height{};
    bool operator==(const Area&) const = default;
    bool contains(float px, float py) const {
        return px >= x && py >= y && px < x + width && py < y + height;
    }
    Area intersect(const Area& other) const {
        const float left = std::max(x, other.x), top = std::max(y, other.y);
        return {left, top, std::min(x + width, other.x + other.width) - left,
                         std::min(y + height, other.y + other.height) - top};
    }
    bool valid() const {
        return std::isfinite(x) && std::isfinite(y) && std::isfinite(x + width) && std::isfinite(y + height);
    }
};

struct Box {
    Area area, clip;
    float scale = 1;
    WindowId window{};
    int canvasOrder{};
    std::int64_t order{};
    std::size_t depth{};
};

struct Node {
    Id id;
    const Canvas* canvas;
    const RectTransform* rect;
    const Image* image;
    const Text* text;
    Button* button;
    const ProgressBar* bar;
    Slider* slider;
    bool active;
    Box box{};
    enum { New, Visiting, Done } state = New;
};

struct alignas(64) Shard {
    std::vector<Node> nodes;
};

struct Components {
    Object& object;
    std::size_t remaining = object.components.typeAt ? object.components.count : SIZE_MAX;

    template<class T> T* get() {
        if (!remaining) return nullptr;
        auto* value = object.get<T>();
        if (value) --remaining;
        return value;
    }
};

struct LayoutKey {
    Id id;
    std::optional<Canvas> canvas;
    std::optional<RectTransform> rect;

    explicit LayoutKey(const Node& n) : id(n.id) {
        if (n.canvas) canvas = *n.canvas;
        if (n.rect) rect = *n.rect;
    }
    bool matches(const Node& n) const {
        auto settings = [](const Canvas& c) {
            return std::tie(c.window, c.referenceWidth, c.referenceHeight, c.order, c.visible);
        };
        auto bounds = [](const RectTransform& r) {
            return std::tie(r.parent, r.anchorX, r.anchorY, r.pivotX, r.pivotY, r.x, r.y,
                            r.width, r.height, r.relativeWidth, r.relativeHeight,
                            r.clipChildren, r.order, r.visible);
        };
        return id == n.id && bool(canvas) == bool(n.canvas) && bool(rect) == bool(n.rect) &&
               (!canvas || settings(*canvas) == settings(*n.canvas)) &&
               (!rect || bounds(*rect) == bounds(*n.rect));
    }
};

struct Caption {
    std::uint64_t revision{};
    Text label;
    std::vector<OverlayQuad> glyphs;
};

struct Input {
    PointerState mouse{};
    Id capture{}, focus{}, hovered{};
    bool focused{}, used{};
    std::vector<Node*> controls;
};

class Interface {
    const Host& host;
    std::vector<Shard> shards;
    std::vector<Node*> nodes, stack;
    std::map<WindowId, Input> inputs;
    std::map<WindowId, Box> viewports;
    std::vector<LayoutKey> layoutKeys;
    std::vector<std::size_t> order;
    std::vector<Box> boxes;
    std::vector<Caption> captions;
    std::uint64_t sceneRevision{};
    std::vector<OverlayQuad> quads;
    Fonts fonts;

    Box viewport(WindowId id) {
        auto window = id ? host.windows().get(id) : host.windows().main();
        if (!window) return {};
        auto& input = inputs[window->id()];
        if (!input.used) {
            input.used = true;
            input.focused = window->isFocused();
            input.mouse = window->pointer().value_or(PointerState{});
            if (input.mouse.drawableWidth <= 0 || input.mouse.drawableHeight <= 0) {
                input.mouse.drawableWidth = static_cast<int>(window->width().value_or(0));
                input.mouse.drawableHeight = static_cast<int>(window->height().value_or(0));
            }
        }
        Area area{0, 0, float(input.mouse.drawableWidth), float(input.mouse.drawableHeight)};
        if (area.width <= 0 || area.height <= 0) return {};
        return {area, area, 1, window->id()};
    }

    Box root(const Canvas& canvas) {
        if (!canvas.visible) return {};
        auto [it, inserted] = viewports.try_emplace(canvas.window);
        if (inserted) it->second = viewport(canvas.window);
        auto box = it->second;
        box.canvasOrder = canvas.order;
        if (canvas.referenceWidth > 0 && canvas.referenceHeight > 0)
            box.scale = std::min(box.area.width / canvas.referenceWidth, box.area.height / canvas.referenceHeight);
        return box;
    }

    Status layout(Node& start) {
        Node* current = &start;
        stack.clear();
        Box parent;
        while (current && current->state == Node::New) {
            current->state = Node::Visiting;
            stack.push_back(current);
            if (current->canvas) {
                parent = root(*current->canvas);
                current = nullptr;
            } else if (!current->rect->parent) {
                parent = root({});
                current = nullptr;
            } else {
                const auto id = current->rect->parent;
                auto it = std::ranges::lower_bound(nodes, id, {}, &Node::id);
                current = it != nodes.end() && (*it)->id == id ? *it : nullptr;
            }
        }
        if (current) {
            if (current->state == Node::Visiting) return fail("UI: cyclic RectTransform parent chain");
            parent = current->box;
            if (current->rect && current->rect->clipChildren)
                parent.clip = parent.clip.intersect(parent.area);
        }
        while (!stack.empty()) {
            auto& n = *stack.back();
            stack.pop_back();
            if (parent.window && n.rect) {
                const auto& r = *n.rect;
                const float width = r.width * parent.scale + r.relativeWidth * parent.area.width;
                const float height = r.height * parent.scale + r.relativeHeight * parent.area.height;
                parent.area = {parent.area.x + parent.area.width * r.anchorX + r.x * parent.scale - width * r.pivotX,
                               parent.area.y + parent.area.height * r.anchorY + r.y * parent.scale - height * r.pivotY,
                               width, height};
                if (!parent.area.valid()) return fail("UI: non-finite rectangle");
                if (!r.visible) parent.window = 0;
                parent.order += r.order;
                ++parent.depth;
            }
            n.box = parent;
            n.state = Node::Done;
            if (n.rect && n.rect->clipChildren) parent.clip = parent.clip.intersect(parent.area);
        }
        return {};
    }

    Status arrange() {
        const bool unchanged = std::ranges::equal(layoutKeys, nodes,
            [](const LayoutKey& key, const Node* node) { return key.matches(*node); });
        if (unchanged) {
            bool resized = false;
            for (const auto& [id, old] : viewports) {
                const auto box = viewport(id);
                resized |= old.window != box.window || old.area.width != box.area.width ||
                           old.area.height != box.area.height;
            }
            if (!resized) return {};
        }
        layoutKeys.clear();
        order.clear();
        viewports.clear();
        for (auto* node : nodes) {
            if (node->state != Node::New) continue;
            if (auto status = layout(*node); !status) {
                viewports.clear();
                boxes.clear();
                captions.clear();
                return status;
            }
        }
        for (std::size_t i = 0; i < nodes.size(); ++i) {
            layoutKeys.emplace_back(*nodes[i]);
            const auto& box = nodes[i]->box;
            const auto part = box.area.intersect(box.clip);
            if (box.window && part.width > 0 && part.height > 0) order.push_back(i);
        }
        std::ranges::sort(order, {}, [&](std::size_t index) {
            const auto& b = nodes[index]->box;
            return std::tuple{b.window, b.canvasOrder, b.order, b.depth, index};
        });
        boxes.resize(order.size());
        captions.resize(order.size());
        for (std::size_t i = 0; i < order.size(); ++i) {
            const auto& old = boxes[i];
            const auto& box = nodes[order[i]]->box;
            if (old.window != box.window || old.scale != box.scale || old.area != box.area || old.clip != box.clip)
                captions[i].revision = 0;
            boxes[i] = box;
        }
        return {};
    }

    void interact(WindowId id, Input& input) {
        auto& list = input.controls;
        if (list.empty()) { input.capture = input.focus = 0; return; }
        auto window = host.windows().get(id);
        if (!window) return;
        const auto& m = input.mouse;
        auto find = [&](Id target) { return std::ranges::find(list, target, &Node::id); };
        if (!input.focused || (input.capture && find(input.capture) == list.end())) input.capture = 0;
        if (input.focus && find(input.focus) == list.end()) input.focus = 0;
        auto hit = [&](float x, float y, bool inside) -> Id {
            if (!inside) return 0;
            for (auto it = list.rbegin(); it != list.rend(); ++it) {
                const auto& box = (*it)->box;
                if (box.area.intersect(box.clip).contains(x, y)) return (*it)->id;
            }
            return 0;
        };
        input.hovered = hit(m.x, m.y, m.inside);
        auto drag = [&](float x) {
            if (!input.capture) return;
            auto* n = *find(input.capture);
            if (n->slider) n->slider->value = (x - n->box.area.x) / n->box.area.width;
        };
        Id clicked{};
        auto release = [&] {
            drag(m.hasEdgePositions ? m.releaseX : m.x);
            auto target = m.hasEdgePositions ? hit(m.releaseX, m.releaseY, m.releaseInside) : input.hovered;
            if (target == input.capture) clicked = target;
            input.capture = 0;
        };
        if (m.released && m.down) release();
        if (input.focused && m.pressed)
            input.capture = input.focus = m.hasEdgePositions ? hit(m.pressX, m.pressY, m.pressInside) : input.hovered;
        if (m.released && !m.down) release();
        if (m.down) drag(m.x);
        else input.capture = 0;
        auto key = [&](int k) { return input.focused && window->isKeyPressed(k); };
        const bool tab = key(43), back = key(82) ||
            (tab && (window->isKeyDown(225) || window->isKeyDown(229)));
        const bool activate = key(40) || key(44) || key(88);
        if (back || tab || key(81)) {
            auto item = find(input.focus);
            if (back) {
                if (item == list.begin()) item = list.end();
                --item;
            } else if (item == list.end() || ++item == list.end()) item = list.begin();
            input.focus = (*item)->id;
        } else if (activate && !input.focus) input.focus = list.front()->id;
        for (auto* n : list) {
            if (n->slider) {
                auto& slider = *n->slider;
                if (input.focus == n->id)
                    slider.value += (int(key(79)) - int(key(80))) * slider.step;
                slider.value = std::clamp(slider.value, 0.f, 1.f);
                continue;
            }
            auto& b = *n->button;
            b.hovered = input.hovered == n->id;
            b.focused = input.focused && input.focus == n->id;
            b.pressed = input.capture == n->id && m.down;
            b.clicked = clicked == n->id || (b.focused && activate);
        }
    }

    static void clip(std::vector<OverlayQuad>& quads, std::size_t first, const Area& bounds) {
        std::size_t out = first;
        for (auto i = first; i < quads.size(); ++i) {
            auto q = quads[i];
            auto crop = Area{q.x, q.y, q.width, q.height}.intersect(bounds);
            if (crop.width <= 0 || crop.height <= 0) continue;
            q.u += (crop.x - q.x) * q.du / q.width;
            q.v += (crop.y - q.y) * q.dv / q.height;
            q.du *= crop.width / q.width;
            q.dv *= crop.height / q.height;
            q.x = crop.x;
            q.y = crop.y;
            q.width = crop.width;
            q.height = crop.height;
            quads[out++] = q;
        }
        quads.resize(out);
    }

    Status paint(const Node& n, Caption& caption, std::uint64_t epoch) {
        const auto& a = n.box.area;
        OverlayQuad quad{n.box.window, a.x, a.y, a.width, a.height};
        auto fill = [&](std::uint32_t color) {
            if ((color & 255) && quad.width > 0) {
                quad.color = color;
                quads.push_back(quad);
            }
        };
        const auto first = quads.size();
        if (n.image && !n.image->texture.empty()) quad.texture = n.image->texture.c_str();
        if (n.button) {
            const auto& b = *n.button;
            fill(!b.interactable ? b.disabled : b.pressed ? b.active :
                 b.hovered || b.focused ? b.highlight : b.normal);
        } else if (n.image) fill(n.image->color);
        quad.texture = nullptr;
        if (n.bar) {
            if (!std::isfinite(n.bar->value)) return fail("UI: invalid progress");
            fill(n.bar->track);
            quad.width *= std::clamp(n.bar->value, 0.f, 1.f);
            fill(n.bar->fill);
            quad.width = a.width;
        }
        if (n.slider) {
            const auto& slider = *n.slider;
            const auto& input = inputs.find(n.box.window)->second;
            const bool selected = slider.interactable && (input.hovered == n.id ||
                (input.focused && input.focus == n.id));
            const float value = std::clamp(slider.value, 0.f, 1.f);
            quad.height = a.height * .2f;
            quad.y = a.y + (a.height - quad.height) * .5f;
            fill(slider.track);
            quad.width = a.width * value;
            fill(slider.fill);
            quad.width = std::min(a.width, a.height * .38f);
            quad.height = a.height * (selected ? 1.f : .76f);
            quad.x = a.x + (a.width - quad.width) * value;
            quad.y = a.y + (a.height - quad.height) * .5f;
            fill(slider.interactable ? slider.handle : slider.track);
            quad = {n.box.window, a.x, a.y, a.width, a.height};
        }
        clip(quads, first, n.box.clip);
        if (!n.text || n.text->text.empty() || !(n.text->color & 255)) return {};
        const auto& t = *n.text;
        const auto& old = caption.label;
        if (!epoch || epoch != caption.revision || old.size != t.size || old.color != t.color ||
            old.text != t.text || old.align != t.align || old.font != t.font) {
            caption.revision = 0;
            caption.glyphs.clear();
            quad.color = t.color;
            if (auto status = fonts.draw(host, caption.glyphs, quad, t.font, t.text,
                                         t.size * n.box.scale, t.align); !status) return status;
            clip(caption.glyphs, 0, n.box.clip);
            caption.label = t;
            caption.revision = epoch;
        }
        quads.insert(quads.end(), caption.glyphs.begin(), caption.glyphs.end());
        return {};
    }

public:
    explicit Interface(const Host& h) : host(h), shards(std::max<std::size_t>(1, h.jobs.workerCount)) {}

    void collect(Object& object) {
        if (host.headless) return;
        Components components{object};
        const auto* rect = components.get<RectTransform>();
        const auto* canvas = rect ? nullptr : components.get<Canvas>();
        if (!rect && !canvas) return;
        const auto index = host.jobs.workerIndex();
        if (index >= shards.size()) {
            host.reportError(host.context, "Invalid UI worker index");
            return;
        }
        const auto* text = components.get<Text>();
        auto* button = components.get<Button>();
        if (rect) canvas = components.get<Canvas>();
        shards[index].nodes.push_back({object.id, canvas, rect, components.get<Image>(), text,
                                       button, components.get<ProgressBar>(), components.get<Slider>(), object.active});
    }

    Status frame() {
        quads.clear();
        nodes.clear();
        if (sceneRevision != host.sceneRevision) {
            inputs.clear();
            layoutKeys.clear();
            order.clear();
            boxes.clear();
            viewports.clear();
            captions.clear();
            sceneRevision = host.sceneRevision;
        }
        for (auto& shard : shards) {
            for (auto& node : shard.nodes) {
                if (auto* b = node.button) b->hovered = b->focused = b->pressed = b->clicked = false;
                if (node.active) nodes.push_back(&node);
            }
        }
        for (auto& [_, input] : inputs) {
            input.used = false;
            input.controls.clear();
        }
        if (!std::ranges::is_sorted(nodes, {}, &Node::id)) std::ranges::sort(nodes, {}, &Node::id);
        if (auto status = arrange(); !status) return status;
        std::erase_if(inputs, [](const auto& pair) { return !pair.second.used; });
        for (std::size_t i = 0; i < order.size(); ++i) {
            auto* node = nodes[order[i]];
            node->box = boxes[i];
            if (node->slider && node->button) return fail("UI: a control cannot be both a button and a slider");
            if (auto* s = node->slider; s && (!std::isfinite(s->value) || !std::isfinite(s->step) || s->step < 0))
                return fail("UI: invalid slider value or step");
            if ((node->button && node->button->interactable) || (node->slider && node->slider->interactable))
                inputs.find(node->box.window)->second.controls.push_back(node);
        }
        for (auto& [id, input] : inputs) interact(id, input);
        const auto epoch = host.resourceRevision();
        for (std::size_t i = 0; i < order.size(); ++i)
            if (auto status = paint(*nodes[order[i]], captions[i], epoch); !status) return status;
        if (!quads.empty()) host.submitOverlay(host.context, quads);
        return {};
    }

    void update() {
        auto status = frame();
        for (auto& shard : shards) shard.nodes.clear();
        if (!status) host.reportError(host.context, status.error().c_str());
    }
};

}
}

ALPHA_MODULE const Alpha::Engine::Module* alphaModule() noexcept {
    using namespace Alpha::Engine;
    static const Module module{
        .name = "AlphaUI",
        .create = [](const Host* host) noexcept -> void* { return new UI::Interface(*host); },
        .destroy = [](void* state) noexcept { delete static_cast<UI::Interface*>(state); },
        .phase = Phase::Layout,
        .update = [](void* state, float) noexcept { static_cast<UI::Interface*>(state)->update(); },
        .process = [](void* state, Object* object, float) noexcept {
            static_cast<UI::Interface*>(state)->collect(*object);
        }
    };
    return &module;
}
