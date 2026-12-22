#include "Painter.hpp"
#include <Alpha/Engine/UI.hpp>
#include <algorithm>
#include <cmath>
#include <optional>
#include <tuple>

namespace Alpha::Engine::UI {
namespace {
using namespace interaction;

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

class Interface {
    Windows windows;
    Painter painter;
    std::vector<Shard> shards;
    std::vector<Node*> nodes, stack;
    std::map<WindowId, Input> inputs;
    std::map<WindowId, Box> viewports;
    std::vector<LayoutKey> layoutKeys;
    std::vector<std::size_t> order;
    std::vector<Box> boxes;
    std::vector<Caption> captions;
    std::uint64_t sceneRevision{};

    Box viewport(WindowId id) {
        auto window = id ? windows.get(id) : windows.main();
        if (!window) return {};
        auto& input = inputs[window->id()];
        if (!input.used) {
            input.used = true;
            input.focused = window->isFocused();
            auto key = [&](int k) { return input.focused && window->isKeyPressed(k); };
            const bool tab = key(43);
            input.keys = {
                key(82) || (tab && (window->isKeyDown(225) || window->isKeyDown(229))),
                tab || key(81), key(40) || key(44) || key(88), int(key(79)) - int(key(80))
            };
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

public:
    Interface(Windows windows, std::size_t workers) : windows(windows), shards(std::max<std::size_t>(1, workers)) {}

    void collect(Object& object, std::size_t index) {
        Components components{object};
        const auto* rect = components.get<RectTransform>();
        const auto* canvas = rect ? nullptr : components.get<Canvas>();
        if (!rect && !canvas) return;
        const auto* text = components.get<Text>();
        auto* button = components.get<Button>();
        if (rect) canvas = components.get<Canvas>();
        shards[index].nodes.push_back({object.id, canvas, rect, components.get<Image>(), text,
                                       button, components.get<ProgressBar>(), components.get<Slider>(), object.active});
    }

    Status frame(std::uint64_t revision, const ResourceAccess& resources) {
        painter.quads.clear();
        nodes.clear();
        if (sceneRevision != revision) {
            inputs.clear();
            layoutKeys.clear();
            order.clear();
            boxes.clear();
            viewports.clear();
            captions.clear();
            sceneRevision = revision;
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
        for (auto& [id, input] : inputs) interact(input);
        const auto epoch = resources.revision();
        for (std::size_t i = 0; i < order.size(); ++i) {
            const auto& node = *nodes[order[i]];
            const auto& input = inputs.find(node.box.window)->second;
            if (auto status = painter.paint(node, captions[i], input, resources, epoch); !status) return status;
        }
        return {};
    }

    auto commands() const noexcept { return std::span<const OverlayQuad>(painter.quads); }
    void reset() { for (auto& shard : shards) shard.nodes.clear(); }
};

class UIAccess {
    const Host& host;

  public:
    explicit UIAccess(const Host& h) : host(h) {}
    const JobService& jobs() const { return host.jobs; }
    bool headless() const { return host.headless; }
    void report(const char* message) const { host.reportError(host.context, message); }
    void present(Interface& ui) const {
        auto status = ui.frame(host.sceneRevision, host);
        ui.reset();
        if (!status) report(status.error().c_str());
        else if (!ui.commands().empty()) {
            if (host.submitOverlay) host.submitOverlay(host.context, ui.commands());
            else report("Missing UI overlay service");
        }
    }
};

struct ModuleState {
    UIAccess access;
    Interface ui;

    explicit ModuleState(const Host& h) : access(h), ui(h.windows(), h.jobs.workerCount) {}

    void collect(Object& object) {
        if (access.headless()) return;
        const auto& jobs = access.jobs();
        auto index = jobs.workerIndex();
        if (index >= std::max<std::size_t>(1, jobs.workerCount)) {
            access.report("Invalid UI worker index");
            return;
        }
        ui.collect(object, index);
    }

    void update() { access.present(ui); }
};

}
}

ALPHA_MODULE const Alpha::Engine::Module* alphaModule() noexcept {
    using namespace Alpha::Engine;
    static const Module module{
        .name = "AlphaUI",
        .create = [](const Host* host) noexcept -> void* { return new UI::ModuleState(*host); },
        .destroy = [](void* state) noexcept { delete static_cast<UI::ModuleState*>(state); },
        .phase = Phase::Layout,
        .update = [](void* state, float) noexcept { static_cast<UI::ModuleState*>(state)->update(); },
        .process = [](void* state, Object* object, float) noexcept {
            static_cast<UI::ModuleState*>(state)->collect(*object);
        }
    };
    return &module;
}
