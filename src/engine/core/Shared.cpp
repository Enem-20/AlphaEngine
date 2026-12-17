#include <Alpha/Engine/Shared.hpp>

#include <array>
#include <atomic>
#include <deque>
#include <functional>
#include <map>
#include <mutex>

namespace Alpha::Engine::detail {
namespace {

struct alignas(64) Shard {
    std::mutex mutex;
    bool closed{};
    std::map<std::string, std::deque<std::string>, std::less<>> messages;
    std::map<std::string, std::int64_t, std::less<>> counters;

    const char* access(std::string_view key, SharedRequest& request) {
        std::unique_lock lock(mutex);
        if (closed) return "Shared storage closed";
        if (request.op == SharedOp::Add) {
            constexpr auto limit = std::int64_t{1} << 53;
            const auto delta = request.number;
            if (delta < -limit || delta > limit) return "Shared counter delta out of range";
            auto it = counters.find(key);
            const auto next = (it == counters.end() ? 0 : it->second) + delta;
            if (next < -limit || next > limit) return "Shared counter overflow";
            if (it == counters.end()) {
                if (next) counters.emplace(key, next);
            } else if (next) it->second = next;
            else counters.erase(it);
            request.number = next;
            return nullptr;
        }

        auto it = messages.find(key);
        if (request.op == SharedOp::Set || request.op == SharedOp::Push) {
            if (it == messages.end()) it = messages.try_emplace(std::string(key)).first;
            auto& queue = it->second;
            if (request.op == SharedOp::Set) queue.clear();
            queue.emplace_back(request.bytes ? request.bytes : "", request.size);
            return nullptr;
        }
        if (it == messages.end()) return "No shared message";
        auto& queue = it->second;
        std::string value;
        if (request.op == SharedOp::Take) {
            value = std::move(queue.front());
            queue.pop_front();
            if (queue.empty()) messages.erase(it);
        } else value = queue.front();
        lock.unlock();
        request.receive(request.output, value.data(), value.size());
        return nullptr;
    }
};

struct Store {
    std::atomic_size_t references{1};
    SharedService service{
        this,
        [](void* context) noexcept {
            static_cast<Store*>(context)->references.fetch_add(1, std::memory_order_relaxed);
        },
        [](void* context) noexcept {
            auto* store = static_cast<Store*>(context);
            if (store->references.fetch_sub(1, std::memory_order_acq_rel) == 1) delete store;
        },
        [](void* context, SharedRequest& request) noexcept -> const char* {
            if (!request.keySize) return "Shared key must not be empty";
            const std::string_view key(request.key, request.keySize);
            auto& shards = static_cast<Store*>(context)->shards;
            return shards[std::hash<std::string_view>{}(key) % shards.size()].access(key, request);
        }};
    static constexpr std::size_t shardCount = 32;
    std::array<Shard, shardCount> shards;
};

}

SharedOwner::SharedOwner() : service(&(new Store)->service) {}

SharedOwner::~SharedOwner() {
    auto& shards = static_cast<Store*>(service->context)->shards;
    {
        std::array<std::unique_lock<std::mutex>, Store::shardCount> locks;
        for (std::size_t i = 0; i < shards.size(); ++i)
            locks[i] = std::unique_lock(shards[i].mutex);
        for (auto& shard : shards) shard.closed = true;
    }
    for (auto& shard : shards) {
        shard.messages.clear();
        shard.counters.clear();
    }
    service->release(service->context);
}

}
