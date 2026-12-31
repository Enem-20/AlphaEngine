// Headless host tests for Orbit and AudioTest on a local BlastEm libretro core.
#include <algorithm>
#include <array>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <new>
#include <span>
#include <string>
#include <string_view>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace {
namespace fs = std::filesystem;
constexpr unsigned width = 320, height = 224, warmup = 90, hold = 24, audioFrames = 240;
using Frame = std::array<std::uint32_t, width * height>;
using Bytes = std::vector<unsigned char>;
using Samples = std::span<const std::int16_t>;
enum Mode { Idle, Left, Right, Up, Down, Boost, Collect, Reset, Save, Load, Corrupt, Route, Pal, Audio };
constexpr const char* names[]{"idle", "left", "right", "up", "down", "boost", "collect", "reset",
                              "save", "load", "corrupt", "route", "pal", "audio"};

void require(bool ok, const char* message) {
    if (!ok) {
        std::fprintf(stderr, "%s\n", message);
        std::exit(1);
    }
}

// RGB8 PNG with stored DEFLATE blocks. No image codecs are needed on the host.
void png(const fs::path& path, const Frame& image) {
    Bytes file{137,80,78,71,13,10,26,10};
    auto big = [](Bytes& out, std::uint32_t n) {
        for (int shift : {24, 16, 8, 0}) out.push_back(n >> shift);
    };
    auto chunk = [&](std::string_view tag, const Bytes& data) {
        big(file, data.size());
        const auto start = file.size();
        file.insert(file.end(), tag.begin(), tag.end());
        file.insert(file.end(), data.begin(), data.end());
        std::uint32_t crc = ~0u;
        for (auto byte : std::span(file).subspan(start)) {
            crc ^= byte;
            for (unsigned bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0u);
        }
        big(file, ~crc);
    };
    Bytes header;
    big(header, width);
    big(header, height);
    header.insert(header.end(), {8,2,0,0,0});
    chunk("IHDR", header);
    Bytes rows{0x78, 0x01};
    std::uint32_t a = 1, b = 0;
    auto emit = [&](unsigned char byte) {
        rows.push_back(byte);
        a = (a + byte) % 65521;
        b = (b + a) % 65521;
    };
    constexpr unsigned rowBytes = 1 + 3 * width;
    for (unsigned y = 0; y < height; ++y) {
        rows.push_back(y + 1 == height);
        for (auto n : {rowBytes, ~rowBytes}) {
            rows.push_back(n);
            rows.push_back(n >> 8);
        }
        emit(0);
        for (auto pixel : std::span(image).subspan(y * width, width))
            for (int shift : {16, 8, 0}) emit(pixel >> shift);
    }
    big(rows, b << 16 | a);
    chunk("IDAT", rows);
    chunk("IEND", {});
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(file.data()), file.size());
    out.close();
    require(bool(out), "Cannot write emulator capture");
}

// Remove the emulated analog DC level before measuring RMS and crossing frequency.
struct Signal {
    double mean{}, rms{};
    Signal(Samples s, unsigned channel) {
        double squares{};
        for (std::size_t i = channel; i < s.size(); i += 2) {
            mean += s[i];
            squares += double(s[i]) * s[i];
        }
        const auto n = s.size() / 2;
        mean /= n;
        rms = std::sqrt(std::max(0., squares / n - mean * mean));
    }
};

