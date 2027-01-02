#pragma once

#include "InspectorBody.hpp"
#include "StageField.hpp"
#include "WidgetSource.hpp"
#include <Alpha/Engine/WidgetStyle.hpp>
#include <optional>

namespace Editor {
class WidgetInspector {
    using Options = StageField::Options;
    using Type = StageField::Type;
    struct Axis {
        std::string_view name;
        std::string label;
        std::size_t start, length;
    };
    struct Property {
        std::string key, label, value;
        Type type{Type::Text};
        std::vector<Axis> axes;
        Options options;
    };
    struct Section {
        std::vector<Property> fields;
        int rows{};
        void clear() {
            fields.clear();
            rows = 0;
        }
    };
    InspectorBody body_;
    const WidgetSource* model_{};
    std::optional<int> selection_;
    Section transform_, properties_, bindings_, tween_;
    Options themes_, choices_, roles_, sheets_;
    std::string sheet_, theme_, style_, scope_, role_;

    static bool pair(std::string_view key) {
        return key == "position" || key == "sizeDelta" || key == "anchorMin" || key == "anchorMax" || key == "pivot";
    }
    static bool geometry(std::string_view key) {
        return pair(key) || key == "x" || key == "y" || key == "width" || key == "height" ||
               key.starts_with("anchor") || key.starts_with("pivot") || key.starts_with("relative");
    }
    static std::string caption(std::string_view key) {
        std::string result;
        for (char c : key) {
            if (!result.empty() && c >= 'A' && c <= 'Z') result += ' ';
            result += result.empty() && c >= 'a' && c <= 'z' ? char(c - 'a' + 'A') : c;
        }
        return result;
    }
    static void components(Property& item, bool padding) {
        static constexpr std::string_view sides[]{"L", "T", "R", "B"}, size[]{"W", "H"}, axes[]{"X", "Y"};
        const int count = padding ? 4 : 2;
        item.axes.reserve(count);
        std::size_t start = 1;
        for (int i = 0; i < count; ++i) {
            const auto end = item.value.find_first_of(",]", start);
            if (end == std::string::npos) {
                item.axes.clear();
                return;
            }
            const auto name = padding ? sides[i] : item.key == "sizeDelta" ? size[i] : axes[i];
            item.axes.emplace_back(name, item.label + " " + std::string(name), start, end - start);
            start = end + 1;
        }
    }
    void select(const WidgetSource& model, int id) {
        selection_ = id;
        transform_.clear();
        properties_.clear();
        bindings_.clear();
        tween_.clear();
        if (!model.valid(id)) return;
        style_ = model.value(id, "style", "Inherit");
        scope_ = model.value(id, "scope", "Self");
        if (!roles_.empty()) role_ = model.value(id, "role");
        const bool named = model.named();
        const auto kind = model.kind(id);
        if (!named) {
            auto add = [&](Section& section, std::string key, std::string label, Type type,
                           std::string fallback = {}, Options choices = {}) {
                auto& p = section.fields.emplace_back();
                p.key = key;
                p.label = std::move(label);
                p.type = type;
                p.options = std::move(choices);
                p.value = model.value(id, key, std::move(fallback));
                ++section.rows;
            };
            if (model.parent(id) < 0) add(bindings_, "screen", "Screen", Type::Text);
            add(bindings_, "id", "Widget ID", Type::Text);
            add(bindings_, "readFrom", "Read from", Type::Text);
            add(bindings_, "writeTo", "Write to", Type::Text);
            if (model.parent(id) >= 0 && !model.managed(id)) {
                add(tween_, "tweenMs", "Time ms", Type::Number, "0");
                add(tween_, "tweenDelayMs", "Delay ms", Type::Number, "0");
                add(tween_, "tweenX", "From X", Type::Number, "0");
                add(tween_, "tweenY", "From Y", Type::Number, "0");
                add(tween_, "tweenEase", "Easing", Type::Text, "0",
                    {{"Linear","0"},{"Smooth","1"},{"Ease in","2"},{"Ease out","3"}});
                add(tween_, "tweenLoop", "Loop", Type::Text, "0",
                    {{"Once","0"},{"Repeat","1"},{"Ping-pong","2"}});
            }
        }
        const bool offsets = named && kind != "Group" && !UI::Arrangement::accepts(kind);
        WidgetFields::each(model, id, [&](std::string key, std::string fallback = {}) {
            auto& section = geometry(key) ? transform_ : properties_;
            auto& item = section.fields.emplace_back();
            item.key = key;
            item.label = caption(key);
            ++section.rows;
            const bool padding = offsets && key == "padding";
            if (named && (pair(key) || padding)) {
                item.value = model.value(id, key, padding ? "[0,0,0,0]" : key == "anchorMax" ? "[1,1]" :
                                         key == "pivot" ? "[0.5,0.5]" : "[0,0]");
                components(item, padding);
                if (item.axes.size() == 4) ++section.rows;
                return;
            }
            const auto field = WidgetFields::lookup(key, named);
            if (field == WidgetFields::Kind::Flag) {
                item.type = Type::Flag;
                fallback = key == "interactable" || key == "visible" || (named && key == "wrapText") ? "true" : "false";
            } else if (field == WidgetFields::Kind::Color) {
                item.type = Type::Color;
            } else if (key == "align") {
                fallback = named ? "1" : "center";
                item.options = {{"Left", named ? "1" : "left"}, {"Center", named ? "2" : "center"},
                                {"Right", named ? "4" : "right"}};
            } else if (key == "anchor") {
                fallback = "center";
                for (auto name : UI::PanelStyle::names) item.options.emplace_back(name, name);
            } else if (field == WidgetFields::Kind::Number) {
                item.type = Type::Number;
                if (named && key == "fontSize") fallback = "24";
            }
            item.value = model.value(id, key, std::move(fallback));
        });
    }

