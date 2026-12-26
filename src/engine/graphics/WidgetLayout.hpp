#pragma once

#include <Alpha/Engine/Display2D.hpp>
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
    bool visible{true}, wrapText{true}, expandHeight{}, controlHeight{};
    unsigned spriteFill{}, color{0xffffffff}, normal{0xffffffff}, highlighted{0xffffffff}, pressed{0xffffffff},
        selected{0xffffffff}, disabled{0xffffffff};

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

    bool read(const Alpha::Json::Value& v) {
        using namespace Alpha::Json;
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
            auto* value = v.find(key);
            if (!value)
                return true;
            using Type = std::remove_cvref_t<decltype(out)>;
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
        if (!v.getIf<Alpha::Json::Object>() || !field("text", text) || !field("spriteSize", spriteSize) ||
            !field("spriteFill", spriteFill) ||
            !field("parent", parent) || !field("sprite", sprite) || !field("anchorMin", anchorMin) ||
            !field("anchorMax", anchorMax) || !field("pivot", pivot) || !field("position", position) ||
            !field("sizeDelta", sizeDelta) || !field("border", border) || !field("padding", padding) ||
            !field("spacing", spacing) || !field("visible", visible) || !field("expandHeight", expandHeight) ||
            !field("controlHeight", controlHeight) || !field("wrapText", wrapText) ||
            !field("minFontSize", minFontSize) || !field("color", color) || !field("fontSize", fontSize) ||
            !field("align", align) || !field("vertical", vertical) || !field("alignment", alignment) ||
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
        return fontSize > 0 && fontSize <= 256 && minFontSize >= 0 && minFontSize <= fontSize && fade >= 0;
    }
};

class WidgetLayout {
    struct Node {
        WidgetSpec spec;
        std::vector<size_t> children;
    };
    std::map<std::string, size_t, std::less<>> names_;
    std::vector<Node> nodes_;
    std::vector<size_t> roots_;
    float pixelScale_{};

  public:
    float scale(float fallback = 1) const { return pixelScale_ > 0 ? pixelScale_ : fallback; }
    bool load(std::string_view data) {
        auto doc = Alpha::Json::Codec{}.parse(data);
        if (!doc)
            return false;
        auto* values = doc->getIf<Alpha::Json::Object>();
        if (!values || values->empty() || values->size() > 1024)
            return false;
        WidgetLayout next;
        next.nodes_.reserve(values->size());
        for (auto& [id, v] : *values) {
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
            if (!next.nodes_.emplace_back().spec.read(v))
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
    void visit(WidgetArea area, float scale, auto&& draw) const {
        auto walk = [&](auto&& self, const auto& group, WidgetArea parent) -> void {
            for (auto i : group) {
                const auto& node = nodes_[i];
                if (!node.spec.visible)
                    continue;
                auto bounds = node.spec.resolve(parent, scale);
                draw(node.spec, bounds);
                self(self, node.children, bounds);
            }
        };
        walk(walk, roots_, area);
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
                     std::string_view adjusted = {}, WidgetArea bounds = {}) const {
        if (!adjusted.empty() && key == adjusted) return bounds;
        auto& item = (*this)[key];
        if (!item.parent.empty())
            host = place(item.parent, host, scale, adjusted, bounds);
        return item.resolve(host, scale);
    }
};
}
