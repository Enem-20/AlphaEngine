#pragma once

#include <Alpha/Engine/Authoring/SplineAsset.hpp>
#include <charconv>
#include <limits>
#include <map>

namespace Alpha::Engine::Authoring {
// The runtime only sees arrays consumed by camera rigs. Bake-only splines do
// not contribute control points, editor settings or a JSON reader to a game.
struct SplineRails {
    static Result<std::string> generate(std::span<const SplineAsset> assets) {
        std::map<unsigned, const SplineAsset*> paths;
        for (const auto& asset : assets) {
            if (auto status = asset.validate(); !status) return fail(status.error());
            if (!paths.emplace(asset.id,&asset).second)
                return fail("Duplicate spline ID " + std::to_string(asset.id));
        }
        std::string out =
            "#pragma once\n#include <Alpha/Engine/Spline3D.hpp>\n"
            "namespace Alpha::Engine::generated {\n"
            "inline Spline3D spline(unsigned id) noexcept {\n    switch (id) {\n";
        auto scalar = [&](float value) {
            char buffer[32];
            auto result = std::to_chars(buffer, buffer+sizeof(buffer), value,
                                        std::chars_format::scientific, std::numeric_limits<float>::max_digits10-1);
            out.append(buffer, result.ptr);
            out += 'f';
        };
        for (auto [id, asset] : paths) {
            if (asset->settings.kind != SplineSettings::Kind::Rail) continue;
            out += "    case " + std::to_string(id) + ": {\n        static constexpr Vec3 points[]{\n";
            for (auto p : asset->points) {
                out += "            {";
                scalar(p.x);
                out += ',';
                scalar(p.y);
                out += ',';
                scalar(p.z);
                out += "},\n";
            }
            out += "        };\n        return {points, ";
            out += asset->closed ? "true, " : "false, ";
            out += asset->smooth ? "true" : "false";
            out += "};\n    }\n";
        }
        out += "    default: return {};\n    }\n}\n}\n";
        return out;
    }
};
} // namespace Alpha::Engine::Authoring
