#pragma once

#include <atomic>
#include <cstddef>
#include <functional>
#include <memory>
#include <utility>

namespace Alpha::Threading {

struct Batch;
struct Work {
    std::move_only_function<void()> single;
    std::shared_ptr<Batch> batch;
};

class WorkQueue {
    struct alignas(64) Node {
        std::atomic<Node*> next{};
        Node* retiredNext = nullptr;
        Work work;
        explicit Node(Work item = {}) : work(std::move(item)) {}
    };

    struct alignas(64) Slot {
        Slot* next{};
        std::atomic_bool used{true};
        std::atomic<Node*> first{}, second{};
        Node* retired{};
        std::size_t count{};
    };
    static_assert(std::atomic<Node*>::is_always_lock_free &&
                  std::atomic<Slot*>::is_always_lock_free &&
                  std::atomic_bool::is_always_lock_free);

    alignas(64) std::atomic<Node*> _head;
    alignas(64) std::atomic<Node*> _tail;
    alignas(64) std::atomic<Slot*> _slots{};

    Slot* acquireSlot() {
        auto* head = _slots.load();
        for (auto* s = head; s; s = s->next) {
            if (s->used.load(std::memory_order_relaxed)) continue;
            bool free = false;
            if (s->used.compare_exchange_strong(free, true, std::memory_order_acquire, std::memory_order_relaxed)) return s;
        }
        auto* fresh = new Slot;
        do { fresh->next = head; } while (!_slots.compare_exchange_weak(head, fresh));
        return fresh;
    }

    bool protectedNode(Node* node) const {
        for (auto* s = _slots.load(); s; s = s->next)
            if (s->first.load() == node || s->second.load() == node) return true;
        return false;
    }

    struct Guard {
        WorkQueue& queue;
        Slot* slot;
        explicit Guard(WorkQueue& owner) : queue(owner), slot(owner.acquireSlot()) {}
        Guard(const Guard&) = delete;
        ~Guard() {
            slot->first.store(nullptr, std::memory_order_release);
            slot->second.store(nullptr, std::memory_order_release);
            slot->used.store(false, std::memory_order_release);
        }

        Node* protect(const std::atomic<Node*>& root) {
            Node* value;
            do {
                value = root.load();
                slot->first.store(value);
            } while (value != root.load());
            return value;
        }

        void retire(Node* removed) {
            removed->retiredNext = slot->retired;
            slot->retired = removed;
            if (++slot->count < 32) return;
            slot->first.store(nullptr, std::memory_order_release);
            slot->second.store(nullptr, std::memory_order_release);
            auto** link = &slot->retired;
            while (auto* n = *link) {
                if (queue.protectedNode(n)) {
                    link = &n->retiredNext;
                } else {
                    *link = n->retiredNext;
                    --slot->count;
                    delete n;
                }
            }
        }
    };

public:
    WorkQueue() : _head(new Node), _tail(_head.load()) {}
    WorkQueue(const WorkQueue&) = delete;
    ~WorkQueue() {
        for (auto* node = _head.load(); node;) {
            auto* next = node->next.load();
            delete node;
            node = next;
        }
        for (auto* s = _slots.load(); s;) {
            auto* next = s->next;
            for (auto* node = s->retired; node;) {
                auto* rest = node->retiredNext;
                delete node;
                node = rest;
            }
            delete s;
            s = next;
        }
    }

    bool competing() const noexcept { return _head.load() != _tail.load(); }

    bool inboxReady() const noexcept {
        return _head.load(std::memory_order_relaxed)->next.load(std::memory_order_acquire);
    }

    void push(Work item) {
        auto* node = new Node(std::move(item));
        link(node, node);
    }

    void pushBatch(const std::shared_ptr<Batch>& batch, std::size_t tickets) {
        if (!tickets) return;
        auto* first = new Node({{}, batch});
        auto* last = first;
        for (std::size_t i = 1; i < tickets; ++i) {
            auto* node = new Node({{}, batch});
            last->next.store(node, std::memory_order_relaxed);
            last = node;
        }
        link(first, last);
    }

private:
    void link(Node* first, Node* last) {
        Guard guard(*this);
        for (;;) {
            auto* tail = guard.protect(_tail);
            auto* next = tail->next.load();
            if (tail != _tail.load()) continue;
            if (next) {
                _tail.compare_exchange_strong(tail, next);
            } else if (tail->next.compare_exchange_strong(next, first)) {
                _tail.compare_exchange_strong(tail, last);
                return;
            }
        }
    }

public:
    bool pop(Work& result) {
        Guard guard(*this);
        return pop(result, guard);
    }

    class Consumer {
        Guard guard;
    public:
        explicit Consumer(WorkQueue& queue) : guard(queue) {}
        bool pop(Work& result) {
            bool found = guard.queue.pop(result, guard);
            guard.slot->first.store(nullptr, std::memory_order_release);
            guard.slot->second.store(nullptr, std::memory_order_release);
            return found;
        }
    };

private:
    bool pop(Work& result, Guard& guard) {
        result = {};
        for (;;) {
            auto* head = guard.protect(_head);
            auto* tail = _tail.load();
            auto* next = head->next.load();
            if (!next) return false;
            guard.slot->second.store(next);
            if (head != _head.load()) continue;
            if (head == tail) {
                _tail.compare_exchange_strong(tail, next);
                continue;
            }
            if (!_head.compare_exchange_strong(head, next)) continue;
            result.single.swap(next->work.single);
            result.batch.swap(next->work.batch);
            guard.retire(head);
            return true;
        }
    }
};

}
