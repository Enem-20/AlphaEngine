#pragma once

#if !ALPHA_PS1
#include <string>
namespace Alpha::Engine::Authoring {
struct SystemInfo {
    unsigned index;
    std::string name, phase;
    bool enabled, toggleable;
};
}
#if !ALPHA_PACKED_GAME
#include <Alpha/Engine/Runtime.hpp>
#include <Alpha/Json/Json.hpp>
#include <charconv>
#include <vector>

namespace Alpha::Engine::Authoring {
struct EcsDebug {
    struct Entity {
        std::uint64_t id;
        std::string name;
        bool active;
        unsigned count;
    };
    struct Field {
        std::string name, value;
    };
    struct Component {
        std::string name;
        std::vector<Field> fields;
    };
    using System = SystemInfo;

    template<class Resource>
    static void visitResource(auto& game, auto&& visit) {
        withPipeline(game, [&](auto& pipeline) {
            if constexpr (requires { pipeline.template debugResource<Resource>(); }) {
                if (auto* value = pipeline.template debugResource<Resource>()) visit(*value);
            }
            return true;
        });
    }

    static void systems(auto& game, std::vector<System>& out) {
        out.clear();
        withPipeline(game, [&](const auto& pipeline) {
            pipeline.debugVisit([&](unsigned index, std::string_view name, std::string_view phase,
                                    bool enabled, bool toggleable) {
                out.push_back({index, std::string(name), std::string(phase), enabled, toggleable});
            });
            return true;
        });
    }
    static bool enableSystem(auto& game, unsigned index, bool enabled) {
        return withPipeline(game, [&](auto& pipeline) { return pipeline.debugEnable(index, enabled); });
    }

    static GameObject* object(Runtime& runtime, std::uint64_t id) noexcept {
        return runtime.findObject(id);
    }
    static void entities(Runtime& runtime, std::vector<Entity>& out, auto include) {
        out.clear();
        runtime.each<GameObject>([&](const GameObject& item) {
            if (include(item.id()))
                out.push_back({item.id(), item.name(), item.active(), unsigned(item.components().count + 1)});
        });
    }
    static void entities(Runtime& runtime, std::vector<Entity>& out) {
        entities(runtime, out, [](auto) { return true; });
    }
    static bool matchesComponent(Runtime& runtime, std::uint64_t id, auto&& match) {
        const auto* item = object(runtime, id);
        if (!item) return false;
        if (match("Transform")) return true;
        const auto reader = item->components();
        for (std::size_t i = 0; i < reader.count; ++i) {
            const char* alias{};
            const auto* type = reader.typeAt(reader.context, i, &alias);
            if ((alias && match(alias)) || (type && match(type))) return true;
        }
        return false;
    }
    static void components(Runtime& runtime, std::uint64_t id, std::vector<Component>& out) {
        out.clear();
        const auto* item = object(runtime, id);
        if (!item) return;
        const auto reader = item->components();
        out.reserve(reader.count + 1);
        const auto& transform = item->transform();
        out.push_back({"Transform", {{"position", vector(transform.position)}, {"rotation", vector(transform.rotation)},
                                     {"scale", vector(transform.scale)}}});
        for (std::size_t i = 0; i < reader.count; ++i) {
            const char* alias{};
            const auto* type = reader.typeAt(reader.context, i, &alias);
            if (!type) continue;
            auto& component = out.emplace_back();
            component.name = alias && *alias ? alias : type;
            fields(reader.find(reader.context, type), component.fields);
        }
    }

  private:
    static bool withPipeline(auto& game, auto&& invoke) {
        if constexpr (requires { game.debugSystems(); }) return invoke(game.debugSystems());
        else if constexpr (requires { game.controls.debugSystems(); }) return invoke(game.controls.debugSystems());
        else return false;
    }
    static std::string number(float value) {
        char text[48];
        auto result = std::to_chars(text, text + sizeof(text), value);
        return std::string(text, result.ptr);
    }
    static std::string vector(Vec3 v) {
        return number(v.x) + ", " + number(v.y) + ", " + number(v.z);
    }
    static void fields(ComponentView view, std::vector<Field>& out) {
        if (!view.instance) return;
        const auto* codec = static_cast<const detail::ComponentCodec*>(view.schema);
        Json::Value data;
        if (codec && codec->toDocument && codec->toDocument(view.instance, data)) {
            if (const auto* members = data.getIf<Json::Object>()) {
                out.reserve(members->size());
                for (const auto& [key, value] : *members)
                    out.push_back({key, Json::Codec{}.serialize(value).value_or("unavailable")});
                return;
            }
        }
        for (std::size_t i = 0; i < view.count; ++i) {
            const auto& field = view.fields[i];
            if (!field.name || !*field.name || !field.read) continue;
            FieldValue value{};
            if (!field.read(view.instance, value)) continue;
            std::string text;
            switch (field.kind) {
            case FieldKind::Bool: text = value.integer ? "true" : "false"; break;
            case FieldKind::Int: text = std::to_string(value.integer); break;
            case FieldKind::Texture: if (value.text) text.assign(value.text, value.length); break;
            case FieldKind::Float: text = number(value.numbers[0]); break;
            case FieldKind::Vec2:
            case FieldKind::Vec3:
            case FieldKind::Vec4:
                text = number(value.numbers[0]) + ", " + number(value.numbers[1]);
                if (field.kind != FieldKind::Vec2) text += ", " + number(value.numbers[2]);
                if (field.kind == FieldKind::Vec4) text += ", " + number(value.numbers[3]);
                break;
            default: continue;
            }
            out.push_back({field.name, std::move(text)});
        }
    }
};
}
#endif
#endif
