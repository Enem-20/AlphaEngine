// Optional standalone host probe for synchronous software libretro cores.
// Only explicitly supplied libraries are loaded, outside the editor process.
#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace {
struct Game { const char* path; const void* data; std::size_t bytes; const char* metadata; };
struct System { const char* name; const char* version; const char* formats; bool path, blockExtract; };
struct Av { unsigned width, height, maxWidth, maxHeight; float aspect; double fps, sampleRate; };

[[noreturn]] void stop(const char* message) {
    std::fprintf(stderr,"AlphaRetroProfile: %s\n",message);
    std::exit(EXIT_FAILURE);
}

struct Core {
#ifdef _WIN32
    HMODULE library;
#else
    void* library;
#endif
    explicit Core(const std::filesystem::path& file) {
#ifdef _WIN32
        library = LoadLibraryW(file.c_str());
#else
        library = dlopen(file.c_str(), RTLD_LOCAL | RTLD_NOW);
#endif
        if (!library) stop("Cannot load supplied core");
    }
    template<class F> F* symbol(const char* name) {
#ifdef _WIN32
        auto entry = GetProcAddress(library,name);
#else
        auto entry = dlsym(library,name);
#endif
        if (!entry) stop(name);
        return reinterpret_cast<F*>(entry);
    }
    void connect(const char* name, auto callback) {
        symbol<void(decltype(callback))>(name)(callback);
    }
    ~Core() {
#ifdef _WIN32
        FreeLibrary(library);
#else
        dlclose(library);
#endif
    }
};

struct Probe {
    unsigned videos{}, held{}, width{}, height{}, keys{};
    std::uint64_t samples{};
    bool shutdown{};
} state;
std::string firmware;
bool environment(unsigned cmd,void* data) {
    if (cmd == 7) { state.shutdown = true; return true; }
    if (cmd == 11 || cmd == 37) return true;
    if (!data) return false;
    switch (cmd) {
        case 2: case 3: *static_cast<bool*>(data) = false; return true;
        case 9: *static_cast<const char**>(data) = firmware.c_str(); return true;
        case 10: {
            unsigned format{};
            static_assert(sizeof(unsigned)==4);
            std::memcpy(&format,data,sizeof(format));
            return format<=2;
        }
        default: return false;
    }
}
void video(const void* pixels,unsigned w,unsigned h,std::size_t pitch) {
    if (pixels && w && h && pitch) { ++state.videos; state.width=w; state.height=h; }
}
std::int16_t input(unsigned port,unsigned device,unsigned index,unsigned key) {
    return !port && device==1 && !index && key<16 && (state.keys&(1u<<key));
}

