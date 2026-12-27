#pragma once

#include <Alpha/Engine/WidgetTree.hpp>

#if ALPHA_HAS_STATIC_REFLECTION && !ALPHA_PS1
#include <charconv>
#include <cmath>
#include <map>
#include <vector>

namespace Alpha::Engine::UI {
class CanvasExport {
    using Object = GameCanvas::Object;
    std::map<unsigned, std::vector<Object*>> children_;
    std::string out_;
    unsigned visited_{};

    bool scalar(const auto& value) {
        using T = std::remove_cvref_t<decltype(value)>;
        if constexpr (std::is_same_v<T, bool>) out_ += value ? "true" : "false";
        else if constexpr (std::is_arithmetic_v<T>) {
            if constexpr (std::is_floating_point_v<T>) if (!std::isfinite(value)) return false;
            char data[48];
            auto result = std::to_chars(data, data + sizeof(data), value);
            if (result.ec != std::errc{}) return false;
            out_.append(data, result.ptr);
        } else if constexpr (std::is_array_v<T> && std::is_same_v<std::remove_extent_t<T>, char>) {
            out_ += '"';
            for (unsigned char c : value) {
                if (!c) {
                    out_ += '"';
                    return true;
                }
                if (c == '"' || c == '\\') out_ += '\\';
                if (c < 32) {
                    out_ += '\\';
                    out_ += char('0' + c / 100);
                    out_ += char('0' + c / 10 % 10);
                    out_ += char('0' + c % 10);
                } else out_ += char(c);
            }
            return false;
        } else return false;
        return true;
    }

    template<class T>
    bool properties(const T& item) {
        bool valid = true;
        WidgetSchema::fields<T>([&]<std::meta::info field> {
            out_ += std::meta::identifier_of(field);
            out_ += '=';
            valid = valid && scalar(item.[:field:]);
            out_ += ',';
        });
        return valid;
    }

    bool append(Object& object, unsigned depth, const WidgetLayoutPolicy::Saved& layout) {
        if (depth >= 32) return false;
        ++visited_;
        auto* rect = object.getComponent<RectTransform>();
        auto* canvas = object.getComponent<Canvas>();
        const bool adaptiveRoot = !depth && !canvas && WidgetSchema::adaptive(object);
        if (!adaptiveRoot && bool(canvas) != !depth) return false;
        if (object.id() == layout.id) {
            if (!layout.describe(object, [&](std::string_view type, const auto&... components) {
                out_ += type;
                out_ += '{';
                return (properties(components) && ...);
            })) return false;
            if (auto* brush = object.getComponent<Brush>(); brush && !properties(*brush)) return false;
        } else if (bool(rect) != (depth != 0 || adaptiveRoot) || !control(object, canvas != nullptr)) return false;
        if (auto it = children_.find(object.id()); it != children_.end()) {
            for (auto* child : it->second) {
                if (!append(*child, depth + 1, layout)) return false;
                out_ += ',';
            }
        }
        out_ += '}';
        return true;
    }

    bool control(Object& object, bool canvas) {
        unsigned controls{};
        std::string_view kind = canvas ? "Canvas" : "RectTransform";
        GameCanvas::eachType([&]<class T> {
            if constexpr (WidgetSchema::control<T>) {
                if (object.getComponent<T>() && !WidgetSchema::companion<T>(object)) {
                    kind = WidgetSchema::name<T>();
                    ++controls;
                }
            }
        });
        if (controls > 1 || (canvas && controls)) return false;
        out_ += kind;
        out_ += '{';
        bool valid = true;
        GameCanvas::eachType([&]<class T> {
            if (auto* component = object.getComponent<T>(); component && valid)
                valid = properties(*component);
        });
        return valid;
    }

public:
    static Result<std::string> lua(WidgetTree& tree) {
        CanvasExport writer;
        unsigned count = 0;
        while (auto* object = tree.at(count)) {
            const auto* rect = object->getComponent<RectTransform>();
            writer.children_[rect ? rect->parent : 0].push_back(object);
            ++count;
        }
        auto& roots = writer.children_[0];
        writer.out_ = "ui:mount(";
        if (roots.size() != 1 || !writer.append(*roots.front(), 0, tree.layout()) || writer.visited_ != count)
            return fail("Expected a single Canvas with representable Lua widgets");
        writer.out_ += ")\n";
        return std::move(writer.out_);
    }
};
}
#endif
