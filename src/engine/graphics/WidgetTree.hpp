#pragma once

#include <Alpha/Engine/WidgetProperties.hpp>
#include <Alpha/Engine/WidgetStorage.hpp>

#if ALPHA_HAS_STATIC_REFLECTION
namespace Alpha::Engine::UI {

class WidgetTree {
    WidgetStorage storage_;
    WidgetLayoutPolicy layout_;
public:
    explicit WidgetTree(GameCanvas& canvas) : storage_(canvas) {
        storage_.onRemoval(this, [](void* context) {
            auto& tree = *static_cast<WidgetTree*>(context);
            tree.layout_.reflow(tree.storage_);
        });
    }
    class Mount {
        WidgetTree& tree_;
        WidgetSchema::ColumnStyle column_{};
    public:
        explicit Mount(WidgetTree& tree) : tree_(tree) { tree_.layout_.column = &column_; }
        Mount(const Mount&) = delete;
        ~Mount() { tree_.layout_.column = nullptr; tree_.layout_.root = 0; }
        bool finish() { return tree_.layout_.finish(tree_.storage_, column_); }
    };

    unsigned size() const { return storage_.size(); }
    bool empty() const { return storage_.empty(); }
    unsigned create() { return storage_.create(); }
    bool destroy(unsigned id) { return storage_.destroy(id); }
    GameCanvas::Object* find(unsigned id) { return storage_.find(id); }
    GameCanvas::Object* at(unsigned index) { return storage_.at(index); }
    [[nodiscard]] Status setMaterial(const char* source) { return storage_.setMaterial(source); }
    void clear() {
        if (storage_.clear()) layout_.saved = {};
    }
#if !ALPHA_PS1
    int ordinal(unsigned id) { return storage_.ordinal(id); }
    const auto& layout() const { return layout_.saved; }
#endif

    template<class... Components>
    unsigned create(const Components&... components) requires (sizeof...(Components) > 0) {
        const auto id = create();
        if (!id) return 0;
        auto* object = find(id);
        if ((object->addComponent(components) && ...)) {
            if constexpr ((std::same_as<Components, RectTransform> || ...)) {
                if (storage_.acceptsParent(id, object->getComponent<RectTransform>()->parent)) return id;
            } else return id;
        }
        destroy(id);
        return 0;
    }

    bool component(unsigned id, const char* type, bool add) {
        if (type && !std::strcmp(type, "Column")) {
            if (!add || !layout_.canStart(size())) return false;
            if (!WidgetSchema::visit(find(id), "Canvas", true, [](auto&) { return true; })) return false;
            layout_.root = id;
            return true;
        }
        return WidgetSchema::visit(find(id), type, add, [](auto&) { return true; });
    }

    unsigned node(const char* type, unsigned parent) {
        if (!type) return 0;
        const bool rootOnly = !std::strcmp(type, "Canvas") || !std::strcmp(type, "Column");
        if (parent ? rootOnly || !find(parent) : !rootOnly && !Arrangement::accepts(type)) return 0;
        const auto id = create();
        if (!id) return 0;
        if (component(id, type, true)) {
            if (rootOnly) return id;
            auto* object = find(id);
            auto* rect = object->getComponent<RectTransform>();
            if (!rect && component(id, "RectTransform", true)) rect = object->getComponent<RectTransform>();
            if (rect) {
                rect->parent = parent;
                WidgetDefaults::prepareRow(layout_.root, *object, *rect);
                return id;
            }
        }
        destroy(id);
        return 0;
    }

    bool set(unsigned id, const char* type, const char* key, const char* text) {
        if (!text) return false;
        auto length = std::strlen(text);
        double value{};
        return field(id, type, key, value, true, nullptr, &text, &length);
    }

    template<class T> requires std::is_arithmetic_v<T>
    bool set(unsigned id, const char* type, const char* key, T input) {
        double value = input;
        bool boolean = std::is_same_v<T, bool>;
        return field(id, type, key, value, true, &boolean, nullptr, nullptr);
    }

    bool field(unsigned id, const char* type, const char* key, double& value, bool write,
               bool* boolean, const char** text, std::size_t* length) {
        return WidgetProperties::field<WidgetSchema>(storage_, find(id), layout_.root, layout_.column, type, key, value, write, boolean, text, length);
    }
};

}
#endif
