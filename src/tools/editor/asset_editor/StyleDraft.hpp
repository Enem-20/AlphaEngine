#pragma once
#include <Alpha/Engine/PanelStyleSheet.hpp>
#include <cstdio>

namespace Editor {
class StyleDraft {
    using Object = Alpha::Json::Object;
    using Sheet = UI::PanelStyleSheet;
    Object root_;

    static std::string format(const Object& root) {
        std::string text = "{\n  \"name\": \"" + *root.at("name").getIf<std::string>() + "\"";
        for (auto section : {"roles", "palettes"}) {
            text += ",\n  \"" + std::string(section) + "\": {";
            bool first = true;
            for (auto& [name, fields] : *root.at(section).getIf<Object>()) {
                text += first ? "\n" : ",\n";
                first = false;
                text += "    \"" + name + "\": " + Alpha::Json::Codec{}.serialize(fields).value();
            }
            text += "\n  }";
        }
        return text + "\n}\n";
    }

  public:
    using Fields = std::map<std::string, std::string, std::less<>>;
    static Fields defaults() {
        constexpr auto& palette = UI::widgetStyles[0];
        unsigned values[]{palette.background, palette.surface, palette.accent, palette.hover,
                          palette.pressed, palette.text, palette.border};
        Fields fields;
        for (unsigned i = 0; i < std::size(values); ++i) {
            char buffer[8];
            std::snprintf(buffer, sizeof(buffer), "#%06x", values[i]);
            fields.emplace(Sheet::channels[i], buffer);
        }
        return fields;
    }
    static std::string create(std::string name) {
        if (!Sheet::available(name)) name += "Sheet";
        Object initial;
        for (auto& [key, value] : defaults()) initial[key] = value;
        return format({{"name", name}, {"roles", Object{{"Body", Object{{"color", "#eee7dfff"}}}}},
                       {"palettes", Object{{"Default", std::move(initial)}}}});
    }
    Status load(std::string_view source) {
        auto doc = Alpha::Json::Codec{}.parse(source);
        Sheet check;
        if (!doc || !check.read(*doc)) return fail("Invalid style name, role or palette color");
        auto& root = *doc->getIf<Object>();
        if (root.size() > 2u + root.contains("palettes")) return fail("Unknown style sheet property");
        root.try_emplace("palettes", Object{});
        root_ = std::move(root);
        return {};
    }
    const std::string& name() const { return *root_.at("name").getIf<std::string>(); }
    const Object& entries(bool palette) const {
        return *root_.at(palette ? "palettes" : "roles").getIf<Object>();
    }
    Status validateName(bool palette, std::string_view key, bool adding) const {
        if (!Sheet::identifier(key)) return fail("Use letters A-Z, a-z, digits 0-9 or underscores.");
        if (adding && entries(palette).contains(key)) return fail("Name already in use. Choose a unique name.");
        if (palette && (!Sheet::available(key) || key == name()))
            return fail("Reserved palette name. Choose a new name distinct from the sheet and built-in themes.");
        return {};
    }
    static Result<unsigned> channel(std::string_view value) {
        unsigned n{};
        const auto result = std::from_chars(value.data(), value.data() + value.size(), n);
        if (result.ec != std::errc{} || result.ptr != value.data() + value.size() || n > 255)
            return fail("Use a whole number from 0 to 255.");
        return n;
    }
    static Status color(bool palette, std::string_view value) {
        if (value.empty() && !palette) return {};
        std::uint32_t rgba{};
        if (!UI::parseColor(value.data(), value.size(), rgba) || (palette && value.size() != 7))
            return fail(palette ? "Use #RRGGBB, for example #3894ef." :
                                  "Use #RRGGBB or #RRGGBBAA, for example #3894efff.");
        return {};
    }
    Fields fields(bool palette, const std::string& key) const {
        Fields values;
        const auto& list = entries(palette);
        if (auto it = list.find(key); it != list.end())
            for (auto& [k, v] : *it->second.getIf<Object>()) values[k] = *v.getIf<std::string>();
        return values;
    }
    Result<std::string> update(bool palette, const std::string& key, const Fields& fields, bool adding = false) const {
        if (auto status = validateName(palette, key, adding); !status) return fail(status.error());
        auto next = root_;
        auto& list = *next.at(palette ? "palettes" : "roles").getIf<Object>();
        Object values;
        for (auto& [k, v] : fields)
            if (!v.empty()) values[k] = v;
        if (values.empty()) return fail("Keep at least one role color. Use #RRGGBB or #RRGGBBAA.");
        list[key] = std::move(values);
        return format(next);
    }
};
}
