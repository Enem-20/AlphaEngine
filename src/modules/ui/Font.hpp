#pragma once

#include <Alpha/Engine/Module.hpp>
#include <Alpha/Engine/BitmapFont.hpp>
#include <map>
#include <set>
#include <string_view>
#include <vector>

namespace Alpha::Engine::UI {

class Fonts {
public:
    [[nodiscard]] Status draw(const ResourceAccess& host, std::vector<OverlayQuad>& output,
                              const OverlayQuad& bounds, std::string_view font,
                              std::string_view text, float size, std::string_view align, bool wrapText = false,
                              float cellWidth = 0);

private:
    using Glyph = BitmapFont::Glyph;
    struct Face {
        BitmapFont font;
        const char* texture{};
        std::uint64_t version{}, revision{};
    };
    struct Letter {
        const Glyph* glyph;
        float x;
    };

    Result<const Face*> get(const ResourceAccess& host, std::string_view path);
    Result<Face> parse(std::string_view path, std::string_view data);

    std::map<std::string, Face, std::less<>> faces_;
    std::set<std::string> textures_;
    std::vector<Letter> line_;
    std::vector<std::string_view> wrapped_;
};

}
