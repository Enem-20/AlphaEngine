#include "../Check.hpp"
#include "Performance.hpp"

namespace {
using namespace performance;

std::string replace(std::string input, Text from, Text to) {
    auto pos = input.find(from);
    CHECK(pos != Text::npos);
    input.replace(pos, from.size(), to);
    return input;
}

void ps1Ecs() {
    const std::string sample =
        "ECS objects=42 moving=1 steps=8 fixed_p50=8 dense_p50=4 fixed_p95=10 dense_p95=5\n"
        "ECS objects=128 moving=128 steps=8 fixed_p50=8 dense_p50=4 fixed_p95=10 dense_p95=5\n"
        "ECS PASS\n";
    Measurements report;
    CHECK(report.ps1Ecs(sample) && number(report.values.at("ps1.ecs.42.tables_p95_ticks")) == 5);
    for (auto& bad : {sample + sample, replace(sample, "PASS", "FAIL"), sample + "ECS FAIL\n",
                      replace(sample, "steps=8", "steps=4")}) CHECK(!Measurements{}.ps1Ecs(bad));
}

void desktop() {
    std::string sample = "slots=32768 warmup=40 frames=301 runs_per_mode=2 "
                         "fixed_bytes=10 moving_bytes=6 both_tables_bytes=9\n";
    for (auto change : {0, 256, 8192, 32768}) {
        sample += "moving=" + std::to_string(change ? 16384 : 32768) + " changed_per_frame=" +
            std::to_string(change) + " fixed_p50_us=5.2 fixed_p95_us=6 tables_p50_us=4.2 "
                                     "tables_p95_us=5 speedup_p50=1.2\n";
    }
    sample += "small_objects=42 moving=1 fixed_p50_ns=10 tables_p50_ns=2\n"
              "small_objects=128 moving=128 fixed_p50_ns=37 tables_p50_ns=12\n";
    Measurements report;
    CHECK(report.archetypes(sample) && report.values.size() == 23);
    CHECK(number(report.values.at("small.42.fixed_p50_ns")) == 10);
    CHECK(number(report.values.at("archetype.32768.fixed_p50_us")) == 5.2);
    CHECK(number(report.values.at("archetype.0.tables_p95_us")) == 5);
    for (auto& bad : {sample + sample, replace(sample, "moving=32768", "moving=16384"),
                      replace(sample, "8192", "4096"), replace(sample, "5.2", "5..2")})
        CHECK(!Measurements{}.archetypes(bad));
    CHECK(report.frames("objects=100000 warmup=40 frames=300 p50_us=1 p95_us=2.5 p99_us=3\n"));
    CHECK(report.components("create median 12.5 ms, lookup and update median 7 ms\nabsent component median 6 ms"));
    CHECK(report.resources("asav indexed bytes=1 encode_median_us=1 decode_median_us=2\n"
                           "asav copies  bytes=2 encode_median_us=3 decode_median_us=4\n"
                           "asav shared  bytes=3 encode_median_us=5 decode_median_us=6\n"));
    CHECK(report.values.size() == 38 && valid(report.values));
}

void consoleSizes() {
    const std::string exe = "PS-X EXE", rom = std::string(256, '\0') + "SEGA MEGA DRIVE ";
    const std::string layout = "  0x00fffffc __stack = 0xfffffc\n   0x00ff0000 __data_begin = .\n"
                               "  0x00ff1e50 __bss_end = .\n";
    Measurements report;
    CHECK(report.ps1Image(exe, 4096) && report.cartridge(rom, 1024) && report.memoryMap(layout));
    CHECK(report.values == Object{{"ps1.exe_bytes", 4096}, {"megadrive.rom_bytes", 1024},
                                  {"megadrive.static_bytes", 7760}});
    for (auto& bad : {std::string{}, layout + layout, replace(layout, "1e50", "f000"),
                      replace(layout, "ff0000", "fe0000")}) CHECK(!Measurements{}.memoryMap(bad));
    CHECK(!report.ps1Image(rom, 4096) && !report.ps1Image(exe, 2048));
    CHECK(!report.cartridge(exe, 4096) && !report.cartridge(rom, 4194305));
}

void limits() {
    const Object workload{{"version", 1}}, original{{"frame_us", 100}, {"static_bytes", 100}};
    const Value baseline = Object{{"workload", workload}, {"metrics", original}};
    auto compareWith = [&](Object metrics) { return compare(metrics, workload, &baseline, 10); };
    CHECK(compareWith({{"frame_us", 110}, {"static_bytes", 101}}) == std::vector<std::string>{"static_bytes"});
    CHECK(compareWith({{"frame_us", 111}, {"static_bytes", 99}}) == std::vector<std::string>{"frame_us"});
    CHECK(!compareWith({}) && !compareWith({{"frame_us", 100}}));
    CHECK(!compareWith({{"other_us", 100}, {"static_bytes", 100}}));
    CHECK(!compare(original, {}, &baseline, 10));
    CHECK(!compare(original, workload, &baseline, std::numeric_limits<double>::infinity()));
    CHECK(!compare(original, workload, &baseline, -1));
    CHECK(!valid({{"frame_us", false}}) && !valid({{"frame_us", std::numeric_limits<double>::quiet_NaN()}}));
    CHECK(!valid({{"frame_us", 0}}) && !valid({{"frame_us", -1}}));
}

void ps1() {
    const std::string sample = "PROBE 2MB=1 START=10\nPROBE frames=360 vblank=360 work=10 over=0\n"
        "PROBE pool=50/100 peak=77\nPROBE p00=1 p25=2 p50=3 p75=4 p95=5 p99=6 max=7\n";
    Measurements report;
    CHECK(report.ps1Memory("RAM1 2097152 1835008 262144") && report.ps1Probe(sample));
    CHECK(number(report.values.at("ps1.pool_peak_bytes")) == 77);
    CHECK(number(report.values.at("ps1.360frames.p99_ticks")) == 6);
    const std::string replay = "PROBE 2MB=1\nPROBE frames=1200 vblank=1200 work=10 over=0 vsync=1200 missing=0\n"
        "PROBE pool=0/100 peak=0\nPROBE work_ticks p50=2 p95=5 p99=6\n";
    CHECK(report.ps1Probe(replay) && number(report.values.at("ps1.1200frames.p50_ticks")) == 2);
    const Value baseline = Object{{"workload", Object{}}, {"metrics", report.values}};
    auto same = compare(report.values, {}, &baseline, 0);
    CHECK(same && same->empty());
    for (auto bad : {"RAM1 2097152 1835009 262144", "RAM1 8388608 10 0", "RAM1 2097152 -1 0",
                     "RAM1 2097152 1024 0\nunrelated data", ""})
        CHECK(!Measurements{}.ps1Memory(bad));
    for (auto& bad : {std::string{}, sample + sample, replace(sample, "peak=77", "peak=101"),
                      replace(sample, "vblank=360", "vblank=361"), replace(sample, "2MB=1", "2MB=0"),
                      replace(replay, "missing=0", "missing=1")}) CHECK(!Measurements{}.ps1Probe(bad));
}
}

int main() {
    ps1Ecs();
    desktop();
    consoleSizes();
    limits();
    ps1();
}
