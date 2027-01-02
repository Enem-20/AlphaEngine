#pragma once

#include <Alpha/Engine/GameInput.hpp>
#include <Alpha/Engine/detail/FieldVisitor.hpp>
#include <Alpha/Json/Json.hpp>
#include <algorithm>
#include <array>
#include <set>
#include <vector>

namespace Editor {
struct InputActions {
    using Button = Alpha::Engine::GameButton;
    using Key = Alpha::Engine::Key;
    struct Binding {
        std::string action, context;
        unsigned player{1}, key{}, pad{};
        bool operator==(const Binding&) const = default;
    };
    static constexpr unsigned limit = 256;
    static constexpr std::string_view signature = "// AlphaEditor Input Actions v1. Generated from game.inputs.json.\n";
    static constexpr std::string_view source = "game.inputs.json", output = "src/GameInputActions.hpp";
    static constexpr std::array buttons{Button{}, Button::Cross, Button::Circle, Button::Square, Button::Triangle,
        Button::Up, Button::Down, Button::Left, Button::Right, Button::Select, Button::Start,
        Button::L1, Button::R1, Button::L2, Button::R2};
    static constexpr auto keys = [] {
        std::array<std::string_view, 512> labels{};
#if ALPHA_HAS_STATIC_REFLECTION
        Alpha::Engine::detail::visitEnumerators<Key>([&]<Key code>(std::string_view name) {
            if (unsigned(code) < labels.size()) labels[unsigned(code)] = name;
        });
#else
        constexpr std::string_view alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZ1234567890";
        for (unsigned i = 0; i < alphabet.size(); ++i) labels[4+i] = alphabet.substr(i,1);
        for (unsigned i = 40; i <= 99; ++i) labels[i] = "Key";
        for (unsigned i = 224; i <= 231; ++i) labels[i] = "Modifier";
        labels[40] = "Enter";
        labels[41] = "Escape";
        labels[44] = "Space";
#endif
        labels[0] = "Unbound";
        return labels;
    }();
    static constexpr std::string_view label(Button pad) {
        switch (pad) {
        case Button::Cross: return "Cross";
        case Button::Square: return "Square";
        case Button::Triangle: return "Triangle";
        case Button::Circle: return "Circle";
        case Button::Select: return "Select";
        case Button::Start: return "Start";
        case Button::Up: return "Up";
        case Button::Down: return "Down";
        case Button::Left: return "Left";
        case Button::Right: return "Right";
        case Button::L1: return "L1";
        case Button::R1: return "R1";
        case Button::L2: return "L2";
        case Button::R2: return "R2";
        default: return "Unbound";
        }
    }
    std::vector<Binding> rows;
    static InputActions defaults() {
        return {{{"MoveUp", "Game", 1, unsigned(Key::W), unsigned(Button::Up)},
                 {"MoveDown", "Game", 1, unsigned(Key::S), unsigned(Button::Down)},
                 {"MoveLeft", "Game", 1, unsigned(Key::A), unsigned(Button::Left)},
                 {"MoveRight", "Game", 1, unsigned(Key::D), unsigned(Button::Right)},
                 {"Confirm", "Game", 1, unsigned(Key::Space), unsigned(Button::Cross)},
                 {"Cancel", "Game", 1, unsigned(Key::Escape), unsigned(Button::Circle)}}};
    }

