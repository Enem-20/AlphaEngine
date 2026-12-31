#pragma once

#include <Alpha/Engine/Authoring/SplineBake.hpp>
#include <Alpha/Engine/Authoring/SplineRails.hpp>

namespace imports {
// Rails share a single ID space. A change to the input set invalidates just
// this batch, including the case where a previously cached file disappears.
class SplineImport {
    using Asset = Authoring::SplineAsset;
    using Bake = Authoring::SplineBake;
    using Kind = Authoring::SplineSettings::Kind;

    static Json::Object placement(const Bake::Object &o, int id) {
        Json::Array parts;
        if (o.collision && o.box.x > 0) {
            parts.emplace_back(Json::Object{{"type", "RigidBody3D"},
                                            {"material", ""},
                                            {"fields", Json::Array{Json::Object{{"name", "fixed"}, {"value", 1}}}}});
            parts.emplace_back(
                Json::Object{{"type", "ColliderSize"},
                             {"material", ""},
                             {"fields", Json::Array{Json::Object{{"name", "width"}, {"value", o.box.x}},
                                                    Json::Object{{"name", "height"}, {"value", o.box.y}},
                                                    Json::Object{{"name", "depth"}, {"value", o.box.z}}}}});
        } else if (o.collision)
            parts.emplace_back(
                Json::Object{{"type", "MeshCollider3D"},
                             {"material", ""},
                             {"fields", Json::Array{Json::Object{{"name", "twoSided"}, {"value", 1}}}}});
        return {{"name", o.name},
                {"id", id},
                {"parent", 0},
                {"role", "Model"},
                {"x", o.x},
                {"y", o.y},
                {"z", o.z},
                {"rx", 0},
                {"ry", o.ry},
                {"rz", 0},
                {"width", 100},
                {"height", 100},
                {"depth", 100},
                {"color", Bake::rgb(o.color)},
                {"model", o.model},
                {"material", o.material},
                {"components", std::move(parts)}};
    }

    static Status prepare(const Path &root, const std::vector<std::string> &keys, Batch &batch) {
        std::vector<Asset> assets;
        for (const auto &key : keys) {
            const auto file = root / path(key);
            batch.dependencies.push_back(file);
            auto bytes = Authoring::assetBytes(file, 1u << 20);
            if (!bytes)
                return fail(key + " / " + bytes.error());
            auto asset = Asset::decode(*bytes);
            if (!asset)
                return fail(key + " / " + asset.error());
            for (auto *reference : {&asset->settings.model, &asset->settings.material}) {
                if (reference->empty())
                    continue;
                auto relative = path("assets/" + *reference);
                std::error_code ec;
                if (!local(root, relative) || !fs::is_regular_file(root / relative, ec))
                    return fail(key + " / Missing referenced asset " + *reference);
                batch.dependencies.push_back(root / relative);
            }
            assets.push_back(std::move(*asset));
        }
        auto header = Authoring::SplineRails::generate(assets);
        if (!header)
            return fail(header.error());
        batch.files["SplinePaths.hpp"] = std::move(*header);
        Json::Object scenes;
        std::set<int> taken;
        for (const auto &asset : assets) {
            if (asset.settings.kind == Kind::Rail)
                continue;
            auto bake = Bake::build(asset);
            if (!bake)
                return fail("Spline " + std::to_string(asset.id) + " / " + bake.error());
            auto &entries = *scenes.try_emplace(asset.scene, Json::Array{}).first->second.getIf<Json::Array>();
            for (const auto &o : bake->objects) {
                int id = Bake::objectId(o.name, [&](int n) { return taken.contains(n); });
                taken.insert(id);
                entries.emplace_back(placement(o, id));
            }
            for (auto &file : bake->files) {
                auto key = "assets/" + file.path;
                std::error_code ec;
                if (fs::exists(root / path(key), ec) && digest(root / path(key)) != hash(file.bytes))
                    return fail("Generated model conflicts with " + key);
                batch.files.emplace(std::move(key), std::move(file.bytes));
            }
        }
        auto data = Json::Codec{}.serialize(scenes);
        if (!data)
            return fail(data.error());
        batch.files["spline-objects.json"] = std::move(*data);
        return {};
    }

  public:
    static Status run(const Path &root, Cache &cache) {
        std::error_code ec;
        const auto folder = root / "assets/splines";
        if (!local(root, "assets/splines"))
            return fail("Symlink in spline path");
        if (!fs::exists(folder, ec) && !ec)
            return {};
        std::vector<std::string> keys;
        for (fs::recursive_directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
            if (it->is_symlink(ec) || ec)
                return fail("Symlink in spline directory");
            if (!it->is_regular_file(ec))
                continue;
            auto name = utf8(it->path().lexically_relative(root));
            if (name.ends_with(".spline.json"))
                keys.push_back(std::move(name));
        }
        if (ec)
            return fail("Cannot enumerate splines");
        if (keys.empty())
            return {};
        std::ranges::sort(keys);
        std::string membership = "spline-bake-v2\n";
        for (const auto &key : keys)
            membership += key + '\n';
        return cache.cook(keys.front(), [&](Batch &batch) { return prepare(root, keys, batch); }, hash(membership));
    }
};
} // namespace imports
