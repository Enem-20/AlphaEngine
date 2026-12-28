#pragma once

#include <algorithm>
#include <map>
#include <string>
#include <vector>

namespace Editor {

template <class Value, unsigned Limit, std::size_t ByteLimit = 0> class UndoTree {
    struct Node {
        unsigned parent{}, preferred{};
        std::vector<unsigned> children;
        std::string label;
        Value data;
    };
    std::map<unsigned, Node> nodes_;
    unsigned next_{}, root_{}, head_{}, saved_{};
    std::size_t bytes_{};

    static std::size_t charge(const Node& node) {
        return sizeof(Node) + node.label.capacity() + node.data.retainedBytes();
    }
    void pruneOne() {
        auto leaf = std::ranges::find_if(
            nodes_, [&](const auto& pair) { return pair.first != head_ && pair.second.children.empty(); });
        if (nodes_.at(root_).children.size() > 1 && leaf != nodes_.end()) {
            auto& parent = nodes_.at(leaf->second.parent);
            std::erase(parent.children, leaf->first);
            if (parent.preferred == leaf->first)
                parent.preferred = parent.children.empty() ? 0 : parent.children.back();
            if constexpr (ByteLimit) bytes_ -= charge(leaf->second);
            nodes_.erase(leaf);
        } else {
            const unsigned old = root_;
            root_ = nodes_.at(old).children.front();
            auto& node = nodes_.at(root_);
            if constexpr (ByteLimit) {
                // Deltas leading to the new root can no longer be replayed.
                bytes_ -= charge(node);
                Value empty{};
                std::swap(node.data, empty);
            }
            node.parent = 0;
            node.label = "Earlier changes";
            nodes_.erase(old);
        }
        if (!nodes_.contains(saved_))
            saved_ = 0;
    }

  public:
    UndoTree() { reset(); }
    void reset() {
        nodes_.clear();
        bytes_ = 0;
        root_ = head_ = saved_ = ++next_;
        nodes_.emplace(head_, Node{0, 0, {}, "Initial", {}});
    }
    unsigned head() const { return head_; }
    unsigned saved() const { return saved_; }
    unsigned size() const { return unsigned(nodes_.size()); }
    std::size_t retainedBytes() const requires (ByteLimit != 0) { return bytes_; }
    unsigned target(bool redo) const {
        const auto& node = nodes_.at(head_);
        return redo ? node.preferred : node.parent;
    }
    void markSaved() { saved_ = head_; }
    Value& current() { return nodes_.at(head_).data; }
    void visitEntries(auto&& visit) {
        for (auto& [id, node] : nodes_)
            if (id != root_) visit(node.data);
    }
    Value& append(std::string label, Value data = {}) {
        auto& parent = nodes_.at(head_);
        parent.preferred = ++next_;
        parent.children.push_back(next_);
        nodes_.emplace(next_, Node{head_, 0, {}, std::move(label), std::move(data)});
        head_ = next_;
        if constexpr (ByteLimit) bytes_ += charge(nodes_.at(head_));
        // Keep at least the newest operation undoable, including an oversized paste.
        while (nodes_.size() > Limit + 1 || (ByteLimit && bytes_ > ByteLimit && nodes_.size() > 2))
            pruneOne();
        return current();
    }
    bool contains(unsigned id) const { return nodes_.contains(id); }
    bool visit(unsigned id, auto&& apply) {
        if (id == head_ || !contains(id))
            return false;
        unsigned up = head_, down = id;
        std::vector<unsigned> path;
        while (up != down) {
            if (up > down) {
                auto& node = nodes_.at(up);
                apply(node.data, false);
                nodes_.at(node.parent).preferred = up;
                up = node.parent;
            } else {
                path.push_back(down);
                down = nodes_.at(down).parent;
            }
        }
        for (auto it = path.rbegin(); it != path.rend(); ++it) {
            auto& node = nodes_.at(*it);
            apply(node.data, true);
            nodes_.at(node.parent).preferred = *it;
        }
        head_ = id;
        return true;
    }
    void each(auto&& fn) const {
        auto walk = [&](auto&& self, unsigned id, int depth) -> void {
            const auto& node = nodes_.at(id);
            fn(id, node.parent, node.label, depth, node.children.size());
            for (auto child : node.children)
                self(self, child, depth + 1);
        };
        walk(walk, root_, 0);
    }
};
}
