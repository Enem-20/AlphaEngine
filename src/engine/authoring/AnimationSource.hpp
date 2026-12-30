#pragma once

#include <Alpha/Engine/AnimationFile.hpp>
#include <Alpha/Engine/AnimationSkin.hpp>
#include <Alpha/Engine/Authoring/AssetInput.hpp>
#include <map>

namespace Alpha::Engine::Authoring {
struct AnimationPart {
    std::string material;
    std::vector<Animation::Joint> joints;
    std::vector<Animation::Weights> weights;
    std::vector<ModelVertex> vertices;
    std::vector<std::uint32_t> indices;
    float baseColor[4]{1,1,1,1};
    unsigned image{~0u};
    std::string defaultMaterial;
    // Only a reduced part carries the mapping from the next finer mesh.
    std::vector<unsigned> remap;
    std::vector<unsigned> sourceBones;
    Animation::Skin skin() const { return {joints,weights,vertices,indices}; }
};
struct AnimationSource {
    static constexpr std::size_t byteBudget = 64 * 1024 * 1024, maxVertices = 262144;
    Animation::Asset asset;
    std::vector<AnimationPart> parts;
    std::vector<std::filesystem::path> dependencies;
    std::map<unsigned,std::string> textures;
    Result<std::string> external(const std::filesystem::path& directory,std::string_view name,
                                 bool uri,std::size_t limit) {
        auto path=assetDependency(directory,name,uri);
        if (!path) return fail(path.error());
        auto result=assetBytes(*path,limit);
        if (result) dependencies.push_back(*path);
        return result;
    }
    Status loadTextures(auto&& read) {
        std::size_t remaining=byteBudget;
        for (auto& part : parts) {
            if (part.image==~0u || textures.contains(part.image)) continue;
            auto data=read(part.image,remaining);
            if (!data) return fail(data.error());
            if (data->size()>remaining || imageExtension(*data).empty())
                return fail("Expected a base color PNG, JPEG or BMP within the texture budget");
            remaining-=data->size();
            textures.emplace(part.image,std::move(*data));
        }
        return {};
    }
    bool staticMesh{};
    std::size_t vertexCount{}, indexCount{};
    bool reservePart(std::size_t v, std::size_t i) {
        if (!v || !i || parts.size() >= 1024 || v > maxVertices-vertexCount || i > 6*maxVertices-indexCount)
            return false;
        vertexCount += v;
        indexCount += i;
        return true;
    }
    Animation::Skin skin(unsigned part = 0) const {
        return part < parts.size() ? parts[part].skin() : Animation::Skin{};
    }
    static Result<std::string> bytes(const std::filesystem::path& path, std::size_t budget = byteBudget) {
        return assetBytes(path,budget);
    }
    static bool normalize(Animation::Weights& w) {
        float total{};
        for (float f : w.values) {
            if (!(f >= 0)) return false;
            total += f;
        }
        if (!(total > 0) || !std::isfinite(total)) return false;
        for (auto& n : w.values) n /= total;
        return true;
    }
    static std::string unique(const auto& items, std::string_view preferred, std::string_view fallback) {
        std::string base = std::string(preferred.empty() ? fallback : preferred.substr(0,96));
        auto name = base;
        for (unsigned i = 2; std::ranges::any_of(items,[&](auto& item){return item.name == name;}); ++i)
            name = base+" "+std::to_string(i);
        return name;
    }
    static void unwrap(Vec3& xyz, Vec3 reference) {
        auto adjust = [](float& value, float previous) {
            value += 360.f * std::round((previous - value) / 360.f);
        };
        adjust(xyz.x,reference.x);
        adjust(xyz.y,reference.y);
        adjust(xyz.z,reference.z);
        Vec3 alt{xyz.x+180,180-xyz.y,xyz.z+180};
        adjust(alt.x,reference.x);
        adjust(alt.y,reference.y);
        adjust(alt.z,reference.z);
        auto distance = [&](Vec3 a) {
            auto v = Animation::motion::sub(a,reference);
            return Animation::motion::dot(v,v);
        };
        if (distance(alt) < distance(xyz)) xyz = alt;
    }
    Result<AnimationSource> finish() && {
        if (asset.clips.empty()) asset.clips.push_back({"Bind",1,true,{}});
        if (auto result = Animation::File::validate(asset); !result) return fail(result.error());
        auto finite = [](Vec3 v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); };
        for (auto& part : parts) {
            if (!part.skin().valid(unsigned(asset.bones.size()))) return fail("Invalid skin binding");
            for (auto& joint : part.joints) {
                const auto& m = joint.inverse;
                if (!finite(m.x) || !finite(m.y) || !finite(m.z) || !finite(m.origin))
                    return fail("Invalid inverse bind matrix");
            }
            for (auto& v : part.vertices)
                if (!finite({v.x,v.y,v.z}) || !finite({v.nx,v.ny,v.nz}) || !std::isfinite(v.u) || !std::isfinite(v.v))
                    return fail("Invalid skin vertex");
        }
        return std::move(*this);
    }
};
}
