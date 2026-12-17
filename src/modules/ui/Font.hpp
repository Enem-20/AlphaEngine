#pragma once

#include <Alpha/Engine/Module.hpp>
#include <map>
#include <set>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace Alpha::Engine::UI {

class Fonts {
public:
    [[nodiscard]] Status draw(const ResourceAccess& host, std::vector<OverlayQuad>& output,
                              const OverlayQuad& bounds, std::string_view font,
                              std::string_view text, float size, std::string_view align);

private:
    struct Glyph {
        int x, y, width, height, offsetX, offsetY, advance;
    };
    struct Face {
        int em{}, lineHeight{}, width{}, height{};
        const char* texture{};
        std::uint64_t version{}, revision{};
        std::unordered_map<std::uint32_t, Glyph> glyphs;
        std::unordered_map<std::uint64_t, int> kerning;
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
};

}
