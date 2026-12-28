#pragma once

#include <Alpha/Contracts/Result.hpp>
#include <Alpha/Engine/Authoring/AssetPaths.hpp>
#include <Alpha/Json/Json.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <string_view>
#include <vector>

namespace Alpha::Engine::Authoring {
enum class TerrainTool { Raise, Lower, Smooth, Flatten, Paint };

struct TerrainLayer {
    std::string material;
    unsigned color{0xffffff};
    bool vegetation{};
    bool operator==(const TerrainLayer&) const = default;
};

// Heights live on shared vertices. A material belongs to a cell, so painting
// never creates ambiguous ownership or overlapping geometry along a seam.
struct Terrain {
    static constexpr unsigned minCells = 4, maxCells = 128, minTile = 4, maxTile = 16;
    unsigned cells{16}, tile{8}, seed{1};
    float pitch{1}, originX{-8}, originY{}, originZ{-8};
    float grass{.25f}, trees{.025f}, medium{24}, distant{60};
    bool collision{true};
    std::array<TerrainLayer, 4> layers{{
        {"", 0x809456, true}, {"", 0x996948, false}, {"", 0x92887d, false}, {"", 0xd4bf8c, false}
    }};
    std::vector<float> heights = std::vector<float>((cells+1)*(cells+1));
    std::vector<unsigned char> paint = std::vector<unsigned char>(cells*cells);

    bool operator==(const Terrain&) const = default;
    bool valid() const { return bool(validate()); }
    Status validate() const {
        if (!grid()) return fail("Terrain needs 4 to 128 cells per side and matching height and paint maps");
        if (tile < minTile || tile > maxTile) return fail("Tile side must be between 4 and 16 cells");
        if (!(pitch >= .05f && pitch <= 100)) return fail("Cell size must be between 0.05 and 100");
        if (!(grass >= 0 && grass <= 1 && trees >= 0 && trees <= 1))
            return fail("Grass and tree densities must be between 0 and 1");
        if (!(medium > 0 && distant > medium && distant <= 1000000))
            return fail("LOD distances must increase from zero to at most 1000000");
        for (float value : {originX, originY, originZ})
            if (!(std::abs(value) <= 100000)) return fail("Terrain origin exceeds 100000 units");
        for (float y : heights)
            if (!(std::abs(y) <= maxHeight)) return fail("Terrain height exceeds 10000 units");
        for (auto layer : paint)
            if (layer >= layers.size()) return fail("Terrain paint refers to an unknown layer");
        for (const auto& layer : layers)
            if (layer.color > 0xffffff || !materialPath(layer.material))
                return fail("Use RGB colors and materials/*.mat paths or an empty material name");
        return {};
    }

    // Interpolate the rendered triangles, including the diagonal shared by
    // collision and vegetation. Arguments are in grid coordinates.
    float height(float x, float z) const {
        if (!grid() || !std::isfinite(x) || !std::isfinite(z)) return 0;
        x = std::clamp(x, 0.f, float(cells));
        z = std::clamp(z, 0.f, float(cells));
        const auto i = std::min(unsigned(x), cells-1), j = std::min(unsigned(z), cells-1);
        const auto k = i + j * (cells+1);
        const float u = x-i, v = z-j;
        const float a = heights[k], b = heights[k+1], c = heights[k+cells+1], d = heights[k+cells+2];
        if (u+v <= 1) return a + (b-a)*u + (c-a)*v;
        return d + (c-d)*(1-u) + (b-d)*(1-v);
    }

    bool ground(float x, float z, float& y) const {
        if (!grid() || !(pitch > 0)) return false;
        x = (x-originX)/pitch;
        z = (z-originZ)/pitch;
        if (!(x >= 0 && z >= 0 && x <= cells && z <= cells)) return false;
        y = originY + height(x,z);
        return true;
    }

    Status resize(unsigned side) {
        if (side < minCells || side > maxCells || !grid()) return fail("Terrain side must be between 4 and 128 cells");
        if (side == cells) return {};
        const float scale = float(cells)/side;
        std::vector<float> next((side+1)*(side+1));
        std::vector<unsigned char> colors(side*side);
        for (unsigned j=0; j<=side; ++j)
            for (unsigned i=0; i<=side; ++i) {
                next[j*(side+1)+i] = height(i*scale,j*scale);
                if (i < side && j < side)
                    colors[j*side+i] = paint[unsigned((j+.5f)*scale)*cells+unsigned((i+.5f)*scale)];
            }
        cells = side;
        heights.swap(next);
        paint.swap(colors);
        return {};
    }

