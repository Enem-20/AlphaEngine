#pragma once

#include "Font.hpp"
#include "Interaction.hpp"

namespace Alpha::Engine::UI::interaction {

struct Caption {
    std::uint64_t revision{};
    Text label;
    std::vector<OverlayQuad> glyphs;
};

struct Painter {
    std::vector<OverlayQuad> quads;
    Fonts fonts;

    static void clip(std::vector<OverlayQuad>& quads, std::size_t first, const Area& bounds) {
        std::size_t out = first;
        for (auto i = first; i < quads.size(); ++i) {
            auto q = quads[i];
            auto crop = Area{q.x, q.y, q.width, q.height}.intersect(bounds);
            if (crop.width <= 0 || crop.height <= 0) continue;
            q.u += (crop.x - q.x) * q.du / q.width;
            q.v += (crop.y - q.y) * q.dv / q.height;
            q.du *= crop.width / q.width;
            q.dv *= crop.height / q.height;
            q.x = crop.x;
            q.y = crop.y;
            q.width = crop.width;
            q.height = crop.height;
            quads[out++] = q;
        }
        quads.resize(out);
    }

    Status paint(const Node& n, Caption& caption, const Input& input, const ResourceAccess& resources,
                 std::uint64_t epoch) {
        const auto& a = n.box.area;
        OverlayQuad quad{n.box.window, a.x, a.y, a.width, a.height};
        auto fill = [&](std::uint32_t color) {
            if ((color & 255) && quad.width > 0) {
                quad.color = color;
                quads.push_back(quad);
            }
        };
        const auto first = quads.size();
        if (n.image && !n.image->texture.empty()) quad.texture = n.image->texture.c_str();
        if (n.button) {
            const auto& b = *n.button;
            fill(!b.interactable ? b.disabled : b.pressed ? b.active :
                 b.hovered || b.focused ? b.highlight : b.normal);
        } else if (n.image) fill(n.image->color);
        quad.texture = nullptr;
        if (n.bar) {
            if (!std::isfinite(n.bar->value)) return fail("UI: invalid progress");
            fill(n.bar->track);
            quad.width *= std::clamp(n.bar->value, 0.f, 1.f);
            fill(n.bar->fill);
            quad.width = a.width;
        }
        if (n.slider) {
            const auto& slider = *n.slider;
            const bool selected = slider.interactable && (input.hovered == n.id ||
                (input.focused && input.focus == n.id));
            const float value = std::clamp(slider.value, 0.f, 1.f);
            quad.height = a.height * .2f;
            quad.y = a.y + (a.height - quad.height) * .5f;
            fill(slider.track);
            quad.width = a.width * value;
            fill(slider.fill);
            quad.width = std::min(a.width, a.height * .38f);
            quad.height = a.height * (selected ? 1.f : .76f);
            quad.x = a.x + (a.width - quad.width) * value;
            quad.y = a.y + (a.height - quad.height) * .5f;
            fill(slider.interactable ? slider.handle : slider.track);
            quad = {n.box.window, a.x, a.y, a.width, a.height};
        }
        clip(quads, first, n.box.clip);
        if (!n.text || n.text->text.empty() || !(n.text->color & 255)) return {};
        const auto& t = *n.text;
        const auto& old = caption.label;
        if (!epoch || epoch != caption.revision || old.size != t.size || old.cellWidth != t.cellWidth || old.color != t.color ||
            old.text != t.text || old.align != t.align || old.font != t.font || old.wrapText != t.wrapText) {
            caption.revision = 0;
            caption.glyphs.clear();
            quad.color = t.color;
            if (auto status = fonts.draw(resources, caption.glyphs, quad, t.font, t.text,
                                         t.size * n.box.scale, t.align, t.wrapText, t.cellWidth * n.box.scale); !status)
                return status;
            clip(caption.glyphs, 0, n.box.clip);
            caption.label = t;
            caption.revision = epoch;
        }
        quads.insert(quads.end(), caption.glyphs.begin(), caption.glyphs.end());
        return {};
    }
};

}