void verifyAudio(Samples pcm) {
    const double step = double(pcm.size()) / (2 * audioFrames);
    require(step >= 500 && pcm.size() % 2 == 0, "Insufficient stereo samples");
    auto block = [&](int frame, int duration) {
        const auto first = std::size_t(std::nearbyint(frame * step));
        const auto last = std::size_t(std::nearbyint((frame + duration) * step));
        require(last <= pcm.size() / 2 && last > first && last - first >= step * duration - 2,
                "Incomplete audio window");
        return pcm.subspan(2 * first, 2 * (last - first));
    };
    int first = 2;
    while (first < 80 && Signal(block(first, 1), 0).rms <= 80) ++first;
    require(first < 80, "Missing PSG output");
    const int base = first - 6;
    auto measure = [&](const char* name, int frame, int duration, int hz = 0, int side = -1) {
        auto s = block(base + frame, duration);
        Signal channels[]{{s, 0}, {s, 1}};
        const auto [quiet, loud] = std::minmax(channels[0].rms, channels[1].rms);
        std::printf("%s  L %.1f  R %.1f RMS", name, channels[0].rms, channels[1].rms);
        if (side < 0) require(quiet >= 80 && loud <= 1.2 * quiet, "Stereo signal missing or unbalanced");
        else require(channels[side].rms >= 80 && channels[side].rms >= 5 * channels[1 - side].rms, "Wrong pan");
        if (hz) {
            const unsigned ch = side == 1;
            const double mean = channels[ch].mean;
            unsigned crossings{};
            for (std::size_t i = ch + 2; i < s.size(); i += 2)
                crossings += s[i - 2] < mean && s[i] >= mean;
            const double frequency = 60. * crossings / duration;
            std::printf("  %.0f Hz", frequency);
            require(std::abs(frequency - hz) <= hz * .07 + 60. / duration, "Unexpected frequency");
        }
        std::puts("");
        return loud;
    };
    measure("PSG square", 8, 8, 850);
    measure("PSG white noise", 24, 8);
    measure("FM 1 left", 40, 6, 350, 0);
    measure("FM 6 right", 50, 6, 350, 1);
    measure("ADPCM -> PCM 8 kHz", 60, 8, 500);
    measure("PCM 4 kHz", 79, 2, 250);
    measure("PCM 16 kHz right", 84, 3, 1000, 1);
    const auto near = measure("PCM near left", 93, 2, 500, 0);
    const auto far = measure("PCM far right", 97, 2, 500, 1);
    require(far / near > .4 && far / near < .65, "Unexpected spatial attenuation");
    const auto loud = measure("FM right", 107, 4, 430, 1);
    const auto quiet = measure("FM left after listener move", 113, 4, 430, 0);
    require(quiet / loud > .08 && quiet / loud < .3, "Unexpected master attenuation");
    for (int frame : {20, 36, 73, 90, 102, 121, 128})
        for (unsigned channel : {0u, 1u})
            require(Signal(block(base + frame, 1), channel).rms <= 20, "Channel not silent");
}

// The libretro ABI uses native-endian XRGB8888 and interleaved stereo samples.
struct GameInfo { const char* path; const void* data; std::size_t size; const char* meta; };
struct AVInfo { unsigned width, height, maxWidth, maxHeight; float aspect; double fps, sampleRate; };
struct Transfer { Frame image; std::array<unsigned char, 32768> sram; };
struct Frontend {
    Frame* image{};
    unsigned format{}, visibleHeight{}, buttons{};
    bool valid{}, listen{};
    std::vector<std::int16_t> pcm;
} host;

bool environment(unsigned cmd, void* data) {
    if (cmd == 2 || cmd == 3) { // Crop overscan and request a real framebuffer.
        *static_cast<bool*>(data) = false;
        return true;
    }
    if (cmd == 10) {
        std::memcpy(&host.format, data, sizeof(host.format));
        return host.format == 1;
    }
    return cmd == 11 || cmd == 37;
}

void video(const void* data, unsigned w, unsigned h, std::size_t pitch) {
    if (!data || host.format != 1 || w != width || h != host.visibleHeight || pitch < w * 4 || pitch > 16384) return;
    auto row = static_cast<const unsigned char*>(data) + ((h - height) / 2) * pitch;
    for (unsigned y = 0; y < height; ++y)
        std::memcpy(host.image->data() + y * width, row + y * pitch, width * 4);
    host.valid = true;
}

void sample(std::int16_t l, std::int16_t r) {
    if (host.listen) host.pcm.insert(host.pcm.end(), {l,r});
}

std::size_t batch(const std::int16_t* samples, std::size_t count) {
    if (host.listen && samples) host.pcm.insert(host.pcm.end(), samples, samples + 2 * count);
    return count;
}

std::int16_t input(unsigned port, unsigned device, unsigned index, unsigned key) {
    return port == 0 && device == 1 && index == 0 && key < 16 && (host.buttons & (1u << key));
}

unsigned buttons(Mode mode, unsigned frame) {
    if (frame < warmup) return 0;
    const auto tick = frame - warmup;
    // BlastEm maps Genesis B to libretro joypad A.
    constexpr unsigned save = 1, start = 8, up = 16, down = 32, left = 64, right = 128, boost = 256;
    switch (mode) {
        case Left: return left;
        case Right: return right;
        case Up: return up;
        case Down: return down;
        case Reset: return tick >= 90 ? start : right | boost;
        case Save: return tick >= 90 ? start | save : right | boost;
        case Collect: case Boost: return right | boost;
        case Load: case Corrupt: return tick < 4 ? start | boost : 0;
        case Route: case Pal: return boost | ((tick / 96) % 2 ? left : right);
        default: return 0;
    }
}

template<class Signature>
Signature* symbol(void* lib, const char* name) {
    auto* fn = reinterpret_cast<Signature*>(dlsym(lib, name));
    require(fn != nullptr, name);
    return fn;
}

