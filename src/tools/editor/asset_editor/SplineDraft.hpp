#pragma once
#include <Alpha/Engine/Authoring/SplineBake.hpp>
#include <functional>
#include <set>
#include <Alpha/Engine/Authoring/AssetInput.hpp>

namespace Editor {
// The text document owns history. A drag mutates only its handle until
// release, so a bad shape or Escape never has to roll back document edits.
class SplineDraft {
    using Asset = Authoring::SplineAsset;
    Asset asset_;
    std::vector<Vec3> markers_;
    unsigned selected_{};
    std::function<void(const std::string &)> publish_;
    std::string summary_, warning_;

    void measure() {
        auto baked = Authoring::SplineBake::build(asset_);
        markers_.clear();
        if (baked && asset_.settings.kind == Authoring::SplineSettings::Kind::Scatter) {
            for (const auto &item : baked->objects)
                markers_.push_back({item.x * .01f, item.y * .01f, item.z * .01f});
        }
        warning_ = baked ? "" : baked.error();
        summary_ = !baked ? ""
                   : asset_.settings.kind == Authoring::SplineSettings::Kind::Rail
                       ? "Camera path   ID " + std::to_string(asset_.id)
                       : std::to_string(baked->objects.size()) + " objects   " + std::to_string(baked->triangles) +
                             " triangles";
    }

  public:
    static Result<std::string> create(const std::filesystem::path &folder, std::string_view scene, Vec3 center) {
        namespace fs = std::filesystem;
        std::set<unsigned> ids;
        std::error_code ec;
        if (fs::exists(folder, ec)) {
            if (fs::is_symlink(folder, ec) || ec)
                return fail("Invalid spline folder");
            for (fs::recursive_directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
                if (it->is_symlink(ec) || ec)
                    return fail("Symbolic link in spline folder");
                if (!it->is_regular_file(ec) || !it->path().generic_string().ends_with(".spline.json"))
                    continue;
                auto text = Authoring::assetBytes(it->path(), 256u * 1024);
                if (!text)
                    return fail(text.error());
                auto existing = Asset::decode(*text);
                if (!existing)
                    return fail(it->path().filename().string() + " / " + existing.error());
                ids.insert(existing->id);
            }
        }
        if (ec)
            return fail(ec.message());
        Asset spline;
        spline.scene = scene;
        while (ids.contains(spline.id))
            ++spline.id;
        spline.points = {{center.x - 1, center.y, center.z}, {center.x + 1, center.y, center.z}};
        return spline.encode();
    }

    std::span<const Vec3> markers() const { return markers_; }
    const Asset &asset() const { return asset_; }
    unsigned selected() const { return selected_; }
    const std::string &summary() const { return summary_; }
    const std::string &warning() const { return warning_; }
    void select(unsigned i) {
        if (i < asset_.points.size())
            selected_ = i;
    }
    Status load(const std::string &text) {
        auto parsed = Asset::decode(text);
        if (!parsed)
            return fail(parsed.error());
        asset_ = std::move(*parsed);
        selected_ = std::min(selected_, unsigned(asset_.points.size() - 1));
        measure();
        return {};
    }
    Status open(const std::string &text, auto publish) {
        publish_ = std::move(publish);
        return load(text);
    }
    Status edit(auto change) {
        Asset next = asset_;
        change(next);
        auto text = next.encode();
        if (!text)
            return fail(text.error());
        asset_ = std::move(next);
        selected_ = std::min(selected_, unsigned(asset_.points.size() - 1));
        measure();
        publish_(*text);
        return {};
    }
    Status add(Vec3 p) {
        auto status = edit([&](Asset &a) { a.points.push_back(p); });
        if (status)
            select(unsigned(asset_.points.size() - 1));
        return status;
    }
    Status move(Vec3 p) {
        return edit([&](Asset &a) { a.points[selected_] = p; });
    }
    Status insert() {
        const auto path = asset_.path();
        const auto before = std::min(selected_, path.segments() - 1);
        const auto p = path.position((before + .5f) / path.segments());
        auto status = edit([&](Asset &a) { a.points.insert(a.points.begin() + before + 1, p); });
        if (status)
            select(before + 1);
        return status;
    }
    Status remove() {
        return edit([&](Asset &a) { a.points.erase(a.points.begin() + selected_); });
    }
    Status reorder(int dir) {
        const int to = int(selected_) + dir;
        if (to < 0 || to >= int(asset_.points.size()))
            return fail("Point outside path");
        auto status = edit([&](Asset &a) { std::swap(a.points[selected_], a.points[to]); });
        if (status)
            select(to);
        return status;
    }
};
} // namespace Editor
