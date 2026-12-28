#pragma once
#include "StyleDraft.hpp"
#include "StyleAssets.hpp"
#include "InspectorBody.hpp"
#include "StageField.hpp"
#include <span>

namespace Editor {
class StyleStage {
    using Sheet = UI::PanelStyleSheet;
    StyleDraft draft_;
    StyleDraft::Fields fields_;
    InspectorBody body_;
    std::string selected_, newName_, channel_, sample_;
    int scroll_{};
    bool palette_{};
    std::function<void(const std::string&)> publish_;

    std::span<const std::string_view> keys() const {
        if (palette_) return Sheet::channels;
        return Sheet::properties;
    }
    void select(std::string name) {
        selected_ = std::move(name);
        fields_ = draft_.fields(palette_, selected_);
        sample_.clear();
        if (!fields_.contains(channel_)) channel_ = fields_.empty() ? "" : fields_.begin()->first;
    }
    void first() {
        auto& list = draft_.entries(palette_);
        select(list.empty() ? "" : list.begin()->first);
        scroll_ = 0;
        body_.reset();
    }
    Status commit(std::string key, const StyleDraft::Fields& fields, bool adding = false) {
        auto next = draft_.update(palette_, key, fields, adding);
        if (!next) return fail(next.error());
        if (auto s = draft_.load(*next); !s) return s;
        select(std::move(key));
        publish_(*next);
        return {};
    }
    Status edit(const std::string& key, std::string value) {
        if (value.empty() && palette_) return fail("Palette colors are required");
        auto next = fields_;
        next[key] = std::move(value);
        return commit(selected_, next);
    }
    static unsigned hex(std::string_view value) {
        unsigned n{};
        std::from_chars(value.data(), value.data() + value.size(), n, 16);
        return n;
    }
    unsigned rgb(std::string_view key, unsigned fallback) const {
        auto it = fields_.find(key);
        if (it == fields_.end()) return fallback;
        std::string_view color = key == channel_ && !sample_.empty() ? sample_ : it->second;
        auto value = hex(color.substr(1, 6));
        if (color.size() == 7) return value;
        unsigned a = hex(color.substr(7)), result{};
        for (unsigned shift : {0, 8, 16})
            result |= ((((value >> shift) & 255) * a + ((fallback >> shift) & 255) * (255 - a)) / 255) << shift;
        return result;
    }
    void channels(Surface& ui, int x, int w, int top) {
        if (channel_.empty()) return;
        const auto original = fields_.at(channel_);
        auto box = ui.group({x - 7, top, w + 14, palette_ ? 122 : 150}, channel_);
        static constexpr std::string_view names[]{"Red", "Green", "Blue", "Alpha"};
        for (int i = 0; i < (palette_ ? 3 : 4); ++i) {
            const int offset = 1 + i * 2;
            auto number = std::to_string(hex(std::string_view(original).substr(offset, 2)));
            auto adjust = [this, original, offset](std::string value, bool preview) -> Status {
                auto n = StyleDraft::channel(value);
                if (!n) return fail(n.error());
                char byte[3];
                std::snprintf(byte, sizeof(byte), "%02x", *n);
                auto color = original;
                color.replace(offset, 2, byte);
                if (!preview) return edit(channel_, color);
                sample_ = color == original ? "" : color;
                return {};
            };
            field.draw(ui, {x, box.y + 28 * i, w, 24}, names[i], number,
                       [adjust](auto v) { return adjust(v, false); }, StageField::Type::Number, {}, true,
                       [adjust](auto v) { return adjust(v, true); },
                       [](std::string_view value) -> Status {
                           auto n = StyleDraft::channel(value);
                           if (!n) return fail(n.error());
                           return {};
                       }, InspectorNumber::integer(0, 255));
        }
    }

