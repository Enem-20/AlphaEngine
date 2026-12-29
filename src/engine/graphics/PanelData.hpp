#pragma once

#include <Alpha/Engine/Display2D.hpp>
#include <Alpha/Engine/AdaptiveLayout.hpp>
#include <Alpha/Engine/PanelStyleSheet.hpp>
#include <memory>
#include <optional>
#include <Alpha/Json/Json.hpp>
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <map>
#include <vector>

namespace Alpha::Engine::UI {

struct WidgetSpec {
    using Pair = std::array<float, 2>;
    std::string parent, sprite, text;
    Pair spriteSize{16, 16};
    Pair anchorMin{}, anchorMax{1, 1}, pivot{.5f, .5f}, position{}, sizeDelta{};
    std::array<float, 4> border{}, padding{};
    float fontSize{24}, minFontSize{}, spacing{}, fade{}, align{1}, vertical{256}, alignment{3};
    bool visible{true}, wrapText{true}, expandHeight{}, controlHeight{}, themedButton{};
    unsigned spriteFill{}, color{0xffffffff}, normal{0xffffffff}, highlighted{0xffffffff}, pressed{0xffffffff},
        selected{0xffffffff}, disabled{0xffffffff};

    std::shared_ptr<const Group> group;
    std::optional<Separator> separator;
    Arrangement arrangement;

    WidgetArea content(WidgetArea area, float scale) const {
        if (arrangement.kind) {
            auto box = arrangement.content({area.x, area.y, area.w, area.h}, scale);
            return {box.x, box.y, box.width, box.height};
        }
        if (!group) return area;
        const auto r = decoration::Frame::layout({area.x, area.y, area.w, area.h}, *group, group->title[0], scale).content;
        return {r.x, r.y, r.width, r.height};
    }

    WidgetArea resolve(WidgetArea host, float scale) const {
        auto axis = [&](int i, int size) {
            float lo = size * anchorMin[i] + (position[i] - pivot[i] * sizeDelta[i]) * scale;
            float hi = size * anchorMax[i] + (position[i] + (1 - pivot[i]) * sizeDelta[i]) * scale;
            return std::pair{int(std::round(lo)), int(std::round(hi))};
        };
        auto [l, r] = axis(0, host.w);
        auto [b, t] = axis(1, host.h);
        return {host.x + l, host.y + host.h - t, std::max(0, r - l), std::max(0, t - b)};
    }

    WidgetArea row(WidgetArea host, int index, int count, float childHeight, float scale) const {
        if (count <= 0)
            return {};
        float gap = spacing * scale;
        float room = host.h - (padding[1] + padding[3]) * scale - (count - 1) * gap;
        float slot = expandHeight ? std::max(childHeight * scale, room / count) : childHeight * scale;
        float h = controlHeight ? slot : childHeight * scale;
        float alignY = int(alignment / 3) * .5f;
        float offset = std::max(0.f, room - slot * count) * alignY + (slot - h) * alignY;
        return {host.x + int(padding[0] * scale),
                host.y + int(std::round(padding[1] * scale + index * (slot + gap) + offset)),
                host.w - int((padding[0] + padding[2]) * scale), int(std::round(h))};
    }

