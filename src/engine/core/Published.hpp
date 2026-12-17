#pragma once

#include <algorithm>
#include <atomic>
#include <memory>
#include <utility>
#include <vector>

namespace Alpha::Engine::detail {

template<class T>
class Published {
    using Snapshot = std::shared_ptr<const T>;
    struct Node { Snapshot snapshot; };
    static_assert(std::atomic<Node*>::is_always_lock_free && std::atomic_size_t::is_always_lock_free);
    std::unique_ptr<Node> active_{std::make_unique<Node>(std::make_shared<T>())};
    std::atomic<Node*> current_{active_.get()};
    mutable std::atomic_size_t acquiring_{};
    std::vector<std::unique_ptr<Node>> retired_;

public:
    Snapshot read() const noexcept {
        acquiring_.fetch_add(1);
        Snapshot result = current_.load()->snapshot;
        acquiring_.fetch_sub(1);
        return result;
    }

    const T& ownerView() const noexcept { return *active_->snapshot; }

    void collect() {
        if (retired_.empty() || acquiring_.load() != 0) return;
        std::erase_if(retired_, [](const auto& node) { return node->snapshot.use_count() == 1; });
    }

    void publish(T value) {
        auto next = std::make_unique<Node>(std::make_shared<T>(std::move(value)));
        current_.store(next.get());
        retired_.push_back(std::exchange(active_, std::move(next)));
        collect();
    }
};

}