  public:
    StageField field;
    std::filesystem::path path;
    Status change(const std::string& text) {
        if (auto s = draft_.load(text); !s) return s;
        if (!draft_.entries(palette_).contains(selected_)) first();
        else select(selected_);
        return {};
    }
    Status open(const CodeDocument& document, auto publish) {
        path = document.path;
        publish_ = std::move(publish);
        return change(document.text);
    }
    void hierarchy(Surface& ui, int w, int bottom) {
        ui.text({8, 42, w - 16, 25}, draft_.name(), Palette::heading);
        for (int i = 0; i < 2; ++i)
            if (ui.button({4 + i * (w / 2), 70, w / 2 - 8, 24}, i ? "Palettes" : "Roles", palette_ == i, !field.active())) {
                palette_ = i;
                first();
            }
        const int rows = std::max(0, (bottom - 102) / 26);
        auto& list = draft_.entries(palette_);
        scroll_ = std::clamp(scroll_ + ui.scroll({0, 98, w, bottom - 98}) * 2, 0, std::max(0, int(list.size()) - rows));
        int row = -scroll_;
        for (auto& [key, data] : list) {
            if (row >= rows) break;
            if (row >= 0 && ui.button({4, 99 + 26 * row, w - 8, 24}, key, key == selected_, !field.active())) select(key);
            ++row;
        }
    }
    bool inspector(Surface& ui, int x, int w, bool dirty) {
        ui.text({x, 44, w, 24}, dirty ? "UI Style *" : "UI Style", Palette::heading);
        ui.text({x, 70, w, 24}, path.filename().string());
        if (ui.button({x, 98, w, 24}, "Open source")) return true;
        ui.text({x, 125, w, 23}, field.error, Palette::error);
        body_.draw(ui, x, w, selected_.empty() ? 255 : 656, [&] {
            auto header = ui.group({x - 7, 150, w + 14, 94}, palette_ ? "New palette" : "New role");
            field.draw(ui, {x, header.y, w, 24}, "Name", newName_, [this](std::string value) -> Status {
                newName_ = std::move(value);
                return {};
            }, StageField::Type::Text, {}, true, nullptr, [this](std::string_view name) {
                return name.empty() ? Status{} : draft_.validateName(palette_, name, true);
            });
            for (int copy = 0; copy < 2; ++copy)
                if (ui.button({x + copy * (w / 2), header.y + 28, w / 2 - 3, 24}, copy ? "Duplicate" : "Add",
                              false, !field.active() && !newName_.empty() && (!copy || !selected_.empty()))) {
                    auto s = commit(newName_, copy ? fields_ : palette_ ? StyleDraft::defaults() :
                                    StyleDraft::Fields{{"color", "#ffffffff"}}, true);
                    if (s) newName_.clear();
                    field.error = s ? "" : s.error();
                }
            if (selected_.empty()) return;
            auto panel = ui.group({x - 7, 252, w + 14, 236}, selected_);
            int y = panel.y;
            for (auto key : keys()) {
                auto it = fields_.find(key);
                const bool present = it != fields_.end();
                if (ui.button({x, y, 24, 24}, present ? ">" : "+", key == channel_, !field.active())) {
                    if (!present) {
                        auto s = edit(std::string(key), "#ffffffff");
                        if (!s) field.error = s.error();
                        else channel_ = key;
                        return;
                    }
                    channel_ = key;
                }
                field.draw(ui, {x + 28, y, w - 28, 24}, key, present ? std::string_view(it->second) : "",
                           [this, key](std::string v) {
                               if (!palette_ && v.size() == 7) v += "ff";
                               return edit(std::string(key), std::move(v));
                           }, StageField::Type::Color, {}, true, nullptr,
                           [this](std::string_view v) { return StyleDraft::color(palette_, v); });
                y += 28;
            }
            channels(ui, x, w, 498);
        });
        return false;
    }
    void preview(Surface& ui, Box region, bool& close) {
        if (ui.button({region.x + 5, region.y + 4, 68, 23}, "Scene")) close = true;
        ui.text({region.x + 86, region.y + 4, region.w - 95, 23}, palette_ ? "Palette preview" : "Role preview", Palette::muted);
        if (region.h < 240 || region.w < 220) return;
        ui.fill({region.x, region.y + 31, region.w, region.h - 31}, Palette::field);
        int w = std::min(480, region.w - 44), x = region.x + (region.w - w) / 2;
        int y = region.y + (region.h - 172) / 2;
        if (selected_.empty()) {
            ui.text({x, y, w, 26}, palette_ ? "Add a palette in the inspector" : "Add a role in the inspector", Palette::muted, true);
            return;
        }
        const bool states = palette_ || fields_.contains("normal") || fields_.contains("pressed") ||
                            fields_.contains("highlighted") || fields_.contains("disabled") || fields_.contains("selected");
        if (!states) {
            ui.text({x, y, w, 24}, selected_, Palette::heading, true);
            for (int i = 0; i < 2; ++i) {
                auto back = i ? 0xeae4dcu : 0x282524u;
                unsigned front = rgb(channel_, back);
                Box tile{x + i * (w / 2 + 4), y + 36, w / 2 - 4, 124};
                ui.rawFill(tile, back);
                ui.text({tile.x, tile.y + 15, tile.w, 26}, "Sample text", front, true);
                ui.rawFill({tile.x + 20, tile.y + 59, tile.w - 40, 44}, front);
            }
            if (!channel_.empty())
                ui.text({x, y + 168, w, 24}, channel_ + "    " + (sample_.empty() ? fields_.at(channel_) : sample_), Palette::muted, true);
            return;
        }
        const unsigned bg = rgb("background", Palette::walnut[Palette::panel]);
        ui.rawFill({x, y, w, 196}, bg);
        ui.outline({x, y, w, 196}, rgb("border", Palette::walnut[Palette::divider]));
        ui.rawFill({x + 1, y + 1, w - 2, 42}, rgb(palette_ ? "surface" : "spriteFill", bg));
        auto contrast = [](unsigned c) { return (c >> 16) * 3 + ((c >> 8) & 255) * 6 + (c & 255) > 1350 ? 0x1c1a19u : 0xf4f0eau; };
        ui.text({x + 12, y + 8, w - 24, 26}, selected_, rgb("text", contrast(rgb("surface", bg))), true);
        auto button = [&](int left, int top, std::string_view title, std::string_view key, unsigned fallback) {
            Box b{left, top, (w - 42) / 2, 49};
            unsigned color = rgb(key, fallback);
            ui.rawFill(b, color);
            if (ui.hover(b)) ui.outline(b, Palette::focus);
            if (ui.click(b) && !field.active() && fields_.contains(key)) channel_ = key;
            ui.text(b, title, rgb("text", contrast(color)), true);
        };
        auto normal = rgb(palette_ ? "accent" : "normal", bg);
        button(x + 16, y + 60, "Normal", palette_ ? "accent" : "normal", normal);
        button(x + w / 2 + 5, y + 60, "Hover", palette_ ? "hover" : "highlighted", normal);
        button(x + 16, y + 122, "Pressed", "pressed", normal);
        button(x + w / 2 + 5, y + 122, "Disabled", palette_ ? "surface" : "disabled", normal);
        if (palette_ && region.h > 289)
            ui.text({x, y + 204, w, 24}, draft_.name() + "_" + selected_, Palette::muted, true);
    }
};
}
