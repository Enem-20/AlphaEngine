#pragma once

#include <Alpha/Engine/Authoring/AnimationSource.hpp>
#include <Alpha/Engine/StaticMeshLod.hpp>
#include <numeric>

namespace Alpha::Engine::Authoring {

// Import-time reduction shared by the asset compiler and the live preview.
// The game sees immutable spans and needs no mesh or hierarchy builder.
class CharacterLodBake {
    using Asset = Animation::Asset;

    static std::vector<int> skeleton(Asset& reduced, std::span<const AnimationPart> parts) {
        const auto size = reduced.bones.size();
        std::vector<double> score(size, 1);
        for (const auto& p : parts)
            for (auto& w : p.weights)
                for (unsigned k = 0; k < 4; ++k)
                    score[p.joints[w.joints[k]].bone] += w.values[k];

        // Rank by total influence of a subtree. A parent always precedes
        // its children. Preserve all roots, IK chains and procedural inputs.
        constexpr auto required = std::numeric_limits<double>::infinity();
        if (reduced.motionRoot >= 0) score[reduced.motionRoot] = required;
        for (auto& f : reduced.feet) score[f.bone] = required;
        for (auto& b : reduced.bodies) score[b.bone] = required;
        for (auto& l : reduced.layers) score[l.bone] = required;
        for (auto i = size; i-- > 0;) {
            const auto parent = reduced.bones[i].parent;
            if (parent < 0) score[i] = required;
            else score[parent] += score[i];
        }
        std::vector<unsigned> order(size);
        std::iota(order.begin(), order.end(), 0u);
        std::stable_sort(order.begin(), order.end(), [&](unsigned a, unsigned b) { return score[a] > score[b]; });
        std::vector<int> map(size,-1);
        for (unsigned i = 0; i < size && (i < (size+1)/2 || score[order[i]] == required); ++i)
            map[order[i]] = 0;

        unsigned count{};
        for (unsigned i = 0; i < size; ++i) {
            if (map[i] < 0) continue;
            if (i != count) reduced.bones[count] = std::move(reduced.bones[i]);
            auto& parent = reduced.bones[count].parent;
            if (parent >= 0) parent = map[parent];
            map[i] = int(count++);
        }
        reduced.bones.resize(count);
        for (auto& clip : reduced.clips) {
            std::erase_if(clip.tracks,[&](const auto& t) { return map[t.bone] < 0; });
            for (auto& t : clip.tracks) t.bone = unsigned(map[t.bone]);
        }
        if (reduced.motionRoot >= 0) reduced.motionRoot = map[reduced.motionRoot];
        for (auto& f : reduced.feet) f.bone = unsigned(map[f.bone]);
        for (auto& b : reduced.bodies) b.bone = unsigned(map[b.bone]);
        for (auto& l : reduced.layers) l.bone = unsigned(map[l.bone]);
        return map;
    }

    static bool simplify(AnimationPart& part, const Asset& original, std::span<const int> map) {
        // Fold each removed chain into its inverse bind. Palette indices stay
        // stable, including the array length expected by the original shader.
        for (auto& j : part.joints) {
            while (map[j.bone] < 0) {
                const auto& b = original.bones[j.bone];
                j.inverse = Animation::Matrix::from(b.bind).child(j.inverse);
                j.bone = unsigned(b.parent);
            }
            part.sourceBones.push_back(j.bone);
            j.bone = unsigned(map[j.bone]);
            for (auto v : {j.inverse.x, j.inverse.y, j.inverse.z, j.inverse.origin})
                if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z)) return false;
        }
        if (part.indices.size() < 8*3) return true;
        auto region = [&](unsigned i) {
            const auto& w = part.weights[i];
            const auto k = std::max_element(std::begin(w.values), std::end(w.values)) - w.values;
            return part.joints[w.joints[k]].bone;
        };
        auto retain = [&](AnimationPart& out, unsigned i) { out.weights.push_back(part.weights[i]); };
        StaticMeshLod mesh(part.vertices, part.indices);
        const auto bounds = StaticMeshLod::bounds(part.vertices);
        for (unsigned divisions : {14, 8, 4, 2}) {
            auto result = mesh.cluster<AnimationPart>(bounds, divisions, region, retain);
            if (result.indices.empty()) continue;
            if (result.indices.size()*4 > part.indices.size()*3 && divisions > 2) continue;
            part.vertices = std::move(result.vertices);
            part.weights = std::move(result.weights);
            part.indices = std::move(result.indices);
            part.remap = std::move(result.remap);
            break;
        }
        return true;
    }

public:
    // Empty means no safe or useful reduction. Material slots keep their order.
    static AnimationSource reduce(const Asset& asset, std::span<const AnimationPart> parts) {
        if (parts.empty() || !Animation::File::validate(asset)) return {};
        for (const auto& p : parts)
            if (!p.skin().valid(unsigned(asset.bones.size()))) return {};
        AnimationSource out;
        out.asset = asset;
        auto map = skeleton(out.asset,parts);
        bool changed = out.asset.bones.size() < asset.bones.size();
        for (const auto& p : parts) {
            auto& part = out.parts.emplace_back(p);
            if (!simplify(part,asset,map)) return {};
            changed |= part.indices.size() < p.indices.size();
            out.vertexCount += part.vertices.size();
            out.indexCount += part.indices.size();
        }
        if (!changed) return {};
        return out;
    }
};
}
