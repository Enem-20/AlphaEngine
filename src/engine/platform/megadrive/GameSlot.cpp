#include <Alpha/Engine/GameSlot.hpp>
#include <Alpha/Engine/detail/FixedBytes.hpp>

namespace Alpha::Engine {
namespace {
using MegaDrive::Byte;
using namespace fixed_detail;
constexpr unsigned page = 4096, header = 32, names = 16;
constexpr Byte committed = 0xa5;
struct Record {
    volatile Byte* bytes;
    unsigned stride;
    Byte get(unsigned n) const { return bytes[n * stride]; }
    void put(unsigned n, Byte value) const { bytes[n * stride] = value; }
    unsigned word(unsigned n) const {
        Byte data[4];
        for (unsigned i = 0; i < 4; ++i) data[i] = get(n + i);
        return read<unsigned>(data);
    }
    void word(unsigned n, unsigned value) const {
        Byte data[4];
        write(data, value);
        for (unsigned i = 0; i < 4; ++i) put(n + i, data[i]);
    }
    unsigned checksum(unsigned size) const {
        unsigned sum = 2166136261u;
        for (unsigned i = 1; i < 28; ++i) sum = (sum ^ get(i)) * 16777619u;
        for (unsigned i = 0; i < size; ++i) sum = (sum ^ get(header + i)) * 16777619u;
        return sum;
    }
    bool valid() const {
        if (get(0) != committed) return false;
        const auto size = word(24);
        return size && size <= GameSlot::capacity && checksum(size) == word(28);
    }
    bool matches(const char* name) const {
        for (unsigned i = 0; i < names; ++i) {
            if (get(1 + i) != Byte(name[i])) return false;
            if (!name[i]) return true;
        }
        return false;
    }
};

Result<unsigned> locate(volatile Byte* ram, unsigned stride, const char* name, bool writing) {
    if (!name || !*name || std::strlen(name) >= names) return fail("Invalid save slot name");
    unsigned empty = ~0u;
    for (unsigned i = 0; i < 8; i += 2) {
        Record a{ram + i * page * stride, stride}, b{ram + (i + 1) * page * stride, stride};
        const bool va = a.valid(), vb = b.valid();
        if (!va && !vb) {
            if (empty == ~0u) empty = i;
            continue;
        }
        const bool newer = vb && (!va || b.word(20) - a.word(20) < 0x80000000u);
        if ((newer ? b : a).matches(name)) return i + (newer != writing);
    }
    if (writing && empty != ~0u) return empty;
    return fail(writing ? "Save storage full" : "Save slot not found");
}
}
GameSlot::Byte* GameSlot::scratch() {
    alignas(4) static Byte buffer[capacity];
    return buffer;
}

Status GameSlot::store(const char* name, const Byte* data, unsigned size) {
    if (!size || size > capacity) return fail("Invalid save size");
    auto slot = locate(memory_, stride_, name, true);
    if (!slot) return fail(slot.error());
    Record out{memory_ + *slot * page * stride_, stride_};
    Record old{memory_ + (*slot ^ 1u) * page * stride_, stride_};
    out.put(0, 0);
    const auto length = std::strlen(name);
    for (unsigned i = 0; i < 19; ++i) out.put(1 + i, i < length ? Byte(name[i]) : 0);
    const auto generation = old.valid() ? old.word(20) + 1 : 1;
    out.word(20, generation);
    out.word(24, size);
    for (unsigned i = 0; i < size; ++i) out.put(header + i, data[i]);
    if (!out.matches(name) || out.word(20) != generation || out.word(24) != size)
        return fail("Cannot write save header");
    for (unsigned i = 0; i < size; ++i)
        if (out.get(header + i) != data[i]) return fail("Cannot write save data");
    out.word(28, out.checksum(size));
    out.put(0, committed);
    if (!out.valid()) return fail("Cannot commit save");
    return {};
}

Result<unsigned> GameSlot::fetch(const char* name, Byte* data) {
    auto slot = locate(memory_, stride_, name, false);
    if (!slot) return fail(slot.error());
    Record in{memory_ + *slot * page * stride_, stride_};
    const auto size = in.word(24);
    for (unsigned i = 0; i < size; ++i) data[i] = in.get(header + i);
    return size;
}
}
