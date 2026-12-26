#pragma once

#include <Alpha/Engine/GameUI.hpp>
#include <cstring>

#if ALPHA_HAS_STATIC_REFLECTION
namespace Alpha::Engine::UI {

class WidgetStorage {
    GameCanvas& canvas_;
    GameCanvas::Handles tree_;
    Brush defaults_{};

public:
    void onRemoval(void* context, void (*changed)(void*)) {
        tree_.context = context;
        tree_.changed = changed;
    }
    unsigned create() {
        if (!canvas_.writable(tree_) || !tree_.ids.ensure(tree_.count + 1)) return 0;
        auto* object = canvas_.createObject();
        if (!object) return 0;
        if (defaults_.material[0] && !object->addComponent(defaults_)) {
            (void)canvas_.destroyObject(*object);
            return 0;
        }
        canvas_.position(object->id()) = tree_.count;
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
    bool acceptsParent(unsigned child, decltype(RectTransform::parent) parent) {
        for (unsigned left = size(); parent; --left) {
            if (!left || child == parent || parent > ~0u) return false;
            auto* node = find(static_cast<unsigned>(parent));
            if (!node) return false;
            const auto* rect = node->getComponent<RectTransform>();
            parent = rect ? rect->parent : 0;
        }
        return true;
    }

    explicit WidgetStorage(GameCanvas& canvas) : canvas_(canvas) {
        canvas_.attach(tree_);
    }
    WidgetStorage(const WidgetStorage&) = delete;
    WidgetStorage& operator=(const WidgetStorage&) = delete;
    ~WidgetStorage() { canvas_.detach(tree_); }
    unsigned size() const { return tree_.count; }
    bool empty() const { return !tree_.count; }
    bool clear() {
        if (!canvas_.writable(tree_)) return false;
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