void capture(const fs::path& core, const fs::path& rom, Bytes& contents, Mode mode, Transfer& transfer) {
    auto* lib = dlopen(core.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!lib) require(false, dlerror());
    host.image = &transfer.image;
    host.visibleHeight = mode == Pal ? 240 : height;
    host.listen = mode == Audio || mode == Idle || mode == Boost || mode == Collect;
    if (host.listen) host.pcm.reserve(400000);
    auto connect = [lib](const char* name, auto function) { symbol<void(decltype(function))>(lib, name)(function); };
    connect("retro_set_environment", environment);
    connect("retro_set_video_refresh", video);
    connect("retro_set_audio_sample", sample);
    connect("retro_set_audio_sample_batch", batch);
    connect("retro_set_input_poll", +[] {});
    connect("retro_set_input_state", input);
    if (mode == Pal) std::memcpy(contents.data() + 0x1f0, "E  ", 3);
    GameInfo game{rom.c_str(), contents.data(), contents.size(), nullptr};
    symbol<void()>(lib, "retro_init")();
    require(symbol<bool(const GameInfo*)>(lib, "retro_load_game")(&game), "Could not load cartridge");
    AVInfo av{};
    symbol<void(AVInfo*)>(lib, "retro_get_system_av_info")(&av);
    const bool route = mode == Route || mode == Pal;
    if (route) require(std::abs(av.fps - (mode == Pal ? 50. : 60.)) <= 1, "Unexpected frame rate");

    void* sram = nullptr;
    if (mode == Save || mode == Load || mode == Corrupt) {
        sram = symbol<void*(unsigned)>(lib, "retro_get_memory_data")(0);
        const auto size = symbol<std::size_t(unsigned)>(lib, "retro_get_memory_size")(0);
        require(sram && size == transfer.sram.size(), "Expected 32768 bytes of cartridge SRAM");
        if (mode != Save) {
            std::memcpy(sram, transfer.sram.data(), size);
            if (mode == Corrupt) static_cast<unsigned char*>(sram)[54] ^= 1;
        }
    }
    unsigned frames = warmup + hold;
    if (route) frames = warmup + 1204;
    if (mode == Audio) frames = audioFrames;
    if (mode == Collect || mode == Reset || mode == Save)
        frames = warmup + 90 + (mode == Save ? 45 : mode == Reset ? 4 : 0);
    if (mode == Load || mode == Corrupt) frames = warmup + 45;

    auto run = symbol<void()>(lib, "retro_run");
    std::array<std::uint32_t, 16> ship{};
    int previous = 64, moves = 0;
    for (unsigned i = 0; i < frames; ++i) {
        host.buttons = buttons(mode, i);
        host.valid = false;
        run();
        if (i + 1 < warmup) continue;
        require(host.valid, "Missing or invalid XRGB8888 video frame");
        if (route) {
            auto line = std::span(transfer.image).subspan(111 * width, width);
            if (i + 1 == warmup) std::copy_n(line.begin() + 64, ship.size(), ship.begin());
            auto x = std::search(line.begin(), line.end(), ship.begin(), ship.end()) - line.begin();
            require(x < width && (x == previous || std::abs(x - previous) == 2), "Unexpected ship position");
            if (x != previous) ++moves;
            else require(!moves, "Duplicate frame during flight");
            previous = int(x);
        }
    }
    if (route) require(moves >= 1200, "Less than 1200 consecutive moves");
    if (mode == Save) {
        std::memcpy(transfer.sram.data(), sram, transfer.sram.size());
        std::string_view record(static_cast<const char*>(sram), transfer.sram.size());
        require(record.starts_with("\xa5ORBIT") && record.find("AFS1") != record.npos, "Missing save record");
    }
    for (auto& pixel : transfer.image) pixel &= 0xffffffu;
    symbol<void()>(lib, "retro_unload_game")();
    symbol<void()>(lib, "retro_deinit")();
    dlclose(lib);
    if (mode == Audio) {
        require(transfer.image.front() == 0x00ff00, "Audio cartridge did not reach the green success screen");
        verifyAudio(host.pcm);
    } else if (host.listen) {
        require(host.pcm.size() >= 10000, "Missing stereo audio");
        const auto power = Signal(Samples(host.pcm).last(10000), 0).rms;
        require(mode == Idle ? power <= 10 : power >= 40, "Unexpected sound level");
    }
}

