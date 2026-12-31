#include "Performance.hpp"
#include "../../src/tools/editor/core/ToolProcess.hpp"
#include <Alpha/Contracts/IO.hpp>
#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <numeric>
#ifndef _WIN32
#include <sys/utsname.h>
#endif

namespace {
using namespace performance;
namespace fs = std::filesystem;
namespace io = Alpha::IO;
using Alpha::Engine::fail;
using Alpha::Engine::Status;

struct Options {
    fs::path bin, output, baseline, memory, probe, ecs, exe, rom, map;
    bool resources{}, archetypes{};
    unsigned runs{5};
    double tolerance{10};
};

Status parse(Options& options, int argc, char** argv) {
    auto numeric = [](Text text, auto& value) {
        auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
        return error == std::errc{} && end == text.data() + text.size();
    };
    for (int i = 1; i < argc; ++i) {
        Text arg = argv[i];
        if (arg == "--resources") { options.resources = true; continue; }
        if (arg == "--archetypes") { options.archetypes = true; continue; }
        auto split = arg.find('=');
        auto key = arg.substr(0, split);
        if (split == Text::npos && i + 1 == argc) return fail("missing argument for " + std::string(key));
        Text value = split == Text::npos ? Text(argv[++i]) : arg.substr(split + 1);
        if (value.empty() || value.starts_with("--")) return fail("missing argument for " + std::string(key));
        if (key == "--bin") options.bin = value;
        else if (key == "--output") options.output = value;
        else if (key == "--baseline") options.baseline = value;
        else if (key == "--ps1-memory") options.memory = value;
        else if (key == "--ps1-probe") options.probe = value;
        else if (key == "--ps1-ecs") options.ecs = value;
        else if (key == "--ps1-exe") options.exe = value;
        else if (key == "--megadrive-rom") options.rom = value;
        else if (key == "--megadrive-map") options.map = value;
        else if (key == "--runs") {
            if (!numeric(value, options.runs) || !options.runs || options.runs > 51)
                return fail("use 1..51 runs");
        } else if (key == "--tolerance") {
            if (!numeric(value, options.tolerance) || !std::isfinite(options.tolerance) || options.tolerance < 0)
                return fail("invalid tolerance");
        } else return fail("unknown option " + std::string(key));
    }
    if (options.output.empty()) return fail("missing --output");
    if (options.bin.empty() && (options.resources || options.archetypes))
        return fail("use --bin with --resources or --archetypes");
    for (auto path : {&options.baseline, &options.memory, &options.probe, &options.ecs,
                      &options.exe, &options.rom, &options.map}) {
        if (path->empty()) continue;
        std::error_code ec;
        if (!fs::is_regular_file(*path, ec)) return fail("missing input " + path->string());
        if (fs::equivalent(*path, options.output, ec)) return fail("output would overwrite an input");
    }
    return {};
}

Result<std::string> read(const fs::path& path) {
    io::InputFile file(path, io::binary);
    if (!file) return fail("cannot open " + path.string());
    auto text = file.rest();
    if (file.fail()) return fail("cannot read " + path.string());
    return text;
}

Status consoles(Measurements& report, const Options& args) {
    for (auto [path, parse] : {std::pair{&args.memory, &Measurements::ps1Memory},
                               {&args.probe, &Measurements::ps1Probe}, {&args.ecs, &Measurements::ps1Ecs},
                               {&args.map, &Measurements::memoryMap}}) {
        if (path->empty()) continue;
        auto text = read(*path);
        if (!text) return fail(text.error());
        if (!(report.*parse)(*text)) return fail("invalid or inconsistent report " + path->string());
    }
    for (auto [path, parse] : {std::pair{&args.exe, &Measurements::ps1Image},
                               {&args.rom, &Measurements::cartridge}}) {
        if (path->empty()) continue;
        std::error_code ec;
        auto size = fs::file_size(*path, ec);
        std::array<char, 272> header;
        io::InputFile file(*path, io::binary);
        if (ec || !file.read(header.data(), header.size()) || !(report.*parse)({header.data(), header.size()}, size))
            return fail("invalid console image " + path->string());
    }
    return {};
}

Status desktop(Measurements& report, Object& workload, const Options& args) {
#ifdef _WIN32
    char host[MAX_COMPUTERNAME_LENGTH + 1];
    DWORD length = sizeof(host);
    if (!GetComputerNameA(host, &length)) return fail("cannot read computer name");
    SYSTEM_INFO info{};
    GetNativeSystemInfo(&info);
    workload["host"] = host;
    workload["system"] = "Windows";
    workload["machine"] = info.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_ARM64 ? "ARM64" :
                          info.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64 ? "AMD64" : "x86";
#else
    utsname info{};
    if (uname(&info)) return fail("cannot read host name");
    workload["host"] = info.nodename;
    workload["system"] = info.sysname;
    workload["machine"] = info.machine;
#endif
    workload["runs"] = args.runs;
    std::error_code ec;
    auto bin = fs::absolute(args.bin, ec);
    if (ec) return fail("invalid benchmark directory");
    std::map<std::string, std::vector<double>> samples;
    for (unsigned run = 0; run < args.runs; ++run) {
        Measurements sample;
        for (auto [name, parse] : {std::pair{"Frames", &Measurements::frames},
                                   {"Components", &Measurements::components}, {"Archetype", &Measurements::archetypes},
                                   {"ResourceGraph", &Measurements::resources}}) {
            if ((parse == &Measurements::archetypes && !args.archetypes) ||
                (parse == &Measurements::resources && !args.resources)) continue;
            auto exe = bin / ("Alpha" + std::string(name) + "Benchmark");
#ifdef _WIN32
            exe += ".exe";
#endif
            auto path = exe.u8string();
            std::vector<std::string> command{std::string(path.begin(), path.end())};
            if (parse == &Measurements::resources) command.emplace_back("51");
            using Clock = std::chrono::steady_clock;
            auto deadline = Clock::now() + std::chrono::seconds(120);
            std::string output;
            Editor::ToolProcess child;
            auto result = child.run(command, output, [&] { return Clock::now() >= deadline; }, name, true);
            if (!result) return result;
            if (!(sample.*parse)(output)) return fail("invalid benchmark output from " + exe.string());
        }
        if (!valid(sample.values)) return fail("invalid measurement");
        for (auto& [key, value] : sample.values) samples[key].push_back(number(value));
    }
    for (auto& [key, times] : samples) {
        std::ranges::sort(times);
        report.values[key] = std::midpoint(times[(times.size() - 1) / 2], times[times.size() / 2]);
    }
    return {};
}

Status writeReport(const fs::path& path, const Value& report) {
    auto text = Alpha::Json::Codec{}.serialize(report);
    if (!text) return fail(text.error());
    auto temp = path;
    temp += ".tmp-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    // Open exclusively, then borrow the handle until the complete JSON is written.
#ifdef _WIN32
    auto* file = ::_wfopen(temp.c_str(), L"wbx");
#else
    auto* file = std::fopen(temp.c_str(), "wbx");
#endif
    if (!file) return fail("cannot create " + temp.string());
    std::error_code ec;
#ifndef _WIN32
    fs::permissions(temp, fs::perms::owner_read | fs::perms::owner_write, ec);
#endif
    const bool written = !ec && (io::OutputFile(file) << *text << '\n');
    if (std::fclose(file) == 0 && written) {
        fs::rename(temp, path, ec);
        if (!ec) return {};
    }
    fs::remove(temp, ec);
    return fail("cannot write " + path.string());
}

Result<int> execute(int argc, char** argv) {
    Options options;
    if (auto result = parse(options, argc, argv); !result) return fail(result.error());
    Value baseline;
    if (!options.baseline.empty()) {
        auto raw = read(options.baseline);
        if (!raw) return fail(raw.error());
        auto parsed = Alpha::Json::Codec{}.parse(*raw);
        if (!parsed) return fail(parsed.error());
        baseline = std::move(*parsed);
    }
    Object workload{{"version", 1}};
    Measurements report;
    if (auto status = consoles(report, options); !status) return fail(status.error());
    if (!options.bin.empty()) {
        if (auto status = desktop(report, workload, options); !status) return fail(status.error());
    }
    auto failed = compare(report.values, workload, options.baseline.empty() ? nullptr : &baseline, options.tolerance);
    if (!failed) return fail(failed.error());
    Object doc{{"workload", std::move(workload)}, {"metrics", std::move(report.values)}};
    if (auto status = writeReport(options.output, std::move(doc)); !status) return fail(status.error());
    return failed->empty() ? 0 : 1;
}
}

int main(int argc, char** argv) {
    if (argc == 2 && (Text(argv[1]) == "--help" || Text(argv[1]) == "-h")) {
        io::out() << "AlphaPerformance --output report.json [--baseline reference.json] [--tolerance percent]\n"
                     "  [--bin directory [--runs 1..51] [--resources] [--archetypes]]\n"
                     "  [--ps1-memory file] [--ps1-probe log] [--ps1-ecs log] [--ps1-exe file]\n"
                     "  [--megadrive-rom file] [--megadrive-map file]\n";
        return 0;
    }
    auto result = execute(argc, argv);
    if (result) return *result;
    io::err() << "Benchmark error: " << result.error() << '\n';
    return 1;
}
