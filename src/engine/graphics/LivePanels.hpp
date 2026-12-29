#pragma once

#if ALPHA_PLAY_MODULE && !ALPHA_PS1
#include <Alpha/Contracts/Result.hpp>
#include <Alpha/Engine/GameUI.hpp>
#include <Alpha/Engine/PanelData.hpp>
#include <span>
#include <utility>

namespace Alpha::Engine::UI {

// Owned by one Play instance. A scope only routes layout loads during a game call.
// Neither the registry nor its bindings retain retired layouts or widget trees.
class LivePanels {
public:
    enum class Field { Color, Button, OpaqueButton };
    struct Mount { GameCanvas& canvas; };
    struct Binding {
        std::weak_ptr<Mount> mount;
        unsigned id;
        std::string key;
        Field field;
    };
    struct Layout {
        PanelData data;
        std::string path, theme;
        std::vector<Binding> bindings;
    };

private:
    struct Read {
        std::weak_ptr<Layout> layout;
        std::string key;
        Field field{};
    };
    struct Cached {
        // An inactive panel can be parsed now, but its compiled tree and
        // requested theme are only known when it is mounted.
        std::string accepted, pending;
        void restore(Layout& layout) {
            auto compatible = [&](const std::string& text) {
                PanelData edited;
                if (text.empty() || !edited.load(text, layout.theme) || !layout.data.sameTree(edited))
                    return false;
                layout.data = std::move(edited);
                return true;
            };
            if (compatible(pending)) accepted = std::exchange(pending, {});
            else compatible(accepted);
        }
    };
    static inline thread_local LivePanels* current_{};
    std::vector<std::weak_ptr<Layout>> layouts_;
    std::map<std::string, Cached, std::less<>> cache_;
    Read prepared_;

    // Only defaults copied into persistent components during mount need patching.
    // Leave gameplay overrides, input, focus, custom text and handles intact.
    static void apply(const Binding& link, const WidgetSpec& before, const WidgetSpec& after) {
        auto mount = link.mount.lock();
        auto* object = mount ? mount->canvas.findObject(link.id) : nullptr;
        if (!object) return;
        auto update = [](auto& field, unsigned oldValue, unsigned newValue) {
            if (field == oldValue) field = newValue;
        };
        if (auto* group = object->getComponent<Group>(); group && link.field == Field::Color)
            update(group->background, before.color, after.color);
        auto* button = object->getComponent<Button>();
        if (!button) return;
        if (link.field == Field::Color) {
            update(button->normal, before.color, after.color);
        } else if (link.field == Field::OpaqueButton) {
            update(button->normal, before.normal | 255, after.normal | 255);
            update(button->highlight, before.highlighted | 255, after.highlighted | 255);
        } else {
            update(button->normal, before.normal, after.normal);
            update(button->highlight, before.highlighted, after.highlighted);
            update(button->active, before.pressed, after.pressed);
            update(button->disabled, before.disabled, after.disabled);
        }
    }

public:
    class Scope {
        LivePanels* previous_;
    public:
        explicit Scope(LivePanels& panels) : previous_(std::exchange(current_, &panels)) {}
        Scope(const Scope&) = delete;
        Scope& operator=(const Scope&) = delete;
        ~Scope() { current_ = previous_; }
    };

    class Capture {
        friend class LivePanels;
        static inline thread_local Capture* active_{};
        Capture* previous_;
        Mount* mount_;
        Read read_;
        bool prepared_{};
    public:
        explicit Capture(Mount& mount) : previous_(std::exchange(active_, this)), mount_(&mount) {
            // A style may be looked up immediately after load, before mount.
            if (current_) {
                read_ = std::exchange(current_->prepared_, {});
                prepared_ = !read_.key.empty();
            }
        }
        Capture(const Capture&) = delete;
        Capture& operator=(const Capture&) = delete;
        ~Capture() { active_ = previous_; }
    };

    static bool attach(const std::shared_ptr<Layout>& layout) {
        if (!current_ || layout->path.empty()) return true;
        auto& registry = *current_;
        if (auto it = registry.cache_.find(layout->path); it != registry.cache_.end())
            it->second.restore(*layout);
        std::erase_if(registry.layouts_, [](const auto& entry) { return entry.expired(); });
        registry.layouts_.push_back(layout);
        registry.prepared_ = {layout, {}};
        return true;
    }

    static void read(const std::shared_ptr<Layout>& layout, std::string_view key, Field field) {
        if (!current_) return;
        auto* capture = Capture::active_;
        auto& target = capture ? capture->read_ : current_->prepared_;
        if (!capture && (target.layout.expired() || !target.key.empty() || target.layout.lock() != layout))
            return;
        if (capture) capture->prepared_ = false;
        target.layout = layout;
        target.key = key;
        target.field = field;
    }

    static void bind(const std::shared_ptr<Mount>& mount, unsigned id, std::string_view name) {
        auto* capture = Capture::active_;
        if (!current_ || !capture || capture->mount_ != mount.get()) return;
        auto source = std::exchange(capture->read_, {});
        if (capture->prepared_ && source.key != name) return;
        auto layout = source.layout.lock();
        if (!layout || layout->path.empty() || !layout->data.contains(source.key)) return;
        auto* object = mount->canvas.findObject(id);
        if (!object || (!object->getComponent<Group>() && !object->getComponent<Button>())) return;
        auto& links = layout->bindings;
        if (links.empty() || links.back().mount.lock() != mount)
            std::erase_if(links, [](const Binding& entry) { return entry.mount.expired(); });
        links.push_back({mount, id, std::move(source.key), source.field});
    }

    using Source = std::pair<std::string, std::string>;
    Result<unsigned> reload(std::span<const Source> texts) {
        struct Candidate {
            std::shared_ptr<Layout> layout;
            PanelData data;
        };
        std::vector<Candidate> changes;
        struct Input { std::string_view text; bool active{}; };
        std::map<std::string_view, Input> sources;
        for (const auto& [file, contents] : texts) {
            std::string_view path = file;
            if (path.starts_with("assets/")) path.remove_prefix(7);
            if (!sources.emplace(path, Input{contents}).second) return fail("Duplicate panel source " + file);
        }
        for (auto& entry : layouts_) {
            auto layout = entry.lock();
            if (!layout) continue;
            auto it = sources.find(layout->path);
            if (it == sources.end()) continue;
            auto& edit = changes.emplace_back(layout, PanelData{});
            if (!edit.data.load(it->second.text, layout->theme))
                return fail("Invalid panel definition in " + layout->path);
            if (!layout->data.sameTree(edit.data))
                return fail("Panel hierarchy changed in " + layout->path + ". Rebuild the game module.");
            it->second.active = true;
        }
        // Stage every affected panel and theme before publishing a shared sheet.
        for (const auto& [path, input] : sources)
            if (!input.active && !PanelData{}.load(input.text))
                return fail("Invalid panel definition in " + std::string(path));
        for (const auto& [path, input] : sources) {
            auto& cache = cache_[std::string(path)];
            if (input.active) {
                cache.accepted = input.text;
                cache.pending.clear();
            } else cache.pending = input.text;
        }
        for (auto& [layout, data] : changes) {
            for (const auto& link : layout->bindings)
                apply(link, layout->data[link.key], data[link.key]);
            layout->data.refresh(std::move(data));
        }
        return unsigned(changes.size());
    }
    Result<unsigned> reload(std::string_view path, std::string_view text) {
        Source source{path, text};
        return reload({&source, 1});
    }
};
}
#endif
