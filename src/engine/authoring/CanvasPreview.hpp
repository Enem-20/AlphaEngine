#pragma once

#include "AssetPaths.hpp"
#include <Alpha/Engine/LuaUI.hpp>
#include <memory>
#include <vector>

namespace Alpha::Engine::Authoring {
#if ALPHA_PORTABLE_LUA && ALPHA_HAS_STATIC_REFLECTION
class CanvasPreview {
    struct Quad {
        UI::Pixels box;
        unsigned rgb;
        const UI::Brush* material{};
        UI::Pixels area{};
        unsigned alpha{};
    };
    struct Capture {
        std::vector<Quad>& quads;
        bool operator()(int x, int y, int w, int h, unsigned rgb) {
            if (quads.size() >= 8192)
                return false;
            quads.push_back({{x, y, w, h}, rgb});
            return true;
        }
        bool paint(const UI::Brush& brush, UI::Pixels area, UI::Pixels crop, unsigned rgba) {
            if (quads.size() >= 8192 || !materialPath(brush.material))
                return false;
            quads.push_back({{crop.x, crop.y, crop.width, crop.height}, rgba >> 8, &brush, area, rgba & 255});
            return true;
        }
    };
    UI::GameCanvas canvas;
    std::vector<std::unique_ptr<UI::LuaScreen>> screens;
    std::vector<Quad> quads;
    int width{}, height{};
    Status layout(const auto& view) {
        if (width == view.w && height == view.h)
            return {};
        std::vector<Quad> next;
        auto result = canvas.frame(view.w, view.h, {}, Capture{next});
        if (result) {
            quads.swap(next);
            width = view.w;
            height = view.h;
        }
        return result;
    }
  public:
    bool empty() const { return quads.empty(); }
    Status open(const auto& code, const std::string& material) {
        width = height = 0;
        auto& screen = screens.emplace_back(std::make_unique<UI::LuaScreen>(canvas));
        if (auto result = screen->setMaterial(material.c_str()); !result) return result;
        return screen->open(code.data(), unsigned(code.size()));
    }
    Status prepare(const auto& view) { return layout(view); }
    Status draw(GameFrame& frame, const auto& view, auto&& available) {
        if (auto status = layout(view); !status) {
            return status;
        }
        UI::PanelPainter painter{frame, view.x, view.y};
        for (const auto& quad : quads) {
            auto [x, y, w, h] = quad.box;
            bool ok = quad.material && available(quad.material->material)
                          ? painter.paint(*quad.material, quad.area, {x, y, w, h}, quad.rgb << 8 | quad.alpha)
                          : painter(x, y, w, h, quad.rgb);
            if (!ok) {
                return fail("UI preview exceeds the draw budget");
            }
        }
        return {};
    }
};
#endif
}
