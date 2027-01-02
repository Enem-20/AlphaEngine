#include <Alpha/Engine/TileScene2D.hpp>

using namespace Alpha::Engine::MegaDrive;
#include "Fixture.hpp"

using Resolve = const TileActor* (*)(unsigned);
template<auto& actors> constexpr const TileActor* scan(unsigned id) {
    for (const auto& actor : actors)
        if (actor.id == id) return &actor;
    return nullptr;
}

// Give each strategy a separate symbol. Flatten each lookup, not the driver,
// so QEMU can count every instruction inside the selected address range.
#define PROBE(name) \
    [[gnu::noipa, gnu::flatten]] const TileActor* name##Scan(unsigned id) { return scan<name>(id); } \
    [[gnu::noipa, gnu::flatten]] const TileActor* name##Lookup(unsigned id) { return TileActors<name>::find(id); }
extern "C" {
PROBE(tiny)
PROBE(ordered)
PROBE(dense)
PROBE(sparse)
PROBE(clustered)
[[gnu::noipa]] const TileActor* fixedActor(unsigned) {
    return TileActors<sparse>::find<sparse[41].id>();
}
}
#undef PROBE

struct Batch {
    unsigned keys[128]{};
    const TileActor* expected[128]{};
};
template<auto& actors> consteval Batch queries() {
    Batch result;
    for (unsigned i = 0; i < 128; ++i) {
        const auto* actor = actors + i * 31 % TileActors<actors>::count;
        const bool miss = (i & 3) == 3;
        result.keys[i] = actor->id ^ (miss ? 0x80000000u : 0u);
        result.expected[i] = miss ? nullptr : actor;
    }
    return result;
}
template<auto& actors> inline constexpr auto batch = queries<actors>();

struct Case {
    Resolve resolve;
    const Batch* data;
    unsigned bytes{};
};
constexpr Case cases[]{
    {fixedActor, nullptr},
    {tinyScan, &batch<tiny>}, {tinyLookup, &batch<tiny>, TileActors<tiny>::index.bytes},
    {orderedScan, &batch<ordered>}, {orderedLookup, &batch<ordered>, TileActors<ordered>::index.bytes},
    {denseScan, &batch<dense>}, {denseLookup, &batch<dense>, TileActors<dense>::index.bytes},
    {sparseScan, &batch<sparse>}, {sparseLookup, &batch<sparse>, TileActors<sparse>::index.bytes},
    {clusteredScan, &batch<clustered>}, {clusteredLookup, &batch<clustered>, TileActors<clustered>::index.bytes}
};

[[gnu::noipa]] bool verify(const Case& sample, unsigned start, unsigned count) {
    for (unsigned i = start; i < start + count; ++i) {
        const auto* data = sample.data;
        const auto* expected = data ? data->expected[i] : &sparse[41];
        if (sample.resolve(data ? data->keys[i] : 0) != expected) return false;
    }
    return true;
}

#if ALPHA_QEMU_TRACE
extern "C" [[noreturn]] void _start() {
    bool ok = true;
    for (const auto& sample : cases) ok &= verify(sample, 0, 128);
    register unsigned status asm("d1") = ok ? 0 : 1;
    register unsigned syscall asm("d0") = 1;
    asm volatile("trap #0" : : "d"(status), "d"(syscall) : "memory");
    __builtin_unreachable();
}
#else
// Sample the VDP in the active picture only. Even a full scan of the 42
// actors fits comfortably into one field for each 16-query chunk.
static unsigned line() { return *reinterpret_cast<volatile Word*>(0xc00008) >> 8; }
static unsigned lines(const Case& sample) {
    unsigned total{};
    for (unsigned i = 0; i < 128; i += 16) {
        vblank();
        while (line() != 0) {}
        if (!verify(sample, i, 16)) return 0;
        const auto elapsed = line();
        if (!elapsed || elapsed >= 224) return 0;
        total += elapsed;
    }
    return total;
}

extern "C" void alphaMain() {
    initialize();
    display(true);
    // Expose 23 words in the otherwise unused 64 KiB work RAM for libretro.
    auto* report = reinterpret_cast<volatile Word*>(0xff8000);
    unsigned at = 1;
    for (const auto& sample : cases) {
        Word sorted[7]{};
        for (unsigned i = 0; i < 7; ++i) {
            const auto value = lines(sample);
            if (!value) {
                report[0] = 0xdead;
                for (;;) vblank();
            }
            unsigned j = i;
            while (j && sorted[j - 1] > value) {
                sorted[j] = sorted[j - 1];
                --j;
            }
            sorted[j] = Word(value);
        }
        report[at++] = Word(sample.bytes);
        report[at++] = sorted[3];
    }
    report[0] = 0x68de;
    color(0, 0x0e0);
    for (;;) vblank();
}
#endif