    bool read(const Alpha::Json::Value& v, std::string_view theme = {}, const PanelStyleSheet& sheet = {}, bool direct = false) {
        using namespace Alpha::Json;
        const Value* role{};
        if (auto* entry = v.find("role")) {
            const auto* key = entry->getIf<std::string>();
            if (!key) return false;
            if (!key->empty() && (!sheet.roles || !(role = sheet.roles->find(*key)))) return false;
        }
        auto property = [&](const char* key) {
            auto* value = v.find(key);
            return !value && role ? role->find(key) : value;
        };
        auto parse = [&](const Value& value, float& out) {
            if (auto* n = value.getIf<double>())
                out = float(*n);
            else if (auto* i = value.getIf<std::int64_t>())
                out = float(*i);
            else
                return false;
            return std::isfinite(out) && std::abs(out) <= 16384;
        };
        auto field = [&](const char* key, auto& out) {
            using Type = std::remove_cvref_t<decltype(out)>;
            const Value* value = std::is_same_v<Type, unsigned> ? property(key) : v.find(key);
            if (!value)
                return true;
            if constexpr (std::is_same_v<Type, float>)
                return parse(*value, out);
            else if constexpr (std::is_same_v<Type, unsigned>) {
                auto* s = value->getIf<std::string>();
                if (!s || s->size() != 9 || s->front() != '#')
                    return false;
                return std::from_chars(s->data() + 1, s->data() + 9, out, 16).ptr == s->data() + 9;
            } else if constexpr (std::is_same_v<Type, bool> || std::is_same_v<Type, std::string>) {
                if (auto* data = value->getIf<Type>()) {
                    out = *data;
                    return true;
                }
                return false;
            } else {
                auto* data = value->getIf<Alpha::Json::Array>();
                if (!data || data->size() != out.size())
                    return false;
                for (size_t i = 0; i < out.size(); ++i)
                    if (!parse((*data)[i], out[i]))
                        return false;
                return true;
            }
        };
        std::string type;
        if (!field("type", type)) return false;
        const auto* colors = sheet.find(theme);
        if (Arrangement::accepts(type)) {
            arrangement = type == "Grid" ? Arrangement::from(Grid{}) :
                          type == "Row" ? Arrangement::from(Row{}) : Arrangement::from(Flow{});
            if (!field("padding", arrangement.padding) || !field("gap", arrangement.gap)) return false;
            if (type == "Grid") {
                float columns{};
                if (!field("minCellWidth", arrangement.minCellWidth) || !field("columns", columns) ||
                    columns < 0 || columns != std::floor(columns)) return false;
                arrangement.columns = unsigned(columns);
            }
            if (!arrangement.valid()) return false;
        } else if (type == "Group") {
            auto style = std::make_shared<Group>();
            std::string title;
            if (!field("title", title) || title.size() >= sizeof(style->title) || title.contains('\0') ||
                !field("padding", style->padding) || !field("headerHeight", style->headerHeight) ||
                !field("borderWidth", style->borderWidth) || !field("titleSize", style->titleSize) ||
                !field("background", style->background) || !field("borderColor", style->borderColor) ||
                !field("headerColor", style->headerColor) || !field("titleColor", style->titleColor) ||
                style->titleSize <= 0 || style->titleSize > 256 || style->padding < 0 ||
                style->headerHeight < 0 || style->borderWidth < 0) return false;
            std::copy(title.begin(), title.end(), style->title);
            if (colors) colors->apply(*style);
            group = std::move(style);
        } else if (type == "Separator") {
            auto& line = separator.emplace();
            if (!field("vertical", line.vertical) || !field("thickness", line.thickness) ||
                !field("inset", line.inset) || !field("color", line.color) ||
                line.thickness < 0 || line.inset < 0) return false;
        }
        if (!v.getIf<Alpha::Json::Object>() || !field("text", text) || !field("spriteSize", spriteSize) ||
            !field("spriteFill", spriteFill) ||
            !field("parent", parent) || !field("sprite", sprite) || !field("anchorMin", anchorMin) ||
            !field("anchorMax", anchorMax) || !field("pivot", pivot) || !field("position", position) ||
            !field("sizeDelta", sizeDelta) || !field("border", border) || (!group && !arrangement.kind && !field("padding", padding)) ||
            !field("spacing", spacing) || !field("visible", visible) || !field("expandHeight", expandHeight) ||
            !field("controlHeight", controlHeight) || !field("wrapText", wrapText) ||
            !field("minFontSize", minFontSize) || !field("color", color) || !field("fontSize", fontSize) ||
            !field("align", align) || (!separator && !field("vertical", vertical)) || !field("alignment", alignment) ||
            !field("fade", fade) || !field("normal", normal) || !field("highlighted", highlighted) ||
            !field("pressed", pressed) || !field("selected", selected) || !field("disabled", disabled))
            return false;
        if (!sprite.empty() && (!sprite.starts_with("ui/") || sprite.contains("..") || sprite.contains('\\') ||
                                sprite.contains('\0')))
            return false;
        for (int i = 0; i < 2; ++i)
            if (anchorMin[i] < 0 || anchorMax[i] > 1 || anchorMin[i] > anchorMax[i] || pivot[i] < 0 ||
                pivot[i] > 1)
                return false;
        for (auto side : border)
            if (side < 0)
                return false;
        if (spriteSize[0] <= 0 || spriteSize[1] <= 0 || border[0] + border[2] > spriteSize[0] ||
            border[1] + border[3] > spriteSize[1])
            return false;
        if (colors) {
            if (separator) colors->apply(*separator);
            const bool label = type == "Label" || type == "Text" || !text.empty();
            themedButton = type == "Button" || property("normal") || property("highlighted");
            const bool panel = type == "Panel" || property("spriteFill") || (sprite.empty() && property("color"));
            if (direct || panel || label || themedButton)
                colors->panel(*this, label, themedButton);
        }
        return fontSize > 0 && fontSize <= 256 && minFontSize >= 0 && minFontSize <= fontSize && fade >= 0;
    }
};

class PanelData {
    struct Node {
        WidgetSpec spec;
        std::vector<size_t> children;
    };
    std::map<std::string, size_t, std::less<>> names_;
    std::vector<Node> nodes_;
    std::vector<size_t> roots_;
    float pixelScale_{};