// Each run loads a fresh core. Only the last image and explicitly saved SRAM
// cross the process boundary, including when testing a corrupt save record.
void isolated(const fs::path& core, const fs::path& rom, Bytes& contents, Mode mode, Transfer& transfer) {
    auto directory = (fs::temp_directory_path() / "alpha-blastem-XXXXXX").string();
    require(mkdtemp(directory.data()) != nullptr, "Could not create a test directory");
    std::fflush(nullptr);
    const auto pid = fork();
    if (!pid) {
        alarm(15);
        for (auto name : {"DISPLAY", "WAYLAND_DISPLAY", "DBUS_SESSION_BUS_ADDRESS"}) unsetenv(name);
        for (auto name : {"HOME", "XDG_CONFIG_HOME", "XDG_DATA_HOME"}) setenv(name, directory.c_str(), 1);
        setenv("SDL_AUDIODRIVER", "dummy", 1);
        setenv("SDL_VIDEODRIVER", "dummy", 1);
        require(chdir(directory.c_str()) == 0, "Cannot enter emulator test directory");
        capture(core, rom, contents, mode, transfer);
        std::fflush(nullptr);
        _exit(0);
    }
    int status{};
    pid_t done = -1;
    if (pid > 0) {
        do done = waitpid(pid, &status, 0); while (done < 0 && errno == EINTR);
    }
    fs::remove_all(directory);
    if (done < 0 || !WIFEXITED(status) || WEXITSTATUS(status)) {
        std::fprintf(stderr, "BlastEm failed in %s (status %d)\n", names[mode], status);
        std::exit(1);
    }
}

void verifyOrbit(const std::vector<Frame>& frames) {
    const auto& idle = frames[Idle];
    std::vector<int> ship;
    for (int y = 104; y < 120; ++y) for (int x = 64; x < 80; ++x) {
        const int p = y * width + x;
        if (idle[p] != frames[Left][p] && frames[Left][p] == frames[Right][p]) ship.push_back(p);
    }
    require(ship.size() >= 16, "Missing ship or no response to controller");
    auto movement = [&](Mode mode, int dx, int dy) {
        // Polling and sprite uploads may each take a frame.
        for (int distance = hold; distance >= int(hold) - 2; --distance) {
            const auto offset = distance * (dx + int(width) * dy);
            if (std::ranges::all_of(ship, [&](int p) { return idle[p] == frames[mode][p + offset]; })) {
                std::printf("%s  (%+d, %+d) px, %zu pixels matched\n", names[mode], dx * distance, dy * distance, ship.size());
                return;
            }
        }
        require(false, "Unexpected controller movement");
    };
    movement(Left, -1, 0);
    movement(Right, 1, 0);
    movement(Up, 0, -1);
    movement(Down, 0, 1);
    movement(Boost, 2, 0);
    bool score = false;
    int gem{};
    for (int y = 0; y < 16; ++y) for (int x = 0; x < 16; ++x) {
        const auto p = y * width + x;
        if (x >= 8 && y >= 8 && idle[p] != frames[Collect][p]) score = true;
        const auto next = p + 99 * width + 127;
        if (idle[p + 104 * width + 232] == frames[Collect][next] && idle[next] != frames[Collect][next]) ++gem;
    }
    require(score && gem >= 32, "Missing score or incorrect gem position after pickup");
    require(frames[Reset] == idle, "Start did not reset the scene");
    require(frames[Save] != idle && frames[Save] == frames[Load], "New emulator did not restore the save");
    require(frames[Corrupt] == idle, "Corrupt SRAM changed the starting scene");
    std::puts("Orbit passed 1200 consecutive moves in both NTSC and PAL, pickup, audio, reset and SRAM checks");
}
}

int main(int argc, char** argv) {
    fs::path core, output;
    bool audio{};
    for (int i = 2; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (arg == "--audio") audio = true;
        else if (arg == "--core" && i + 1 < argc) core = argv[++i];
        else if (arg == "--output" && i + 1 < argc) output = argv[++i];
        else require(false, "Invalid emulator option");
    }
    require(argc >= 2 && !core.empty(), "Usage: AlphaMegaDriveEmulator ROM --core LIB [--output DIR | --audio]");
    const auto rom = fs::absolute(argv[1]);
    core = fs::absolute(core);
    std::ifstream input(rom, std::ios::binary);
    Bytes contents((std::istreambuf_iterator<char>(input)), {});
    require(contents.size() >= 512 && fs::is_regular_file(core), "Missing core or invalid ROM");
    auto* memory = mmap(nullptr, sizeof(Transfer), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    require(memory != MAP_FAILED, "Could not allocate shared capture buffer");
    auto* transfer = new (memory) Transfer{};
    if (audio) isolated(core, rom, contents, Audio, *transfer);
    else {
        std::vector<Frame> frames(Audio);
        if (!output.empty()) fs::create_directories(output);
        for (unsigned i = Idle; i < Audio; ++i) {
            isolated(core, rom, contents, Mode(i), *transfer);
            frames[i] = transfer->image;
            if (!output.empty()) png(output / (std::string(names[i]) + ".png"), frames[i]);
        }
        verifyOrbit(frames);
    }
    munmap(memory, sizeof(Transfer));
}
