#pragma once

#include "UndoTree.hpp"
#include <variant>
#include <unordered_map>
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
    struct Permutation {
        struct Exchange { unsigned scene, a, b; };
        std::vector<Exchange> moves;
        bool reversed{};
        bool capture(unsigned scene, const auto& before, const auto& after, std::vector<unsigned>& positions) {
            const auto initial = moves.size();
            positions.resize(before.size());
            unsigned first = 0;
            while (first < before.size()) {
                if (before[first].id == after[first].id) {
                    positions[first] = first;
                    ++first;
                } else if (first + 1 < before.size() && before[first].id == after[first + 1].id &&
                           before[first + 1].id == after[first].id) {
                    moves.push_back({scene, first, first + 1});
                    positions[first] = first + 1;
                    positions[first + 1] = first;
                    first += 2;
                } else
                    break;
            }
            if (first == before.size()) return true;
            moves.resize(initial);
            std::unordered_map<int, unsigned> indices;
            indices.reserve(after.size());
            for (unsigned i = 0; i < after.size(); ++i)
                indices.emplace(after[i].id, i);
            if (indices.size() != after.size()) return false;
            for (unsigned i = 0; i < before.size(); ++i) {
                auto found = indices.find(before[i].id);
                if (found == indices.end()) return false;
                positions[i] = found->second;
                indices.erase(found);
            }
            auto order = positions;
            for (unsigned i = 0; i < order.size(); ++i)
                while (order[i] != i) {
                    unsigned j = order[i];
                    moves.push_back({scene, i, j});
                    std::swap(order[i], order[j]);
                }
            return true;
        }
        void apply(State& state) {
            auto exchange = [&](Exchange move) {
                auto& objects = state.data.scenes[move.scene].objects;
                std::swap(objects[move.a], objects[move.b]);
            };
            if (reversed)
                for (auto move : moves) exchange(move);
            else
                for (auto it = moves.rbegin(); it != moves.rend(); ++it) exchange(*it);
            reversed = !reversed;
        }
    };
    struct Patch {
        Permutation order;
        int page, index, anchor;
        std::vector<int> selected;
        decltype(State::origins) origins;
        std::vector<Change<int>> integers;
        std::vector<Change<float>> scales;
        std::vector<Change<std::string>> strings;
        std::vector<Change<decltype(Item::parts)>> parts;
        std::vector<Change<decltype(Item::components)>> components;
        std::vector<Change<decltype(Item::originOverrides)>> overrides;
        std::vector<Change<decltype(Item::originPath)>> paths;
        void swap(State& state) {
            std::swap(page, state.page);
            std::swap(index, state.index);
            std::swap(anchor, state.anchorId);
            selected.swap(state.selectedIds);
            origins.swap(state.origins);
            const bool redo = order.reversed;
            if (!redo) order.apply(state);
            for (auto& item : integers)
                item.swap(state);
            for (auto& item : scales)
                item.swap(state);
            for (auto& item : strings)
                item.swap(state);
            for (auto& item : parts)
                item.swap(state);
            for (auto& item : overrides)
                item.swap(state);
            for (auto& item : paths)
                item.swap(state);
            for (auto& item : components)
                item.swap(state);
            if (redo) order.apply(state);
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
                std::vector<unsigned> positions;
                for (unsigned j = 0; j < a.size(); ++j) {
                    auto& old = a[j];
                    if (positions.empty() && old.id != b[j].id && !order.capture(i, a, b, positions))
                        return false;
                    auto& next = b[positions.empty() ? j : positions[j]];
                    auto add = [&](auto& list, auto... member) {
                        auto one = [&](auto key) {
                            if (old.*key != next.*key) list.push_back({i, j, key, old.*key});
                        };
                        (one(member), ...);
                    };
                    add(integers, &Item::x, &Item::y, &Item::z, &Item::width, &Item::height, &Item::depth,
                        &Item::rx, &Item::ry, &Item::rz, &Item::parent, &Item::originNode);
                    add(overrides, &Item::originOverrides);
                    add(paths, &Item::originPath);
                    add(scales, &Item::scaleX, &Item::scaleY, &Item::scaleZ);
                    add(parts, &Item::parts);
                    add(strings, &Item::material, &Item::color, &Item::name, &Item::origin, &Item::model);
                    auto same = [](const auto& x, const auto& y) {
                        return x.type == y.type && x.material == y.material &&
                               std::ranges::equal(x.fields, y.fields, [](auto& l, auto& r) {
                                   return l == r;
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
    void visitAssets(auto& visitor) {
        tree_.visitEntries([&](Entry& entry) {
            if (auto* state = std::get_if<State>(&entry)) return visitor.state(*state);
            auto& patch = std::get<Patch>(entry);
            visitor.origins(patch.origins);
            for (auto& item : patch.strings)
                if (item.member == &Item::material || item.member == &Item::model || item.member == &Item::origin)
                    visitor.reference(item.value);
            for (auto& item : patch.components) visitor.components(item.value);
            for (auto& item : patch.overrides) visitor.overrides(item.value);
        });
    }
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