void measure(Core& core, const Game& game, const char* file,unsigned frames,bool move) {
    if (core.symbol<unsigned()>("retro_api_version")()!=1) stop("Expected libretro API 1");
    core.connect("retro_set_environment",environment);
    core.connect("retro_set_video_refresh",video);
    core.connect("retro_set_audio_sample",+[](std::int16_t,std::int16_t) { ++state.samples; });
    core.connect("retro_set_audio_sample_batch",+[](const std::int16_t*,std::size_t n) { state.samples+=n; return n; });
    core.connect("retro_set_input_poll",+[] {});
    core.connect("retro_set_input_state",input);
    core.symbol<void()>("retro_init")();
    if (!core.symbol<bool(const Game*)>("retro_load_game")(&game)) stop("Core rejected content");
    Av av{};
    core.symbol<void(Av*)>("retro_get_system_av_info")(&av);
    if (!std::isfinite(av.fps) || av.fps<1 || av.fps>1000) stop("Invalid refresh rate");
    auto run=core.symbol<void()>("retro_run");
    const auto ram=core.symbol<std::size_t(unsigned)>("retro_get_memory_size")(2);
    constexpr unsigned warm=60;
    for (unsigned i=0;i<warm && !state.shutdown;++i) run();
    if (state.shutdown) stop("Core stopped during warmup");
    state={};
    const double budget=1.e9/av.fps;
    unsigned late{};
    std::vector<long long> times;
    times.reserve(frames);
    using Clock = std::chrono::steady_clock;
    for (unsigned i=0;i<frames;++i) {
        state.keys = move ? (i/90%2 ? 64 : 128) : 0;
        const unsigned before=state.videos;
        auto start=Clock::now();
        run();
        auto elapsed=std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-start).count();
        if (state.shutdown) stop("Core stopped before capture completed");
        times.push_back(elapsed);
        late+=elapsed>budget;
        state.held+=before==state.videos;
    }
    core.symbol<void()>("retro_unload_game")();
    core.symbol<void()>("retro_deinit")();
    if (!state.videos) stop("No software video frames captured");
    std::ranges::sort(times);
    auto p=[&](unsigned percent) { return times[(frames*percent-1)/100]; };
    auto* output=std::fopen(file,"wbx");
    if (!output) stop("Cannot create report. Choose a new path.");
    int bytes=std::fprintf(output,
        "{\"schema\":\"AlphaRetro1\",\"frames\":%u,\"warmup\":%u,\"budgetNs\":%lld,"
        "\"p50Ns\":%lld,\"p95Ns\":%lld,\"p99Ns\":%lld,\"peakNs\":%lld,\"late\":%u,"
        "\"held\":%u,\"ram\":%llu,\"width\":%u,\"height\":%u,\"samples\":%llu,\"moving\":%s}\n",
        frames,warm,std::llround(budget),p(50),p(95),p(99),times.back(),late,state.held,
        static_cast<unsigned long long>(ram),state.width,state.height,static_cast<unsigned long long>(state.samples),
        move?"true":"false");
    if (std::fclose(output) || bytes<0) stop("Cannot finish report");
    std::printf("retro_run on host, %u frames: p50 %.3f ms p95 %.3f ms p99 %.3f ms, %u over budget, %u without new video\n",
        frames,p(50)*1.e-6,p(95)*1.e-6,p(99)*1.e-6,late,state.held);
}
}
int main(int argc,char** argv) {
    if (argc<4 || argc>7) stop("Usage: AlphaRetroProfile CORE IMAGE OUTPUT.retroprofile [FRAMES] [idle|walk] [SYSTEM_DIR]");
    namespace fs=std::filesystem;
    std::error_code ec;
    const auto core=fs::canonical(argv[1],ec);
    if (ec || !fs::is_regular_file(core,ec)) stop("Core not found");
    const auto source=fs::canonical(argv[2],ec);
    if (ec || !fs::is_regular_file(source,ec)) stop("Image not found");
    const auto path=source.string();
    firmware=(argc==7?fs::canonical(argv[6],ec):source.parent_path()).string();
    if (ec || !fs::is_directory(firmware,ec)) stop("Missing firmware directory");
    unsigned frames=600;
    if (argc>=5) {
        std::string_view text=argv[4];
        const auto end=text.data()+text.size();
        const auto count=std::from_chars(text.data(),end,frames);
        if (count.ec!=std::errc{} || count.ptr!=end || !frames || frames>36000) stop("Use 1..36000 frames");
    }
    const std::string_view mode=argc>5?argv[5]:"idle";
    if (mode!="idle" && mode!="walk") stop("Use idle or walk");
    Core emulator(core);
    System sys{};
    emulator.symbol<void(System*)>("retro_get_system_info")(&sys);
    std::vector<unsigned char> content;
    if (!sys.path) {
        const auto n=fs::file_size(source,ec);
        if (ec || !n || n>(64u<<20)) stop("In-memory content must be at most 64 MiB");
        content.resize(std::size_t(n));
        auto* f=std::fopen(path.c_str(),"rb");
        if (!f) stop("Cannot open image");
        const auto count=std::fread(content.data(),1,content.size(),f);
        if (std::fclose(f) || count!=n) stop("Short read");
    }
    measure(emulator,{path.c_str(),content.empty()?nullptr:content.data(),content.size(),nullptr},argv[3],frames,mode=="walk");
}
