// Headless libretro driver. Only read the mailbox written by the benchmark ROM.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <dlfcn.h>
#include <fstream>
#include <iterator>
#include <vector>

namespace {
struct GameInfo { const char* path; const void* data; std::size_t size; const char* meta; };
struct AVInfo { unsigned width, height, maxWidth, maxHeight; float aspect; double fps, sampleRate; };
template<class Signature>
Signature* symbol(void* lib, const char* name) {
    if (auto* p = dlsym(lib, name)) return reinterpret_cast<Signature*>(p);
    std::fprintf(stderr, "Missing libretro entry %s\n", name);
    std::exit(1);
}

bool run(void* core) {
    constexpr unsigned workRAM = 2;
    if (symbol<std::size_t(unsigned)>(core, "retro_get_memory_size")(workRAM) != 65536) return false;
    auto* ram = symbol<void*(unsigned)>(core, "retro_get_memory_data")(workRAM);
    if (!ram) return false;
    const auto* result = static_cast<const std::uint16_t*>(ram) + 0x8000 / 2;
    const auto step = symbol<void()>(core, "retro_run");
    for (unsigned i = 0; i < 900; ++i) {
        step();
        if (result[0] == 0xdead) return false;
        if (result[0] != 0x68de) continue;
        unsigned at = 1;
        for (auto name : {"fixedActor", "tinyScan", "tinyLookup", "orderedScan", "orderedLookup",
                          "denseScan", "denseLookup", "sparseScan", "sparseLookup", "clusteredScan", "clusteredLookup"}) {
            const unsigned bytes = result[at++], lines = result[at++];
            if (!lines) return false;
            std::printf("%s calls=128 index_bytes=%u median_vdp_lines=%u\n", name, bytes, lines);
        }
        return true;
    }
    return false;
}
}

int main(int argc, char** argv) {
    if (argc != 3) return 1;
    std::ifstream cartridge(argv[2], std::ios::binary);
    std::vector<unsigned char> contents{std::istreambuf_iterator<char>(cartridge), {}};
    if (contents.empty()) return 1;
    auto* core = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!core) {
        std::fprintf(stderr, "%s\n", dlerror());
        return 1;
    }
    auto connect = [core](const char* name, auto function) {
        symbol<void(decltype(function))>(core, name)(function);
    };
    connect("retro_set_environment", +[](unsigned cmd, void* data) {
        if (cmd == 2 || cmd == 3) *static_cast<bool*>(data) = false;
        return cmd == 2 || cmd == 3 || cmd == 10 || cmd == 11 || cmd == 37;
    });
    connect("retro_set_video_refresh", +[](const void*, unsigned, unsigned, std::size_t) {});
    connect("retro_set_audio_sample", +[](std::int16_t, std::int16_t) {});
    connect("retro_set_audio_sample_batch", +[](const std::int16_t*, std::size_t count) { return count; });
    connect("retro_set_input_poll", +[] {});
    connect("retro_set_input_state", +[](unsigned, unsigned, unsigned, unsigned) { return std::int16_t{}; });
    symbol<void()>(core, "retro_init")();
    const GameInfo game{argv[2], contents.data(), contents.size(), nullptr};
    if (!symbol<bool(const GameInfo*)>(core, "retro_load_game")(&game)) return 1;
    AVInfo av{};
    symbol<void(AVInfo*)>(core, "retro_get_system_av_info")(&av);
    const bool valid = run(core);
    symbol<void()>(core, "retro_unload_game")();
    symbol<void()>(core, "retro_deinit")();
    dlclose(core);
    if (!valid) std::fprintf(stderr, "Missing or invalid actor index results\n");
    return valid ? 0 : 1;
}
