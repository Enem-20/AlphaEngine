#pragma once
#include <cstdint>
#include <span>
#include <string_view>

namespace Alpha::Engine::Net {

struct ComponentTraffic {
    char name[40]{};
    std::uint64_t sentBytes{}, receivedBytes{};
    unsigned id{};
};

// Store names by value. A recorded game module may be unloaded before
// the editor reads the sample. The last row groups overflow components.
class Traffic {
    static constexpr unsigned capacity = 16;
    ComponentTraffic rows_[capacity]{};
    unsigned count_{};

public:
    std::span<const ComponentTraffic> entries() const { return {rows_, count_}; }
    void clear() { count_ = 0; }
    void add(unsigned id, std::string_view name, std::uint64_t sent, std::uint64_t received) {
        if (!(sent || received)) return;
        unsigned index = 0;
        while (index < count_ && index < capacity - 1 && rows_[index].id != id) ++index;
        if (index == count_) {
            ++count_;
            auto& row = rows_[index];
            row = {};
            row.id = id;
            if (index == capacity - 1) name = "Other components";
            name.copy(row.name, sizeof(row.name) - 1);
        }
        rows_[index].sentBytes += sent;
        rows_[index].receivedBytes += received;
    }
    void merge(const Traffic& pending) {
        for (const auto& row : pending.entries()) add(row.id, row.name, row.sentBytes, row.receivedBytes);
    }
};

} // namespace Alpha::Engine::Net
