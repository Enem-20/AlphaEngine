#pragma once

#include "UndoTree.hpp"
#include <variant>
#include <algorithm>
#include <vector>

namespace Editor {
template <class State, class Item> class SceneHistory {
    template <class T> struct Change {
        unsigned scene, object;
        T Item::* member;
        T value;
        void swap(State& state) { std::swap(state.data.scenes[scene].objects[object].*member, value); }
    };
    struct Patch {
        int page, index, anchor;
        std::vector<int> selected;
        decltype(State::origins) origins;
        std::vector<Change<int>> integers;
        std::vector<Change<float>> scales;
        std::vector<Change<std::string>> strings;
        std::vector<Change<decltype(Item::components)>> components;
        std::vector<Change<decltype(Item::originOverrides)>> overrides;
        void swap(State& state) {
            std::swap(page, state.page);
            std::swap(index, state.index);
            std::swap(anchor, state.anchorId);
            selected.swap(state.selectedIds);
            origins.swap(state.origins);
            for (auto& item : integers)
                item.swap(state);
            for (auto& item : scales)
                item.swap(state);
            for (auto& item : strings)
                item.swap(state);
            for (auto& item : overrides)
                item.swap(state);
            for (auto& item : components)
                item.swap(state);
        }
        bool capture(const State& before, const State& after) {
            page = before.page;
            index = before.index;
            anchor = before.anchorId;
            selected = before.selectedIds;
            origins = before.origins;
            for (unsigned i = 0; i < before.data.scenes.size(); ++i) {
                auto& a = before.data.scenes[i].objects;
                auto& b = after.data.scenes[i].objects;
                if (a.size() != b.size()) return false;
                for (unsigned j = 0; j < a.size(); ++j) {
                    auto& old = a[j];
                    auto& next = b[j];
                    if (old.id != next.id) return false;
                    auto add = [&](auto& list, auto... member) {
                        auto one = [&](auto key) {
                            if (old.*key != next.*key) list.push_back({i, j, key, old.*key});
                        };
                        (one(member), ...);
                    };
                    add(integers, &Item::x, &Item::y, &Item::z, &Item::width, &Item::height, &Item::depth,
                        &Item::rx, &Item::ry, &Item::rz, &Item::parent, &Item::originNode);
                    add(overrides, &Item::originOverrides);
                    add(scales, &Item::scaleX, &Item::scaleY, &Item::scaleZ);
                    add(strings, &Item::material, &Item::color, &Item::name, &Item::origin, &Item::role,
                        &Item::model);
                    auto same = [](const auto& x, const auto& y) {
                        return x.type == y.type && x.material == y.material &&
                               std::ranges::equal(x.fields, y.fields, [](auto& l, auto& r) {
                                   return l.name == r.name && l.value == r.value;
                               });
                    };
                    if (!std::ranges::equal(old.components, next.components, same))
                        components.push_back({i, j, &Item::components, old.components});
                }
            }
            return true;
        }
    };
    using Entry = std::variant<State, Patch>;
    UndoTree<Entry, 64> tree_;

  public:
    const auto& tree() const { return tree_; }
    void reset() { tree_.reset(); }
    void markSaved() { tree_.markSaved(); }
    void store(const State& state, std::string label) { tree_.append(std::move(label), state); }
    void origin(State& current, State next) {
        Patch patch;
        if (patch.capture(current, next))
            tree_.append("Apply Origin", std::move(patch));
        else
            tree_.append("Apply Origin", std::move(current));
        current = std::move(next);
    }
    bool checkout(State& state, unsigned id) {
        return tree_.visit(id, [&](Entry& entry, bool) {
            if (auto* snapshot = std::get_if<State>(&entry))
                std::swap(state, *snapshot);
            else
                std::get<Patch>(entry).swap(state);
        });
    }
};
}