    static bool identifier(std::string_view text) {
        if (text.empty() || text.size() > 48 || text.front() < 'A' || text.front() > 'Z' ||
            text == "NULL" || text == "EOF" || text == "None" || text.contains("__")) return false;
        return std::ranges::all_of(text, [](char c) {
            return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
        });
    }
    Alpha::Engine::Status validate() const {
        using Alpha::Engine::fail;
        if (rows.empty() || rows.size() > limit) return fail("Choose between 1 and 256 bindings");
        for (unsigned i = 0; i < rows.size(); ++i) {
            const auto& a = rows[i];
            auto reject = [&](std::string reason) { return fail("Row " + std::to_string(i+1) + " / " + reason); };
            if (!identifier(a.action) || !identifier(a.context))
                return reject("Use C++ names starting with A-Z, up to 48 characters");
            if (!a.player || a.player > 8) return reject("Player must be in 1-8");
            if ((!a.key && !a.pad) || a.key >= keys.size() || keys[a.key].empty() ||
                !std::ranges::any_of(buttons, [&](Button button) { return unsigned(button) == a.pad; }))
                return reject("Choose a keyboard key or gamepad button");
            for (unsigned j = 0; j < i; ++j) {
                const auto& b = rows[j];
                if (a.player != b.player || a.context != b.context) continue;
                if (a.action == b.action || (a.key && a.key == b.key) || (a.pad && a.pad == b.pad))
                    return reject("Conflicts with " + b.action + " in row " + std::to_string(j+1));
            }
        }
        return {};
    }
    Alpha::Engine::Result<std::string> encode() const {
        if (auto s = validate(); !s) return Alpha::Engine::fail(s.error());
        Alpha::Json::Array bindings;
        for (const auto& b : rows)
            bindings.emplace_back(Alpha::Json::Object{{"action", b.action}, {"context", b.context},
                {"player", int(b.player)}, {"key", int(b.key)}, {"button", int(b.pad)}});
        return Alpha::Json::Codec{}.serialize(Alpha::Json::Object{{"version", 1}, {"bindings", std::move(bindings)}});
    }
    static Alpha::Engine::Result<InputActions> decode(std::string_view source) {
        using Alpha::Engine::fail;
        auto data = Alpha::Json::Codec{}.parse(source);
        if (!data) return fail(data.error());
        const auto number = [](const auto& obj, std::string_view name) {
            const auto* field = obj.find(name);
            const auto* n = field ? field->template getIf<std::int64_t>() : nullptr;
            return n && *n >= 0 && *n <= 65535 ? unsigned(*n) : ~0u;
        };
        const auto* list = data->find("bindings");
        const auto* array = list ? list->getIf<Alpha::Json::Array>() : nullptr;
        if (number(*data, "version") != 1 || !array || array->size() > limit)
            return fail("Invalid input action document");
        InputActions map;
        for (const auto& obj : *array) {
            const auto* action = obj.find("action"), *context = obj.find("context");
            if (!action || !context || !action->getIf<std::string>() || !context->getIf<std::string>())
                return fail("Action and context names are required");
            map.rows.push_back({*action->getIf<std::string>(), *context->getIf<std::string>(),
                                number(obj,"player"),number(obj,"key"),number(obj,"button")});
        }
        if (auto s = map.validate(); !s) return fail(s.error());
        return map;
    }

    // Emit one read-only range per action. Literal queries can be fully
    // resolved at compile time, and a dynamic query scans only that range.
    Alpha::Engine::Result<std::string> header() const {
        if (auto s = validate(); !s) return Alpha::Engine::fail(s.error());
        std::set<std::string> actions, contexts;
        for (const auto& b : rows) {
            actions.insert(b.action);
            contexts.insert(b.context);
        }
        std::string code(signature);
        code += "#pragma once\n#include <Alpha/Engine/GameInput.hpp>\n\nnamespace Gameplay::Inputs {\n";
        auto emit = [&](std::string name, const auto& items) {
            code += "enum class " + name + " : unsigned short {\n";
            for (const auto& item : items) code += "    " + item + ",\n";
            code += "};\n";
        };
        emit("Action", actions);
        emit("Context", contexts);
        code += R"cpp(struct Binding {
    unsigned short key{}, mask{};
    constexpr bool held(Alpha::Engine::GameInput pad) const { return pad.buttons & mask; }
    constexpr bool pressed(Alpha::Engine::GameInput pad) const { return pad.pressed & mask; }
    bool held(Alpha::Engine::GameInput pad, auto& window) const
        requires requires { window.isKeyDown(key); } {
        return held(pad) || (key && window.isKeyDown(key));
    }
    bool pressed(Alpha::Engine::GameInput pad, auto& window) const
        requires requires { window.isKeyPressed(key); } {
        return pressed(pad) || (key && window.isKeyPressed(key));
    }
};
struct Row { Context context; unsigned short player; Binding value; };
inline constexpr Row bindings[]{
)cpp";
        unsigned count{};
        std::string offsets = "inline constexpr unsigned short offsets[]{0";
        for (const auto& action : actions) {
            for (const auto& b : rows) {
                if (b.action != action) continue;
                code += "    {Context::" + b.context + ", " + std::to_string(b.player) + ", {" +
                    std::to_string(b.key) + ", " + std::to_string(b.pad) + "}},\n";
                ++count;
            }
            offsets += ", " + std::to_string(count);
        }
        code += "};\n" + offsets + "};\n";
        code += R"cpp(constexpr Binding binding(Action action, Context context, unsigned player = 1) {
    const auto index = unsigned(action);
    if (index + 1 < sizeof(offsets) / sizeof(*offsets))
        for (unsigned i = offsets[index]; i < offsets[index+1]; ++i)
            if (bindings[i].context == context && bindings[i].player == player) return bindings[i].value;
    return {};
}
}
)cpp";
        return code;
    }
};
}