    void siblings(const std::vector<size_t>& list, WidgetArea host, float scale,
                  const Arrangement& style, auto visit) const {
        if (!style.kind) {
            for (auto i : list)
                if (!visit(i, nodes_[i].spec.resolve(host, scale))) break;
            return;
        }
        unsigned count = 0;
        if (style.kind == Arrangement::Horizontal)
            for (auto i : list) count += nodes_[i].spec.visible;
        else count = unsigned(list.size());
        LayoutCursor cursor(style, {host.x, host.y, host.w, host.h}, scale, count);
        for (auto i : list) {
            const auto& spec = nodes_[i].spec;
            auto rect = spec.resolve(host, scale);
            if (spec.visible) {
                auto box = cursor.next(rect.w, rect.h);
                rect = {box.x, box.y, box.width, box.height};
            }
            if (!visit(i, rect)) break;
        }
    }

#if ALPHA_PLAY_MODULE && !ALPHA_PS1
    friend class LivePanels;
    bool sameTree(const PanelData& other) const {
        if (names_.size() != other.names_.size()) return false;
        for (const auto& [key, index] : names_)
            if (!other.contains(key) || nodes_[index].spec.parent != other[key].parent) return false;
        return true;
    }
    // Both trees have the same hierarchy and map-ordered keys. Preserve any
    // WidgetSpec references held by the game across a successful style change.
    void refresh(PanelData&& other) {
        pixelScale_ = other.pixelScale_;
        for (size_t i = 0; i < nodes_.size(); ++i)
            nodes_[i].spec = std::move(other.nodes_[i].spec);
    }
#endif
  public:
    float scale(float fallback = 1) const { return pixelScale_ > 0 ? pixelScale_ : fallback; }
#if ALPHA_PLAY_MODULE && !ALPHA_PS1
    bool load(std::string_view data, std::string_view theme = {}, std::string* source = nullptr) {
#else
    bool load(std::string_view data, std::string_view theme = {}) {
#endif
        auto doc = Alpha::Json::Codec{}.parse(data);
        if (!doc)
            return false;
        auto* values = doc->getIf<Alpha::Json::Object>();
        if (!values || values->empty())
            return false;
#if ALPHA_PLAY_MODULE && !ALPHA_PS1
        if (const auto* metadata = doc->find("$liveSource")) {
            auto* path = metadata->getIf<std::string>();
            if (!source || !path || path->empty()) return false;
            *source = *path;
            values->erase("$liveSource");
        }
#endif
        if (values->size() > 1024) return false;
        if (auto* entry = doc->find("$theme")) {
            auto* name = entry->getIf<std::string>();
            if (!name) return false;
            if (theme.empty()) theme = *name;
        }
        PanelStyleSheet sheet;
        if (const auto* definition = doc->find("$style"); definition && !sheet.read(*definition)) return false;
        if (!sheet.accepts(theme)) return false;
        PanelData next;
        next.nodes_.reserve(values->size());
        for (auto& [id, v] : *values) {
            if (id == "$theme" || id == "$style") continue;
            if (id == "$pixelScale") {
                if (auto* real = v.getIf<double>())
                    next.pixelScale_ = float(*real);
                else if (auto* whole = v.getIf<std::int64_t>())
                    next.pixelScale_ = float(*whole);
                else
                    return false;
                if (!(next.pixelScale_ > 0 && next.pixelScale_ <= 16))
                    return false;
                continue;
            }
            if (id.empty())
                return false;
            next.names_.emplace(id, next.nodes_.size());
            auto selected = theme;
            bool direct{};
            if (!sheet.select(*doc, v, selected, direct) || !next.nodes_.emplace_back().spec.read(v, selected, sheet, direct))
                return false;
        }
        if (next.nodes_.empty())
            return false;
        for (size_t i = 0; i < next.nodes_.size(); ++i) {
            const auto& spec = next.nodes_[i].spec;
            auto* p = &spec;
            for (int depth = 0; !p->parent.empty(); ++depth) {
                auto parent = next.names_.find(p->parent);
                if (depth >= 32 || parent == next.names_.end())
                    return false;
                auto& owner = next.nodes_[parent->second];
                if (!depth)
                    owner.children.push_back(i);
                p = &owner.spec;
            }
            if (spec.parent.empty())
                next.roots_.push_back(i);
        }
        *this = std::move(next);
        return true;
    }
    void visit(WidgetArea area, float scale, auto&& draw, bool includeHidden = false) const {
        auto walk = [&](auto&& self, const auto& group, WidgetArea parent, Pixels clip, const Arrangement& style) -> void {
            siblings(group, parent, scale, style, [&](size_t i, WidgetArea bounds) {
                const auto& node = nodes_[i];
                if (!includeHidden && !node.spec.visible) return true;
                if constexpr (requires { draw(node.spec, bounds, clip); }) draw(node.spec, bounds, clip);
                else draw(node.spec, bounds);
                if (node.children.empty()) return true;
                const auto body = node.spec.content(bounds, scale);
                const auto inner = node.spec.group || node.spec.arrangement.kind ?
                    clip.intersect({body.x, body.y, body.w, body.h}) : clip;
                self(self, node.children, body, inner, node.spec.arrangement);
                return true;
            });
        };
        walk(walk, roots_, area, {area.x, area.y, area.w, area.h}, {});
    }
    void each(auto&& visit) const {
        std::vector<std::string_view> names(nodes_.size());
        for (const auto& [name, index] : names_) names[index] = name;
        auto walk = [&](auto&& self, const auto& group) -> void {
            for (auto i : group) {
                visit(names[i], nodes_[i].spec);
                self(self, nodes_[i].children);
            }
        };
        walk(walk, roots_);
    }
    bool contains(std::string_view key) const { return names_.contains(key); }
    const WidgetSpec& operator[](std::string_view key) const {
        static const WidgetSpec empty{};
        auto it = names_.find(key);
        return it == names_.end() ? empty : nodes_[it->second].spec;
    }
    WidgetArea place(std::string_view key, WidgetArea host, float scale,
                     std::string_view adjusted = {}, WidgetArea bounds = {}, Pixels* clip = nullptr) const {
        if (!adjusted.empty() && key == adjusted) return bounds;
        auto& item = (*this)[key];
        if (!item.parent.empty()) {
            const auto& parent = (*this)[item.parent];
            host = parent.content(place(item.parent, host, scale, adjusted, bounds, clip), scale);
            if (clip && (parent.group || parent.arrangement.kind)) *clip = clip->intersect({host.x, host.y, host.w, host.h});
            if (parent.arrangement.kind) {
                WidgetArea result{};
                const auto& children = nodes_[names_.find(item.parent)->second].children;
                siblings(children, host, scale, parent.arrangement, [&](size_t i, WidgetArea rect) {
                    if (&nodes_[i].spec != &item) return true;
                    result = rect;
                    return false;
                });
                return result;
            }
        }
        return item.resolve(host, scale);
    }
};
}
