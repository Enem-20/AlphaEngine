#pragma once

#include <Alpha/Contracts/Result.hpp>
#include <Alpha/Engine/Authoring/AssetPaths.hpp>
#include <Alpha/Engine/Spline3D.hpp>
#include <Alpha/Json/Json.hpp>
#include <array>
#include <vector>

namespace Alpha::Engine::Authoring {
struct SplineSettings {
    enum class Kind { Rail, Road, Bridge, Fence, Scatter };
    static constexpr std::array<std::string_view, 5> kinds{"rail", "road", "bridge", "fence", "scatter"};
    Kind kind{Kind::Rail};
    float width{3}, height{1}, spacing{2}, thickness{.2f};
    bool collision{true};
    std::string model, material;
    unsigned color{0xffffff};
    bool operator==(const SplineSettings&) const = default;

    Status validate() const {
        if (unsigned(kind) >= kinds.size()) return fail("Unknown spline kind");
        if (!(width >= .05f && width <= 100 && height >= .05f && height <= 100 &&
              spacing >= .05f && spacing <= 100 && thickness >= .02f && thickness <= 10))
            return fail("Width, height and spacing must be 0.05 to 100 and thickness 0.02 to 10");
        if (kind == Kind::Bridge && thickness >= width)
            return fail("Bridge thickness must be smaller than its width");
        if (color > 0xffffff || !materialPath(material)) return fail("Invalid spline color or material path");
        if ((!model.empty() || kind == Kind::Scatter) && !modelPath(model))
            return fail("Select a model in models/ for placement along the spline");
        return {};
    }
};

struct SplineAsset {
    static constexpr unsigned maxPoints = 512;
    unsigned id{1};
    std::string scene;
    std::vector<Vec3> points;
    bool smooth{true}, closed{};
    SplineSettings settings;

    Spline3D path() const noexcept { return {points, closed, smooth}; }
    Status validate() const {
        if (!id || id > 0x7fffffffu) return fail("Spline ID must be 1 to 2147483647");
        if (scene.empty() || scene.size() > 31 || scene.contains('\0')) return fail("Select a scene for this spline");
        if (points.size() > maxPoints || !path().valid())
            return fail("Use 2 to 512 points (3 or more for a loop) with no coincident neighbours");
        for (auto p : points)
            if (std::abs(p.x) > 1000 || std::abs(p.y) > 1000 || std::abs(p.z) > 1000)
                return fail("Spline coordinates must be between -1000 and 1000");
        return settings.validate();
    }
    Result<std::string> encode() const {
        using namespace Alpha::Json;
        using Object = Alpha::Json::Object;
        if (auto status = validate(); !status) return fail(status.error());
        Array vertices;
        vertices.reserve(points.size());
        for (auto p : points) vertices.emplace_back(Array{p.x,p.y,p.z});
        const auto& s = settings;
        Object parameters{{"kind",s.kinds[unsigned(s.kind)]},{"width",s.width},{"height",s.height},
                          {"spacing",s.spacing},{"thickness",s.thickness},{"collision",s.collision},
                          {"model",s.model},{"material",s.material},{"color",s.color}};
        return Codec{}.serialize(Object{{"version",1},{"id",id},{"scene",scene},{"smooth",smooth},
            {"closed",closed},{"points",std::move(vertices)},{"settings",std::move(parameters)}});
    }

    static Result<SplineAsset> decode(std::string_view text) {
        using namespace Alpha::Json;
        if (text.size() > 256u*1024) return fail("Spline document exceeds 256 KiB");
        auto root = Codec{}.parse(text);
        if (!root) return fail(root.error());
        SplineAsset result;
        auto* geometry = root->find("points");
        auto* vertices = geometry ? geometry->getIf<Array>() : nullptr;
        auto* settings = root->find("settings");
        unsigned version{};
        if (!vertices || vertices->size() > maxPoints || !settings || !read(*root, "version", version) ||
            version != 1 || !read(*root, "id", result.id) || !read(*root, "scene", result.scene) ||
            !read(*root, "smooth", result.smooth, true) || !read(*root, "closed", result.closed, true))
            return fail("Invalid spline metadata or point count");
        result.points.reserve(vertices->size());
        for (const auto& point : *vertices) {
            auto* coordinates = point.getIf<Array>();
            auto& p = result.points.emplace_back();
            if (!coordinates || coordinates->size() != 3 || !number((*coordinates)[0], p.x) ||
                !number((*coordinates)[1], p.y) || !number((*coordinates)[2], p.z))
                return fail("Expected a numeric [x,y,z] for every spline point");
        }
        auto& s = result.settings;
        std::string kind;
        if (!read(*settings, "kind", kind) || !read(*settings, "width", s.width, true) ||
            !read(*settings, "height", s.height, true) || !read(*settings, "spacing", s.spacing, true) ||
            !read(*settings, "thickness", s.thickness, true) || !read(*settings, "collision", s.collision, true) ||
            !read(*settings, "color", s.color, true) || !read(*settings, "model", s.model, true) ||
            !read(*settings, "material", s.material, true)) return fail("Invalid spline settings");
        s.kind = SplineSettings::Kind(std::ranges::find(s.kinds, kind) - s.kinds.begin());
        if (auto status = result.validate(); !status) return fail(status.error());
        return result;
    }

private:
    static bool number(const Alpha::Json::Value& value, float& out) {
        double number{};
        if (auto* x = value.getIf<double>()) number = *x;
        else if (auto* n = value.getIf<std::int64_t>()) number = double(*n);
        else return false;
        if (!(std::abs(number) <= 1000)) return false;
        out = float(number);
        return true;
    }
    template<class T>
    static bool read(const Alpha::Json::Value& object, std::string_view key, T& out, bool optional = false) {
        auto* value = object.find(key);
        if (!value) return optional;
        if constexpr (std::is_same_v<T, float>) return number(*value, out);
        else if constexpr (std::is_same_v<T, unsigned>) {
            auto* n = value->getIf<std::int64_t>();
            if (!n || *n < 0 || *n > 0x7fffffff) return false;
            out = unsigned(*n);
        } else {
            auto* v = value->getIf<T>();
            if (!v) return false;
            out = *v;
        }
        return true;
    }
};
} // namespace Alpha::Engine::Authoring
