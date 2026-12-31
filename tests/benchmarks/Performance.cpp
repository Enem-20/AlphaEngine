#include "Performance.hpp"
#include <array>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <optional>
#include <regex>

namespace performance {
namespace {
// A concatenated log can contain two successful runs. Never mix their data.
template<unsigned N, class T = std::uint64_t>
std::optional<std::array<T, N>> fields(Text text, const std::string& pattern, int radix = 10,
                                      std::regex::flag_type flags = std::regex::ECMAScript) {
    if (text.empty()) return {};
    const std::regex expression(pattern, flags);
    std::cregex_iterator it(text.data(), text.data() + text.size(), expression), end;
    if (it == end || it->size() != N + 1) return {};
    std::array<T, N> result{};
    for (unsigned i = 0; i < N; ++i) {
        const auto& group = (*it)[i + 1];
        std::from_chars_result parsed;
        if constexpr (std::integral<T>) parsed = std::from_chars(group.first, group.second, result[i], radix);
        else parsed = std::from_chars(group.first, group.second, result[i]);
        if (parsed.ec != std::errc{} || parsed.ptr != group.second) return {};
    }
    if (++it != end) return {};
    return result;
}

template<class T, std::size_t N>
void record(Object& values, const std::string& prefix, const std::array<T, N>& numbers,
            const char* const (&names)[N], Text suffix = {}) {
    for (std::size_t i = 0; i < N; ++i) values[prefix + names[i] + std::string(suffix)] = numbers[i];
}
}

bool Measurements::ps1Memory(Text report) {
    auto data = fields<3>(report, R"(^\s*RAM1\s+(\d+)\s+(\d+)\s+(\d+)\s*$)");
    if (!data) return false;
    auto [total, used, reserve] = *data;
    if (total != 2097152 || !used || used > total || reserve > total - used) return false;
    values["ps1.static_bytes"] = used;
    std::printf("PS1 free after reserve: %u bytes\n", unsigned(total - used - reserve));
    return true;
}

bool Measurements::ps1Probe(Text log) {
    auto frames = fields<3>(log, R"(PROBE frames=(\d+) vblank=(\d+).*? over=(\d+))");
    auto pool = fields<3>(log, R"(PROBE pool=(\d+)/(\d+) peak=(\d+))");
    if (!frames || !pool || !fields<0>(log, R"(PROBE 2MB=1\b)")) return false;
    auto [count, vblank, over] = *frames;
    auto [used, bytes, peak] = *pool;
    if ((count != 360 && count != 1200) || count != vblank || over ||
        !bytes || bytes > 2097152 || used > peak || peak > bytes) return false;
    if (count == 1200 && !fields<0>(log, R"(PROBE frames=1200 .*?vsync=1200 missing=0\b)")) return false;
    auto times = fields<3>(log, count == 1200
        ? R"(PROBE work_ticks p50=(\d+) p95=(\d+) p99=(\d+))"
        : R"(PROBE p00=\d+ .*?p50=(\d+) .*?p95=(\d+) p99=(\d+))");
    if (!times) return false;
    values["ps1.pool_peak_bytes"] = peak;
    record(values, "ps1." + std::to_string(count) + "frames.", *times, {"p50", "p95", "p99"}, "_ticks");
    return true;
}

bool Measurements::ps1Ecs(Text log) {
    if (!fields<0>(log, R"(ECS PASS\b)") || log.contains("ECS FAIL")) return false;
    for (int count : {42, 128}) {
        auto times = fields<4>(log, "ECS objects=" + std::to_string(count) + " moving=" +
            (count == 42 ? "1" : "128") +
            R"( steps=8 fixed_p50=(\d+) dense_p50=(\d+) fixed_p95=(\d+) dense_p95=(\d+))");
        if (!times) return false;
        record(values, "ps1.ecs." + std::to_string(count) + ".", *times,
               {"fixed_p50", "tables_p50", "fixed_p95", "tables_p95"}, "_ticks");
    }
    return true;
}

bool Measurements::ps1Image(Text header, std::uintmax_t bytes) {
    if (!header.starts_with("PS-X EXE") || bytes <= 2048) return false;
    values["ps1.exe_bytes"] = bytes;
    return true;
}

bool Measurements::cartridge(Text header, std::uintmax_t bytes) {
    if (header.size() < 272 || header.substr(256, 16) != "SEGA MEGA DRIVE " ||
        bytes <= 512 || bytes > 4194304) return false;
    values["megadrive.rom_bytes"] = bytes;
    return true;
}

bool Measurements::memoryMap(Text layout) {
    auto address = [&](const char* symbol) {
        return fields<1>(layout, std::string(R"(^[ \t]*0x([0-9a-fA-F]+)\s+)") + symbol + R"(\s*=)", 16,
                         std::regex::ECMAScript | std::regex::multiline);
    };
    auto start = address("__data_begin"), end = address("__bss_end"), stack = address("__stack");
    if (!start || !end || !stack || start->front() != 0xff0000 || stack->front() != 0xfffffc ||
        end->front() < start->front() || end->front() > stack->front() - 4096) return false;
    values["megadrive.static_bytes"] = end->front() - start->front();
    return true;
}

bool Measurements::frames(Text output) {
    auto times = fields<3, double>(output,
        R"(objects=100000 warmup=40 frames=300 p50_us=([\d.]+) p95_us=([\d.]+) p99_us=([\d.]+))");
    if (!times) return false;
    record(values, "ecs.", *times, {"p50", "p95", "p99"}, "_us");
    return true;
}

bool Measurements::components(Text output) {
    auto times = fields<2, double>(output, R"(create median ([\d.]+) ms, lookup and update median ([\d.]+) ms)");
    auto miss = fields<1, double>(output, R"(absent component median ([\d.]+) ms)");
    if (!times || !miss) return false;
    record(values, "components.", *times, {"create", "update"}, "_ms");
    values["components.miss_ms"] = miss->front();
    return true;
}

bool Measurements::archetypes(Text output) {
    auto sizes = fields<3>(output, "slots=32768 warmup=40 frames=301 runs_per_mode=2 "
        R"(fixed_bytes=(\d+) moving_bytes=(\d+) both_tables_bytes=(\d+))");
    if (!sizes) return false;
    record(values, "archetype.", *sizes, {"fixed", "moving", "both_tables"}, "_bytes");
    for (int changes : {0, 256, 8192, 32768}) {
        auto times = fields<4, double>(output, std::string(changes ? "moving=16384" : "moving=32768") +
            " changed_per_frame=" + std::to_string(changes) +
            R"( fixed_p50_us=([\d.]+) fixed_p95_us=([\d.]+) tables_p50_us=([\d.]+) tables_p95_us=([\d.]+) )");
        if (!times) return false;
        record(values, "archetype." + std::to_string(changes) + ".", *times,
               {"fixed_p50", "fixed_p95", "tables_p50", "tables_p95"}, "_us");
    }
    for (int count : {42, 128}) {
        auto times = fields<2, double>(output, "small_objects=" + std::to_string(count) + " moving=" +
            (count == 42 ? "1" : "128") + R"( fixed_p50_ns=([\d.]+) tables_p50_ns=([\d.]+))");
        if (!times) return false;
        record(values, "small." + std::to_string(count) + ".", *times, {"fixed", "tables"}, "_p50_ns");
    }
    return true;
}

bool Measurements::resources(Text output) {
    for (std::string layout : {"indexed", "copies", "shared"}) {
        auto data = fields<3, double>(output, "asav " + layout +
            R"(\s+bytes=(\d+) encode_median_us=([\d.]+) decode_median_us=([\d.]+))");
        if (!data) return false;
        record(values, "asav." + layout, *data, {"_bytes", "_encode_us", "_decode_us"});
    }
    return true;
}

double number(const Value& value) {
    if (auto p = value.getIf<std::int64_t>()) return double(*p);
    if (auto p = value.getIf<std::uint64_t>()) return double(*p);
    if (auto p = value.getIf<double>()) return *p;
    return std::numeric_limits<double>::quiet_NaN();
}

bool valid(const Object& metrics) {
    if (metrics.empty()) return false;
    for (auto& [name, raw] : metrics) {
        auto value = number(raw);
        if (!std::isfinite(value) || value < 0 ||
            (!value && name != "ps1.pool_peak_bytes" && name != "megadrive.static_bytes")) return false;
    }
    return true;
}

Result<std::vector<std::string>> compare(const Object& metrics, const Object& workload,
                                        const Value* baseline, double tolerance) {
    if (!std::isfinite(tolerance) || tolerance < 0) return std::unexpected("invalid tolerance");
    if (!valid(metrics)) return std::unexpected("empty or invalid metric set");
    const Object* old{};
    if (baseline) {
        auto host = baseline->find("workload"), data = baseline->find("metrics");
        if (!host || *host != Value(workload)) return std::unexpected("different host or workload");
        if (!data || !(old = data->getIf<Object>()) || !valid(*old)) return std::unexpected("invalid baseline");
        if (old->size() != metrics.size()) return std::unexpected("metric set changed");
    }
    std::vector<std::string> failed;
    for (auto& [name, raw] : metrics) {
        auto value = number(raw);
        if (old && !old->contains(name)) return std::unexpected("metric set changed");
        std::printf("%s: %.15g", name.c_str(), value);
        if (old) {
            auto reference = number(old->at(name));
            if (reference) std::printf(" (%+.2f%%)", (value / reference - 1) * 100);
            else std::printf(" (+%.15g bytes)", value);
            const double allowed = name.ends_with("_bytes") ? 0 : tolerance;
            if (value > reference * (1 + allowed / 100)) {
                failed.push_back(name);
                std::printf(" FAIL");
            }
        }
        std::puts("");
    }
    return failed;
}
}
