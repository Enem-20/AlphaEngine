#pragma once
#include <Alpha/Engine/WidgetLayoutPolicy.hpp>
#include <Alpha/Engine/WidgetStorage.hpp>
#include <Alpha/Engine/detail/ScriptFields.hpp>

#if ALPHA_HAS_STATIC_REFLECTION
namespace Alpha::Engine::UI {
struct WidgetProperties {
    template<class Registry>
    static bool field(WidgetStorage& storage, GameCanvas::Object* object, unsigned root, WidgetSchema::ColumnStyle* column, const char* type, const char* key, double& value, bool write,
               bool* boolean, const char** text, std::size_t* length) {
        if (!key || !type) return false;
        bool numeric = false;
        if (write && text && length && (*length == 7 || *length == 9) && *text && **text == '#') {
            if (WidgetSchema::isColor(key)) {
                std::uint32_t rgba{};
                if (!parseColor(*text, *length, rgba)) return false;
                value = rgba;
                boolean = &numeric;
                text = nullptr;
            }
        }
        auto access = [&]<class T>(T& item) {
            if constexpr (std::same_as<T, RectTransform>) {
                if (write && *key == 'p' && !std::strcmp(key, "parent")) {
                    RectTransform candidate{};
                    if (!detail::sceneFields<T, true>(&candidate, type, key, value, true, boolean, text, length) ||
                        !storage.acceptsParent(object->id(), candidate.parent)) return false;
                    item.parent = candidate.parent;
                    WidgetDefaults::prepareRow(root, *object, item);
                    return true;
                }
            }
            return detail::sceneFields<T, true>(&item, type, key, value, write, boolean, text, length);
        };
        if (!object) return false;
        if (!std::strcmp(type, "Column")) {
            if (column && root == object->id() && access(*column)) return true;
            type = "Canvas";
        }
        if (!std::strcmp(key, "fontSize")) key = "size";
        if (write && root && !std::strcmp(key, "height") && !(value > 0)) return false;
        const bool material = text && length && !std::strcmp(key, "material");
        bool present = false;
        const bool matched = Registry::visit(object, type, false, [&](auto& item) {
            present = true;
            return !material && access(item);
        });
        if (!present) return false;
        if (material) {
            auto* brush = object->getComponent<Brush>();
            if (!brush && !write) {
                *text = "";
                *length = 0;
                return true;
            }
            if (brush) return access(*brush);
            Brush candidate{};
            return access(candidate) && object->addComponent(candidate);
        }
        if (matched) return true;
        if (auto* rect = object->getComponent<RectTransform>(); rect && access(*rect)) return true;
        bool handled = false;
        GameCanvas::eachType([&]<class T> {
            if constexpr (requires { WidgetPolicy<T>::fallback(object, root, write, access); })
                if (Registry::template matches<T>(type))
                    handled = WidgetPolicy<T>::fallback(object, root, write, access);
        });
        return handled;
    }
};
}
#endif
