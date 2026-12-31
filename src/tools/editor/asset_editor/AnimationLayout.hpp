#pragma once
#include <Alpha/Engine/AnimationFile.hpp>
#include <vector>

namespace Editor {
// Workspace state follows clip/tree insertions, but never enters a game asset.
struct AnimationLayout {
    struct Position {
        int x{}, y{};
        bool placed{};
        Position() = default;
        Position(int x, int y) : x(x), y(y), placed(true) {}
        bool operator==(const Position&) const = default;
    };
    std::vector<Position> nodes;
    std::vector<int> selection;

    using Asset = Alpha::Engine::Animation::Asset;
    using Target = Alpha::Engine::Animation::Target;
    static bool changed(const Asset& before, const Asset& after) {
        return before.clips.size()!=after.clips.size() || before.blends.size()!=after.blends.size();
    }
    void reconcile(const Asset& before, const Asset& after, Target current) {
        const auto clips=before.clips.size(), total=clips+before.blends.size();
        const auto count=after.clips.size()+after.blends.size();
        nodes.resize(total);
        selection.clear();
        if (count>total && (after.clips.size()==clips || after.blends.size()==before.blends.size())) {
            const auto id=after.clips.size()>clips ? clips : total;
            nodes.insert(nodes.begin()+id,count-total,Position{});
            for (auto i=0u;i<count-total;++i) selection.push_back(int(id+i));
        } else if (count+1==total) {
            const auto id = current.index + (current.tree ? clips : 0);
            if (id<total) nodes.erase(nodes.begin()+id);
            else nodes.assign(count,Position{});
        } else {
            nodes.assign(count,Position{});
        }
    }
};
}