  public:
    void loadStyles(const WidgetSource& model) {
        model_ = &model;
        selection_.reset();
        sheet_ = model.styleAsset();
        sheets_.clear();
        if (model.named() && !model.inlineStyle() && (!model.styleAssets().empty() || !sheet_.empty())) {
            sheets_.emplace_back("None", "");
            for (const auto& path : model.styleAssets()) {
                std::string_view name = path;
                if (name.starts_with("ui/styles/")) name.remove_prefix(10);
                if (name.ends_with(".style.json")) name.remove_suffix(11);
                sheets_.emplace_back(name, path);
            }
        }
        roles_.clear();
        if (!model.roles().empty()) {
            roles_.emplace_back("None", "");
            for (const auto& [key, fields] : model.roles()) roles_.emplace_back(key, key);
        }
        theme_ = model.theme();
        themes_.clear();
        auto add = [&](std::string_view name) {
            if (!std::ranges::any_of(themes_, [&](const auto& item) { return item.second == name; }))
                themes_.emplace_back(name, name);
        };
        add(model.baseStyle().empty() ? "Original" : model.baseStyle());
        for (const auto& name : model.palettes()) add(name);
        for (const auto& palette : UI::widgetStyles) add(palette.name);
        choices_ = {{"Use theme", "Inherit"}};
        choices_.insert(choices_.end(), themes_.begin(), themes_.end());
    }
    void reset() { body_.reset(); }
    void draw(Surface& ui, int x, int w, StageField& field, const WidgetSource& model, int id, auto change,
              auto preview, std::string_view title, int footer = 26) {
        if (model_ != &model) loadStyles(model);
        if (selection_ != id) select(model, id);
        const bool selected = model.valid(id);
        const int appearance = 1 + !sheets_.empty() + (selected ? 2 + !roles_.empty() : 0);
        constexpr int pitch = 28;
        auto height = [](int rows) { return rows ? 42 + rows * pitch : 0; };
        int top = 150;
        const int bottom = top + height(appearance) + height(transform_.rows) + height(properties_.rows)
                           + height(bindings_.rows) + height(tween_.rows);
        body_.draw(ui, x, w, bottom, [&] {
            int y{};
            auto group = [&](std::string_view label, int count) {
                y = ui.group({x - 7, top, w + 14, height(count) - 6}, label).y;
                top += height(count);
            };
            auto row = [&] {
                Box box{x, y, w, 24};
                y += pitch;
                return box;
            };
            auto actions = [&](std::string_view original, auto patch) {
                return StageField::Actions{
                    [change, patch](std::string v) { return change(patch(v)); },
                    [preview, patch = std::move(patch), value = std::string(original), &model](std::string v) {
                        return preview(v == value ? Result<std::string>(model.source()) : patch(v));
                    }};
            };
            auto property = [&](Box box, std::string_view label, std::string_view key, const std::string& value,
                                Type type, const Options& options) {
                field.drawBound(ui, box, label, value, [&] {
                    auto bound = actions(value, [&model, id, key = std::string(key)](const auto& v) {
                        return model.patch(id, {{key, v}});
                    });
                    bound.check = [&model, id, key = std::string(key)](auto v) { return model.validate(id, key, v); };
                    return bound;
                }, type, options);
            };
            group("Appearance", appearance);
            if (!sheets_.empty())
                field.drawBound(ui, row(), "Sheet", sheet_, [&] {
                    return actions(sheet_, [&model](const auto& name) { return model.patchAsset(name); });
                }, Type::Text, sheets_);
            field.drawBound(ui, row(), "Theme", theme_, [&] {
                return actions(theme_, [&model](const auto& name) { return model.patchTheme(name); });
            }, Type::Text, themes_);
            if (!selected) {
                ui.text({x, top, w, 25}, "Select a UI element", Palette::muted);
                return;
            }
            static const Options scopes{{"Self", "Self"}, {"Subtree", "Subtree"}, {"Children", "Children"},
                                         {"Descendants", "Descendants"}};
            property(row(), "Style", "style", style_, Type::Text, choices_);
            property(row(), "Scope", "scope", scope_, Type::Text, scopes);
            if (!roles_.empty()) property(row(), "Role", "role", role_, Type::Text, roles_);
            auto section = [&](const Section& data, std::string_view heading) {
                if (!data.rows) return;
                group(heading, data.rows);
                for (const auto& item : data.fields) {
                    auto box = row();
                    if (item.axes.empty()) {
                        property(box, item.label, item.key, item.value, item.type, item.options);
                        continue;
                    }
                    const int indent = std::min(102, w * 2 / 5), cell = (w - indent - 4) / 2;
                    ui.text({x, box.y, indent, box.h}, item.label, Palette::muted);
                    int i = 0;
                    for (const auto& axis : item.axes) {
                        if (i == 2) box = row();
                        Box b{x + indent + (i % 2) * (cell + 4), box.y, cell, box.h};
                        b = InspectorAxes::field(ui, b, i % 2, axis.name);
                        const auto value = std::string_view(item.value).substr(axis.start, axis.length);
                        field.drawBound(ui, b, axis.label, value, [&] {
                            auto bound = actions(value, [&model, id, key = item.key, array = item.value,
                                                   start = axis.start, length = axis.length](const auto& v) {
                                auto updated = array;
                                updated.replace(start, length, v);
                                return model.patch(id, {{key, updated}});
                            });
                            bound.check = [&model, id, key = item.key, i](auto v) { return model.validate(id, key, v, i); };
                            return bound;
                        }, Type::Number, {}, false);
                        ++i;
                    }
                }
            };
            section(transform_, "Rect Transform");
            section(properties_, title.empty() ? "Widget" : title);
            section(bindings_, "Data bindings");
            section(tween_, "Tween  /  Test UI");
        }, footer);
    }
};
}
