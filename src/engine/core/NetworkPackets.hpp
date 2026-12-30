#pragma once
#include <Alpha/Engine/Replication.hpp>
#include <Alpha/Engine/NetworkMetrics.hpp>

namespace Alpha::Engine::Net::transport {

using Bytes = std::span<const unsigned char>;

template<class Packet> bool tagged(Bytes bytes) {
    return bytes.size() >= FixedReader::headerSize &&
           fixed_detail::read<unsigned>(bytes.data() + 4) == fixedSchema<Packet>();
}

// Split the encoded snapshot, never the individual components. Each piece
// and the original frame have independent archive checksums. The receiver
// commits a snapshot only after all of its pieces have arrived.
struct Piece {
    static constexpr auto type = "Alpha.Net.Piece.v1";
    unsigned session{}, tick{};
    std::uint64_t ticket{};
    std::uint16_t index{}, count{};
    static constexpr unsigned header = FixedWriter::headerSize + 20;
};

template<unsigned Mtu, unsigned Limit, unsigned Parts>
Status split(unsigned session, unsigned tick, std::uint64_t ticket, Metrics& metrics,
             auto encode, auto send) {
    static_assert(Parts >= 2 && Parts <= 32 && Mtu > Piece::header);
    constexpr unsigned payload = Mtu - Piece::header;
    constexpr unsigned budget = payload * Parts > Mtu ? payload * Parts : Mtu;
    unsigned char buffer[Limit < budget ? Limit : budget];
    auto length = encode(std::span{buffer});
    if (!length) return fail(length.error());
    if (*length > sizeof(buffer)) return fail("Snapshot exceeds transport budget");
    if (*length <= Mtu) return send(Bytes{buffer, *length});
    Piece part{session, tick, ticket, 0, std::uint16_t((*length + payload - 1) / payload)};
    for (; part.index < part.count; ++part.index) {
        const unsigned start = part.index * payload;
        const unsigned size = *length - start;
        unsigned char bytes[Mtu];
        FixedWriter out(bytes, Mtu, fixedSchema<Piece>());
        if (!out.tryWrite(part) || !out.writeBytes(buffer + start, size > payload ? payload : size))
            return fail("Invalid snapshot piece");
        auto count = out.finish();
        if (!count) return fail(count.error());
        if (auto s = send(Bytes{bytes, *count}); !s) return s;
        ++metrics.fragmentsSent;
    }
    return {};
}

// A rolling pair permits interleaved frames. Missing fragments never delay
// a newer snapshot. Capacity is a compile-time game limit, never read off
// the network. The transport's MTU fixes every piece except the last.
template<unsigned Limit, unsigned Parts>
class Assembly {
    static_assert(Parts >= 2 && Parts <= 32);
    struct Slot {
        unsigned tick{}, mask{}, size{}, count{};
        unsigned char data[Limit]{};
    };
    std::array<Slot, 2> pending_{};
public:
    void clear() { for (auto& slot : pending_) slot.mask = 0; }

    template<unsigned Mtu>
    Bytes accept(Bytes bytes, unsigned session, std::uint64_t ticket, Metrics& metrics) {
        if (!tagged<Piece>(bytes)) return bytes;
        static_assert(Mtu > Piece::header);
        constexpr unsigned payload = Mtu - Piece::header;
        FixedReader in(bytes.data(), unsigned(bytes.size()), fixedSchema<Piece>(), 0);
        Piece part;
        auto invalid = [&]() -> Bytes { ++metrics.rejected; return {}; };
        if (!in.tryRead(part) || !ticket || session != part.session || ticket != part.ticket ||
            part.count < 2 || part.count > Parts || part.index >= part.count ||
            (part.count - 1u) * payload >= Limit) return invalid();
        const auto offset = payload * part.index;
        const auto size = in.remaining();
        const bool last = part.index + 1 == part.count;
        if (!size || size > Limit - offset || size > payload || (!last && size != payload)) return invalid();
        auto& slot = pending_[part.tick % pending_.size()];
        if (slot.mask && slot.tick != part.tick && !newer(part.tick, slot.tick)) {
            ++metrics.stale;
            return {};
        }
        if (!slot.mask || slot.tick != part.tick) {
            slot.tick = part.tick;
            slot.mask = 0;
            slot.count = part.count;
        }
        if (slot.count != part.count) return invalid();
        const auto bit = 1u << part.index;
        if (slot.mask & bit) { ++metrics.stale; return {}; }
        auto data = in.readBytes(size);
        if (!data) return invalid();
        std::memcpy(slot.data + offset, *data, size);
        slot.mask |= bit;
        if (last) slot.size = offset + size;
        ++metrics.fragmentsReceived;
        if (slot.mask != (~0u >> (32u - slot.count))) return {};
        slot.mask = 0;
        return {slot.data, slot.size};
    }
};

} // namespace Alpha::Engine::Net::transport
