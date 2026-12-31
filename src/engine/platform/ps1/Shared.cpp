#include <Alpha/Engine/GameDevice.hpp>
#include <cstring>

namespace Alpha::Engine::detail {
namespace {

struct Entry {
    unsigned short keySize, size;
    static constexpr unsigned short counter = 0xffff;
    unsigned bytes() const { return sizeof(Entry) + keySize + (size == counter ? sizeof(SharedCounter) : size); }
};

class Store {
#if ALPHA_MEGADRIVE
    char data_[1024]{};
#else
    char data_[4096];
#endif
    unsigned used_{};

    Entry header(unsigned offset) const {
        Entry record;
        std::memcpy(&record, data_ + offset, sizeof(record));
        return record;
    }

    bool matches(unsigned offset, Entry record, const SharedRequest& request) const {
        return (record.size == Entry::counter) == (request.op == SharedOp::Add) &&
            record.keySize == request.keySize &&
            !std::memcmp(data_ + offset + sizeof(Entry), request.key, request.keySize);
    }

    void erase(unsigned offset, unsigned bytes) {
        used_ -= bytes;
        std::memmove(data_ + offset, data_ + offset + bytes, used_ - offset);
    }

    const char* append(const SharedRequest& request, const void* value, unsigned short size) {
        Entry record{static_cast<unsigned short>(request.keySize), size};
        if (record.bytes() > sizeof(data_) - used_) return "Shared storage full";
        char* out = data_ + used_;
        std::memcpy(out, &record, sizeof(record));
        std::memcpy(out + sizeof(record), request.key, record.keySize);
        if (size) std::memcpy(out + sizeof(record) + record.keySize, value,
                              size == Entry::counter ? sizeof(SharedCounter) : size);
        used_ += record.bytes();
        return nullptr;
    }

    const char* add(SharedRequest& request, unsigned offset) {
        constexpr auto limit = SharedCounter{1} << 53;
        if (request.number < -limit || request.number > limit) return "Shared counter delta out of range";
        if (offset == used_) return request.number ? append(request, &request.number, Entry::counter) : nullptr;
        char* data = data_ + offset + sizeof(Entry) + request.keySize;
        SharedCounter previous;
        std::memcpy(&previous, data, sizeof(previous));
        const auto next = previous + request.number;
        if (next < -limit || next > limit) return "Shared counter overflow";
        request.number = next;
        if (next) std::memcpy(data, &next, sizeof(next));
        else erase(offset, header(offset).bytes());
        return nullptr;
    }

    const char* replace(SharedRequest& request) {
        const auto bytes = sizeof(Entry) + request.keySize + request.size;
        unsigned available = sizeof(data_) - used_;
        for (unsigned pos = 0; pos < used_ && available < bytes;) {
            auto record = header(pos);
            if (matches(pos, record, request)) available += record.bytes();
            pos += record.bytes();
        }
        if (available < bytes) return "Shared storage full";
        unsigned kept = 0;
        for (unsigned pos = 0; pos < used_;) {
            auto record = header(pos);
            if (!matches(pos, record, request)) {
                if (kept != pos) std::memmove(data_ + kept, data_ + pos, record.bytes());
                kept += record.bytes();
            }
            pos += record.bytes();
        }
        used_ = kept;
        return append(request, request.bytes, request.size);
    }

public:
    void clear() { used_ = 0; }

    const char* access(SharedRequest& request) {
        if (!request.key || !request.keySize) return "Shared key must not be empty";
        if (request.keySize > sizeof(data_) - sizeof(Entry)) return "Shared key too long";
        if (request.op == SharedOp::Set || request.op == SharedOp::Push) {
            if (request.size > sharedMessageLimit || (!request.bytes && request.size)) return "Invalid shared message";
            if (request.op == SharedOp::Set) return replace(request);
            return append(request, request.bytes, request.size);
        }
        unsigned pos = 0;
        while (pos < used_) {
            auto record = header(pos);
            if (matches(pos, record, request)) break;
            pos += record.bytes();
        }
        if (request.op == SharedOp::Add) return add(request, pos);
        if (pos == used_) return "No shared message";
        const auto record = header(pos);
        request.receive(request.output, data_ + pos + sizeof(record) + record.keySize, record.size);
        if (request.op == SharedOp::Take) erase(pos, record.bytes());
        return nullptr;
    }
};

Store storage;
struct Lease;
Lease* active{};

struct Lease {
    unsigned references{};
    SharedService service{
        this,
        [](void* context) noexcept { ++static_cast<Lease*>(context)->references; },
        [](void* context) noexcept { --static_cast<Lease*>(context)->references; },
        [](void* context, SharedRequest& request) noexcept {
            return context == active ? storage.access(request) : "Shared storage closed";
        }};
};

const SharedService* acquire() {
    if (active) return nullptr;
    static Lease leases[4];
    for (auto& lease : leases) {
        if (lease.references) continue;
        active = &lease;
        lease.references = 1;
        return &lease.service;
    }
    return nullptr;
}

}

SharedOwner::SharedOwner() : service(acquire()) {}

SharedOwner::~SharedOwner() {
    if (service) {
        storage.clear();
        active = nullptr;
        service->release(service->context);
    }
}

}

namespace Alpha::Engine {
Shared GameDevice::shared() const noexcept { return Shared(messages_.service); }
}
