// Standalone MIPS I probe. The PS-X EXE reads root counter 2 (CPU clock / 8).
// The optional Linux user-mode executable uses the same lookup functions.
#include "Fixture.hpp"
#include <SourceIndex.hpp>
#if !ALPHA_QEMU_TRACE
#include <hwregs_c.h>
#include <stdio.h>
#endif

using namespace Alpha::Engine;
constexpr auto denseIndex = makeSourceIndex<dense>();
constexpr auto plainIndex = makeSourceIndex<plain>();
constexpr auto sparseIndex = makeSourceIndex<sparse>();
constexpr auto clusteredIndex = makeSourceIndex<clustered>();
constexpr auto tinyIndex = makeSourceIndex<tiny>();

template<auto& ids> constexpr unsigned count = sizeof(ids) / sizeof(ids[0]);
static_assert(staticSourceSlot<dense>(0) == count<dense>);

template<auto& ids> constexpr unsigned scan(unsigned key) {
    if (key) for (unsigned i = 0; i < count<ids>; ++i)
        if (ids[i] == key) return i;
    return count<ids>;
}

// Keep callable symbols even at -O2. Flatten only inside each leaf so that a
// trace limited to its address interval includes the entire algorithm.
extern "C" {
[[gnu::noipa, gnu::flatten]] unsigned denseScan(unsigned id) { return scan<dense>(id); }
[[gnu::noipa, gnu::flatten]] unsigned denseLookup(unsigned id) { return denseIndex.find(id); }
[[gnu::noipa, gnu::flatten]] unsigned plainScan(unsigned id) { return scan<plain>(id); }
[[gnu::noipa, gnu::flatten]] unsigned plainLookup(unsigned id) { return plainIndex.find(id); }
[[gnu::noipa, gnu::flatten]] unsigned sparseScan(unsigned id) { return scan<sparse>(id); }
[[gnu::noipa, gnu::flatten]] unsigned sparseLookup(unsigned id) { return sparseIndex.find(id); }
[[gnu::noipa, gnu::flatten]] unsigned clusteredScan(unsigned id) { return scan<clustered>(id); }
[[gnu::noipa, gnu::flatten]] unsigned clusteredLookup(unsigned id) { return clusteredIndex.find(id); }
[[gnu::noipa, gnu::flatten]] unsigned tinyScan(unsigned id) { return scan<tiny>(id); }
[[gnu::noipa, gnu::flatten]] unsigned tinyLookup(unsigned id) { return tinyIndex.find(id); }
[[gnu::noipa]] unsigned fixedSlot() { return staticSourceSlot<dense>(dense[count<dense> - 1]); }
[[gnu::noipa]] unsigned dispatch(SourceResolver resolver, unsigned key) {
    return resolver ? resolver(key) : scan<dense>(key);
}
}

// Three hits for every source ID and one absent ID (authored IDs are positive
// signed 32-bit integers). Check every answer, including the missing sentinel.
template<auto& ids> bool verify(auto find) {
    for (unsigned i = 0; i < count<ids>; ++i) {
        for (unsigned j = 0; j < 3; ++j)
            if (find(ids[i]) != i) return false;
        if (find(ids[i] | 0x80000000u) != count<ids>) return false;
    }
    return true;
}

bool check() {
    for (unsigned i = 0; i < count<dense>; ++i)
        if (fixedSlot() != count<dense> - 1) return false;
    return verify<dense>(denseScan) && verify<dense>(denseLookup) &&
           verify<dense>([](unsigned key) { return dispatch(denseIndex.view(), key); }) &&
           verify<plain>(plainScan) && verify<plain>(plainLookup) &&
           verify<sparse>(sparseScan) && verify<sparse>(sparseLookup) &&
           verify<clustered>(clusteredScan) && verify<clustered>(clusteredLookup) &&
           verify<tiny>(tinyScan) && verify<tiny>(tinyLookup);
}

#if ALPHA_QEMU_TRACE
// Only this entry point is specific to qemu-mipsel's Linux o32 process.
extern "C" [[noreturn]] void _start() {
    const unsigned result = check() ? 0 : 1;
    register unsigned code asm("$2") = 4001;
    register unsigned status asm("$4") = result;
    asm volatile("syscall" : : "r"(code), "r"(status) : "memory");
    __builtin_unreachable();
}
#else
template<auto& ids> unsigned ticks(auto find) {
    constexpr unsigned samples = 31;
    unsigned short sorted[samples]{};
    for (unsigned i = 0; i <= samples; ++i) {
        const unsigned start = TIMER_VALUE(2);
        const bool valid = verify<ids>(find);
        auto elapsed = static_cast<unsigned short>(TIMER_VALUE(2) - start);
        if (!valid) return 0;
        if (!i) continue;
        auto at = i - 1;
        while (at && sorted[at - 1] > elapsed) {
            sorted[at] = sorted[at - 1];
            --at;
        }
        sorted[at] = elapsed;
    }
    return sorted[samples / 2];
}

template<auto& ids> void report(const char* name, auto index, SourceResolver linear, SourceResolver indexed) {
    const auto before = ticks<ids>(linear);
    const auto after = ticks<ids>(indexed);
    printf("LOOKUP %s queries=%u index_bytes=%u scan_ticks=%u index_ticks=%u\n",
           name, 4 * count<ids>, index.bytes, before, after);
}

int main() {
    // A standard 2 MiB console repeats its RAM across the 8 MiB window.
    // Read the alias only, with two distinct writes to our own test word.
    static volatile unsigned sample;
    auto* alias = reinterpret_cast<volatile const unsigned*>(
        (reinterpret_cast<unsigned>(&sample) & 0x1fffffu) | 0xa0200000u);
    sample = 0x1266ab95u;
    const bool mirrored = *alias == sample;
    sample = 0x7b425d31u;
    printf("LOOKUP mirrored_2MiB=%d\n", int(mirrored && *alias == sample));
    TIMER_CTRL(2) = 0x0200;
    if (check()) {
        report<dense>("dense", denseIndex, denseScan, denseLookup);
        report<plain>("plain", plainIndex, plainScan, plainLookup);
        report<sparse>("sparse", sparseIndex, sparseScan, sparseLookup);
        report<clustered>("clustered", clusteredIndex, clusteredScan, clusteredLookup);
        report<tiny>("tiny", tinyIndex, tinyScan, tinyLookup);
        printf("LOOKUP dispatch_ticks=%u\n",
               ticks<dense>([](unsigned key) { return dispatch(denseIndex.view(), key); }));
        printf("LOOKUP PASS\n");
    } else printf("LOOKUP FAIL\n");
    for (;;) {}
}
#endif
