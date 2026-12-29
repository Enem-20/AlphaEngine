#pragma once

#include <Alpha/Engine/GameUI.hpp>
#include <cstring>

#if ALPHA_HAS_STATIC_REFLECTION || ALPHA_DOCUMENT_FORMATS
namespace Alpha::Engine::UI {

class WidgetStorage {
#if ALPHA_EDITOR && !ALPHA_PS1
    friend class LiveWidgets;
#endif
    GameCanvas& canvas_;
    GameCanvas::Handles tree_;
    Brush defaults_{};

public:
    void onRemoval(void* context, void (*changed)(void*)) {
        tree_.context = context;
        tree_.changed = changed;
    }
    unsigned create() {
        if (!canvas_.canResize(tree_) || !tree_.ids.ensure(tree_.count + 1)) return 0;
        auto* object = canvas_.createObject();
        if (!object) return 0;
        if (defaults_.material[0] && !object->addComponent(defaults_)) {
            (void)canvas_.destroyObject(*object);
            return 0;
        }
        canvas_.position(object->id()) = tree_.count;
        canvas_.positions_[GameCanvas::Page::slot(object->id())].custom = tree_.custom;
        return tree_.ids[tree_.count++] = object->id();
    }

    bool destroy(unsigned id) {
        auto* object = find(id);
        if (!object) return false;
        return canvas_.destroyObject(*object);
    }

    GameCanvas::Object* find(unsigned id) {
        auto* object = canvas_.findObject(id);
        if (!object) return nullptr;
        const unsigned i = canvas_.position(id);
        return i < tree_.count && tree_.ids[i] == id ? object : nullptr;
    }

    int ordinal(unsigned id) { return find(id) ? int(canvas_.position(id)) : -1; }
    bool publish(std::string_view screen) {
        if (!canvas_.writable(tree_)) return false;
        auto* previous = canvas_.screen(screen);
        return (!previous || previous == &tree_) && directory().publish(screen);
    }
    bool name(unsigned id, std::string_view key) {
        return find(id) && directory().bind(id, key);
    }
    GameCanvas::Object* lookup(std::string_view key) {
        if (key.empty()) return at(0);
        auto id = tree_.names ? tree_.names->lookup(key) : 0;
        return id ? find(id) : nullptr;
    }
    GameCanvas& canvas() { return canvas_; }
    WidgetNames& directory() {
        if (!tree_.names) {
            tree_.names = std::make_unique<WidgetNames>();
            tree_.removing = [](GameCanvas& canvas, GameCanvas::Handles& tree) {
                auto removed = [&](unsigned id) { return canvas.positions_[GameCanvas::Page::slot(id)].removed; };
                canvas.disconnect(tree, removed);
                tree.names->prune(removed);
                if (std::all_of(tree.ids.data(), tree.ids.data() + tree.count, removed)) {
                    tree.names.reset();
                    tree.removing = nullptr;
                }
            };
        }
        return *tree_.names;
    }
    void* publishedOwner(unsigned id) {
        auto* owner = canvas_.owner(id);
        return owner && owner->published() ? owner->context : nullptr;
    }
    bool acceptsParent(unsigned child, decltype(RectTransform::parent) parent) {
        return canvas_.acceptsParent(tree_, child, parent);
    }

    explicit WidgetStorage(GameCanvas& canvas) : canvas_(canvas) {
        canvas_.attach(tree_);
    }
    WidgetStorage(const WidgetStorage&) = delete;
    WidgetStorage& operator=(const WidgetStorage&) = delete;
    ~WidgetStorage() { canvas_.detach(tree_); }
    unsigned size() const { return tree_.count; }
    bool empty() const { return !tree_.count; }
    void customPainter() { if (empty()) tree_.custom = true; }
    bool accessed() const { return tree_.accessed; }
    bool clear() {
        if (!canvas_.canResize(tree_)) return false;
        canvas_.release(tree_);
        return true;
    }

    [[nodiscard]] Status setMaterial(const char* source) {
        if (tree_.count) return fail("Set the UI material before creating widgets");
        const auto length = source ? std::strlen(source) : 0;
        if (length >= sizeof(defaults_.material)) return fail("UI material path too long");
        if (length) std::memcpy(defaults_.material, source, length);
        defaults_.material[length] = 0;
        return {};
    }

    GameCanvas::Object* at(unsigned index) {
        return index < tree_.count ? canvas_.findObject(tree_.ids[index]) : nullptr;
    }

};
}
#endif