    bool brush(TerrainTool tool, float x, float z, float radius, float strength,
               unsigned layer = 0, float target = 0) {
        if (!grid() || !(x >= 0 && z >= 0 && x <= cells && z <= cells && radius > 0 && radius <= 2*maxCells &&
            strength > 0 && std::isfinite(strength) && std::isfinite(target)) || layer >= layers.size()) return false;
        const bool coloring = tool == TerrainTool::Paint;
        const int last = int(cells)-coloring;
        const float offset = coloring ? .5f : 0.f;
        const int x0 = std::max(0, int(x-radius-offset)), z0 = std::max(0, int(z-radius-offset));
        const int x1 = std::min(last,int(x+radius)), z1 = std::min(last,int(z+radius));
        // Read a snapshot of the brush footprint for symmetric smoothing. A
        // single in-place pass would smear heights towards the bottom right.
        std::vector<float> result;
        if (tool == TerrainTool::Smooth) result.reserve((x1-x0+1)*(z1-z0+1));
        bool changed = false;
        for (int j=z0; j<=z1; ++j)
            for (int i=x0; i<=x1; ++i) {
                const auto dx = i+offset-x, dz = j+offset-z;
                const auto weight = std::max(0.f,1-(dx*dx+dz*dz)/(radius*radius));
                if (coloring) {
                    auto& slot = paint[j*cells+i];
                    if (weight > 0 && slot != layer) { slot = static_cast<unsigned char>(layer); changed = true; }
                    continue;
                }
                auto& sample = heights[j*(cells+1)+i];
                float next = sample;
                if (tool == TerrainTool::Raise || tool == TerrainTool::Lower)
                    next += (tool == TerrainTool::Raise ? strength : -strength)*weight;
                else if (tool == TerrainTool::Smooth || tool == TerrainTool::Flatten) {
                    float aim = target;
                    if (tool == TerrainTool::Smooth) {
                        aim = 0;
                        int count{};
                        for (int b=std::max(0,j-1); b<=std::min(j+1,last); ++b)
                            for (int a=std::max(0,i-1); a<=std::min(i+1,last); ++a) {
                                aim += heights[b*(cells+1)+a];
                                ++count;
                            }
                        aim /= count;
                    }
                    next += (aim-sample)*std::min(1.f,strength*weight);
                }
                next = std::clamp(next,-maxHeight,maxHeight);
                changed |= next != sample;
                if (tool == TerrainTool::Smooth) result.push_back(next);
                else sample = next;
            }
        if (tool == TerrainTool::Smooth)
            for (int j=z0; j<=z1; ++j)
                std::copy_n(result.data()+(j-z0)*(x1-x0+1),x1-x0+1,heights.data()+j*(cells+1)+x0);
        return changed;
    }

    Result<std::string> encode() const {
        if (auto s=validate(); !s) return fail(s.error());
        using namespace Alpha::Json;
        Array maps, values, colors;
        for (const auto& layer : layers)
            maps.emplace_back(Alpha::Json::Object{{"material",layer.material},{"color",layer.color},{"vegetation",layer.vegetation}});
        values.reserve(heights.size());
        colors.reserve(paint.size());
        for (auto n : heights) values.emplace_back(n);
        for (auto n : paint) colors.emplace_back(n);
        return Codec{}.serialize(Alpha::Json::Object{{"version",1},{"cells",cells},{"tile",tile},{"seed",seed},{"pitch",pitch},
            {"originX",originX},{"originY",originY},{"originZ",originZ},{"grass",grass},{"trees",trees},
            {"medium",medium},{"distant",distant},{"collision",collision},{"layers",std::move(maps)},
            {"heights",std::move(values)},{"paint",std::move(colors)}});
    }

    static Result<Terrain> decode(std::string_view text) {
        using namespace Alpha::Json;
        if (text.size() > 2u*1024*1024) return fail("Terrain document exceeds 2 MiB");
        auto doc = Codec{}.parse(text);
        if (!doc) return fail(doc.error());
        auto integer = [](const Value* v) -> std::int64_t {
            if (v) if (auto* n=v->getIf<std::int64_t>()) return *n;
            return -1;
        };
        auto number = [](const Value* v) {
            if (v) {
                if (auto* n=v->getIf<double>()) return float(*n);
                if (auto* n=v->getIf<std::int64_t>()) return float(*n);
            }
            return -1.e30f;
        };
        auto array = [](const Value* v) { return v ? v->getIf<Array>() : nullptr; };
        Terrain t;
        const auto side = integer(doc->find("cells")), size = integer(doc->find("tile")), random = integer(doc->find("seed"));
        auto* collision = doc->find("collision");
        auto* layers = array(doc->find("layers"));
        auto* heights = array(doc->find("heights"));
        auto* paint = array(doc->find("paint"));
        if (integer(doc->find("version")) != 1 || side < minCells || side > maxCells || size < minTile || size > maxTile ||
            random < 0 || random > 0xffffffffLL || !collision || !collision->getIf<bool>() ||
            !layers || layers->size() != t.layers.size() || !heights || heights->size() != unsigned((side+1)*(side+1)) ||
            !paint || paint->size() != unsigned(side*side)) return fail("Invalid terrain data or dimensions");
        t.cells = unsigned(side);
        t.tile = unsigned(size);
        t.seed = unsigned(random);
        t.collision = *collision->getIf<bool>();
        t.pitch = number(doc->find("pitch"));
        t.originX = number(doc->find("originX"));
        t.originY = number(doc->find("originY"));
        t.originZ = number(doc->find("originZ"));
        t.grass = number(doc->find("grass"));
        t.trees = number(doc->find("trees"));
        t.medium = number(doc->find("medium"));
        t.distant = number(doc->find("distant"));
        for (unsigned i=0; i<t.layers.size(); ++i) {
            const auto& data=(*layers)[i];
            const auto* material=data.find("material");
            const auto* vegetation=data.find("vegetation");
            const auto color=integer(data.find("color"));
            if (!material || !material->getIf<std::string>() || !vegetation || !vegetation->getIf<bool>() ||
                color < 0 || color > 0xffffff) return fail("Invalid terrain layer");
            t.layers[i]={*material->getIf<std::string>(),unsigned(color),*vegetation->getIf<bool>()};
        }
        t.heights.clear();
        t.paint.clear();
        for (const auto& v : *heights) t.heights.push_back(number(&v));
        for (const auto& v : *paint) {
            auto n=integer(&v);
            if (n<0 || n>=int(t.layers.size())) return fail("Invalid terrain layer index");
            t.paint.push_back(static_cast<unsigned char>(n));
        }
        if (auto s=t.validate(); !s) return fail(s.error());
        return t;
    }

private:
    static constexpr float maxHeight = 10000;
    bool grid() const {
        return cells>=minCells && cells<=maxCells && heights.size()==(cells+1)*(cells+1) && paint.size()==cells*cells;
    }
};
} // namespace Alpha::Engine::Authoring
