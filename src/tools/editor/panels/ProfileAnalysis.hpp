#pragma once

#include <Alpha/Engine/SaveFile.hpp>
#include <Alpha/Json/Utf8.hpp>
#include <Alpha/Json/Json.hpp>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <optional>
#include <vector>

namespace Editor {
// Compact summaries survive Clear and module reload. No borrowed pointers to
// the frame ring, the JSON document or a Play module escape the reader.
struct ProfileAnalysis {
    enum class Page { CPU, GPU, Memory, Bytes, Calls, Heap, Jobs, Network, Timing };
    enum class Stat { Median, P95, P99, Peak };
    struct Key {
        Page page{};
        std::string phase, name;
        auto operator<=>(const Key&) const = default;
    };
    struct Summary {
        std::array<double, 4> values{};
        std::size_t samples{};
        double operator[](Stat stat) const { return values[unsigned(stat)]; }
    };
    struct Capture {
        std::string scope, scene;
        std::size_t frames{};
        bool incomplete{};
        std::map<Key, Summary> metrics;
    };
    struct Row {
        Key key;
        Summary a, b;
        bool paired() const { return a.samples && b.samples; }
        double delta(Stat stat) const { return b[stat] - a[stat]; }
        bool increased(Stat stat, unsigned tolerance) const {
            return paired() && b[stat] > a[stat] * (1. + tolerance / 100.);
        }
    };

    static std::vector<Row> compare(const Capture& a, const Capture& b, Page page,
                                    Stat stat, bool increasesOnly, unsigned tolerance) {
        std::vector<Row> rows;
        auto add = [&](Row row) {
            if (!increasesOnly || row.increased(stat, tolerance)) rows.push_back(std::move(row));
        };
        for (const auto& [key, before] : a.metrics) {
            if (key.page != page) continue;
            auto match = b.metrics.find(key);
            add({key, before, match != b.metrics.end() ? match->second : Summary{}});
        }
        for (const auto& [key, after] : b.metrics)
            if (key.page == page && !a.metrics.contains(key)) add({key, {}, after});
        std::ranges::sort(rows, [&](const Row& lhs, const Row& rhs) {
            if (lhs.paired() != rhs.paired()) return lhs.paired();
            auto score = [stat](const Row& row) {
                return row.paired() ? row.delta(stat) : std::max(row.a[stat], row.b[stat]);
            };
            if (score(lhs) != score(rhs)) return score(lhs) > score(rhs);
            return lhs.key < rhs.key;
        });
        return rows;
    }
};

class ProfileReader {
    using Value = Alpha::Json::Value;
    using Object = Alpha::Json::Object;
    using Array = Alpha::Json::Array;
    using Key = ProfileAnalysis::Key;
    using Page = ProfileAnalysis::Page;
    using Capture = ProfileAnalysis::Capture;
    using Result = Alpha::Engine::Result<Capture>;
    struct Values {
        std::vector<double> samples;
        std::size_t lastFrame{};
    };
    std::map<Key, Values> values_;
    Capture result_;
    static constexpr std::size_t maxSamples = 65536, maxMetrics = 8192;
    static constexpr double kib = 1024., mib = kib * kib;

    static std::optional<double> number(const Value* field) {
        if (!field) return {};
        if (auto* n = field->getIf<std::int64_t>(); n && *n >= 0) return double(*n);
        if (auto* n = field->getIf<std::uint64_t>()) return double(*n);
        if (auto* n = field->getIf<double>(); n && *n >= 0 && *n < 1e20) return *n;
        return {};
    }
    static bool text(const Value& parent, std::string_view field, std::string& out, bool required = false) {
        const auto* value = parent.find(field);
        if (!value) return !required;
        const auto* label = value->getIf<std::string>();
        if (!label || label->size() > 256 || std::ranges::any_of(*label, [](unsigned char c) { return c < 32; }))
            return false;
        out = *label;
        return true;
    }
    // Equal zone names in different phases are independent. Multiple views
    // can issue the same zone in a frame; sum those calls before ranking it.
    bool add(Key key, const Value* value, double divisor = 1., std::size_t frame = 0) {
        auto sample = number(value);
        if (!sample) return false;
        auto& series = values_[std::move(key)];
        if (values_.size() > maxMetrics) return false;
        if (frame && series.lastFrame == frame) series.samples.back() += *sample / divisor;
        else series.samples.push_back(*sample / divisor);
        series.lastFrame = frame;
        return true;
    }
    bool optional(const Value& parent, std::string_view field, Key key, double divisor = 1., std::size_t frame = 0) {
        const auto* value = parent.find(field);
        return !value || add(std::move(key), value, divisor, frame);
    }
    bool series(const Value* field, const Key& key) {
        if (!field) return true;
        auto* items = field->getIf<Array>();
        if (!items || items->size() > maxSamples) return false;
        for (const auto& item : *items)
            if (!add(key, &item)) return false;
        return true;
    }
    bool omissions(const Value& data) {
        const auto* count = data.find("omitted");
        if (!count) return true;
        const auto n = number(count);
        if (!n) return false;
        result_.incomplete |= *n > 0;
        return true;
    }
    bool jobs(const Value* data, const char* phase) {
        if (!data) return true;
        if (!data->getIf<Object>()) return false;
        for (const char* name : {"workers", "participants", "grain", "submitted", "completed", "active", "queued"})
            if (!optional(*data, name, {Page::Jobs, phase, name})) return false;
        if (auto* field = data->find("adaptive")) {
            auto* on = field->getIf<bool>();
            if (!on) return false;
            const Value n(*on ? 1 : 0);
            if (!add({Page::Jobs, phase, "adaptive"}, &n)) return false;
        }
        return true;
    }
    bool timing(const Value* data) {
        if (!data) return true;
        if (!omissions(*data) ||
            !add({Page::Timing, "Caller", "Dispatch"}, data->find("dispatchMs")) ||
            !add({Page::Timing, "Caller", "Wait idle"}, data->find("idleWaitMs")) ||
            !add({Page::Jobs, "Caller", "Batches"}, data->find("batches")) ||
            !add({Page::Jobs, "Caller", "Waits"}, data->find("waits"))) return false;
        const auto* value = data->find("lanes");
        const auto* lanes = value ? value->getIf<Array>() : nullptr;
        if (!lanes || lanes->size() > 64) return false;
        std::array<bool,64> seen{};
        for (auto& lane : *lanes) {
            auto index = number(lane.find("index"));
            if (!index || *index >= seen.size() || *index != std::floor(*index) || seen[unsigned(*index)]) return false;
            seen[unsigned(*index)] = true;
            auto name = "Worker " + std::to_string(unsigned(*index));
            if (!add({Page::Timing, "Work", name}, lane.find("workMs")) ||
                !add({Page::Timing, "Queue", name}, lane.find("queueMs")) ||
                !add({Page::Jobs, "Blocks", name}, lane.find("blocks"))) return false;
        }
        return true;
    }
    bool network(const Value* data) {
        if (!data) return true;
        if (!series(data->find("rttMs"), {Page::Network, "Latency", "RTT ms"}) ||
            !add({Page::Network, "Send", "Total KiB"}, data->find("sentBytes"), kib) ||
            !add({Page::Network, "Receive", "Total KiB"}, data->find("receivedBytes"), kib)) return false;
        for (const char* key : {"drops","delayed","gaps","retries","corrections","replayed","sentKiBs","receivedKiBs"})
            if (!optional(*data, key, {Page::Network, "Snapshot", key})) return false;
        const auto* value = data->find("components");
        const auto* rows = value ? value->getIf<Array>() : nullptr;
        if (!rows || rows->size() > 128) return false;
        for (const auto& row : *rows) {
            std::string name;
            if (!text(row, "name", name, true) ||
                !add({Page::Network, "Out KiB", name}, row.find("sentBytes"), kib, 1) ||
                !add({Page::Network, "In KiB", name}, row.find("receivedBytes"), kib, 1)) return false;
        }
        return true;
    }
    bool cpu(const Value& frame) {
        if (!add({Page::CPU, {}, "Frame"}, frame.find("ms")) || !omissions(frame) ||
            !optional(frame, "allocationBytes", {Page::Bytes, {}, "Frame"}, kib) ||
            !optional(frame, "allocationCalls", {Page::Calls, {}, "Frame"}) ||
            !optional(frame, "largestBytes", {Page::Bytes, {}, "Largest request"}, kib) ||
            !jobs(frame.find("jobs"), "Frame") || !timing(frame.find("timing"))) return false;
        if (auto* sizes = frame.find("allocationSizes")) {
            static constexpr const char* ranges[]{"0-64 B", "65-256 B", "257 B-1 KiB", "1-4 KiB", "4-64 KiB", ">64 KiB"};
            const auto* bins = sizes->getIf<Array>();
            if (!bins || bins->size() != std::size(ranges)) return false;
            for (unsigned i = 0; i < bins->size(); ++i)
                if (!add({Page::Bytes, "Size", ranges[i]}, (*bins)[i].find("bytes"), kib) ||
                    !add({Page::Calls, "Size", ranges[i]}, (*bins)[i].find("calls"))) return false;
        }
        const auto* field = frame.find("zones");
        if (!field) return true;
        const auto* zones = field->getIf<Array>();
        if (!zones || zones->size() > 1024) return false;
        for (const auto& zone : *zones) {
            std::string phase, name;
            if (!text(zone, "phase", phase, true) || !text(zone, "name", name, true) ||
                !add({Page::CPU, phase, name}, zone.find("selfMs"), 1, result_.frames) ||
                !optional(zone, "selfBytes", {Page::Bytes, phase, name}, kib, result_.frames) ||
                !optional(zone, "selfCalls", {Page::Calls, phase, name}, 1, result_.frames)) return false;
        }
        return true;
    }
    bool gpu(const Value* data) {
        if (!data) return true;
        if (!data->getIf<Object>() || !series(data->find("ms"), {Page::GPU, {}, "Frame"})) return false;
        const auto* passes = data->find("passesMs");
        if (!passes) return true;
        const auto* map = passes->getIf<Object>();
        if (!map || map->size() > 64) return false;
        for (const auto& [name, values] : *map)
            if (name.size() > 128 || !series(&values, {Page::GPU, "Pass", name})) return false;
        return true;
    }
    bool memory(const Value* data) {
        if (!data) return true;
        std::string source;
        if (!data->getIf<Object>() || !text(*data, "graphicsSource", source) ||
            !series(data->find("processRssMiB"), {Page::Memory, "RAM", "Process RSS"}) ||
            !series(data->find("graphicsMiB"), {Page::Memory, "VRAM", source.empty() ? "Unknown" : source}) ||
            !optional(*data, "peakRssBytes", {Page::Memory, "RAM", "Process peak"}, mib)) return false;
        // These are different views of the same resources, never sum them.
        for (std::string_view name : {"tracked", "driverUsage", "driverBudget", "textures", "cachedTextures",
                                      "meshes", "targets", "poolReserved", "poolFree", "poolFragmented",
                                      "streamedTextures", "streamedUploads"})
            if (!optional(*data, std::string(name) + "Bytes", {Page::Memory, "Snapshot", std::string(name)}, mib))
                return false;
        return true;
    }
    bool heap(const Value* data) {
        if (!data) return true;
        if (!omissions(*data) || !add({Page::Heap, {}, "Held"}, data->find("heldBytes"), kib)) return false;
        const auto* field = data->find("owners");
        const auto* owners = field ? field->getIf<Array>() : nullptr;
        if (!owners || owners->size() > 2048) return false;
        for (const auto& owner : *owners) {
            std::string phase, name;
            if (!text(owner, "phase", phase, true) || !text(owner, "name", name, true) ||
                !add({Page::Heap, phase, name}, owner.find("heldBytes"), kib, 1)) return false;
        }
        return true;
    }
    Result read(const Value& doc) {
        using Alpha::Engine::fail;
        const auto* field = doc.find("frames");
        const auto* frames = field ? field->getIf<Array>() : nullptr;
        if (number(doc.find("schema")) != 1 || !frames || frames->empty() || frames->size() > maxSamples ||
            !text(doc, "scope", result_.scope, true) || !text(doc, "scene", result_.scene))
            return fail("Expected an Alpha profile (schema 1) with frames");
        for (const auto& frame : *frames) {
            ++result_.frames;
            if (!cpu(frame)) return fail("Invalid CPU profile at sample " + std::to_string(result_.frames));
        }
        if (!gpu(doc.find("gpu")) || !memory(doc.find("memory")) || !heap(doc.find("heap")) ||
            !jobs(doc.find("jobs"), "Snapshot") || !network(doc.find("network")))
            return fail("Invalid GPU, memory, heap, network or job samples");
        for (auto& [key, series] : values_) {
            auto& samples = series.samples;
            std::ranges::sort(samples);
            const auto n = samples.size();
            auto rank = [&](unsigned p) { return samples[(n * p - 1) / 100]; };
            result_.metrics.emplace(key, ProfileAnalysis::Summary{{rank(50), rank(95), rank(99), samples.back()}, n});
        }
        return std::move(result_);
    }
public:
    static constexpr std::uintmax_t maxBytes = 16 * 1024 * 1024;
    static Result capture(const Value& doc) { return ProfileReader{}.read(doc); }
    static Alpha::Engine::Result<std::string> readFile(const std::filesystem::path& path) {
        using namespace Alpha::Engine;
        std::error_code ec;
        if (!std::filesystem::is_regular_file(std::filesystem::symlink_status(path, ec)) || ec ||
            std::filesystem::file_size(path, ec) > maxBytes || ec)
            return fail("Select a regular profile file up to 16 MiB");
        return readDocumentFile(path);
    }
    static Result parse(std::string_view raw) {
        if (raw.size() > maxBytes) return Alpha::Engine::fail("Profile exceeds 16 MiB");
        auto doc = Alpha::Json::Codec{}.parse(raw);
        if (!doc) return Alpha::Engine::fail(doc.error());
        return capture(*doc);
    }
    static Result load(const std::filesystem::path& path) {
        auto raw = readFile(path);
        if (!raw) return Alpha::Engine::fail(raw.error());
        return parse(*raw);
    }
};

// Only an explicit click reads clipboard content. JSON and path modes are
// distinct so a pasted document cannot direct a file read or pick its target.
struct ProfileImport {
    ProfileAnalysis::Capture preview;
    std::string bytes;
    static Alpha::Engine::Result<ProfileImport> inspect(std::string source, bool file) {
        using Alpha::Engine::fail;
        if (file) {
            auto text = std::string_view(source);
            while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) text.remove_suffix(1);
            if (text.size() >= 2 && text.front() == '"' && text.back() == '"') text = text.substr(1, text.size() - 2);
            if (text.empty() || text.size() > 4096 || text.starts_with("//") || text.starts_with("\\\\"))
                return fail("Expected an absolute local .json path");
            for (std::size_t i = 0; i < text.size();) {
                const auto c = static_cast<unsigned char>(text[i]);
                if (c < 32) return fail("Invalid profile path");
                if (c < 128) ++i;
                else if (!Alpha::Json::consumeUtf8(text, i)) return fail("Profile path must be UTF-8");
            }
            const std::filesystem::path path(std::u8string(text.begin(), text.end()));
            if (!path.is_absolute() || path.extension() != ".json") return fail("Expected an absolute local .json path");
            auto data = ProfileReader::readFile(path);
            if (!data) return fail(data.error());
            source = std::move(*data);
        }
        auto preview = ProfileReader::parse(source);
        if (!preview) return fail(preview.error());
        return ProfileImport{std::move(*preview), std::move(source)};
    }
    Alpha::Engine::Result<std::string> save(const std::filesystem::path& build) const {
        namespace fs = std::filesystem;
        using namespace std::chrono;
        const auto dir = build / "profiles";
        std::error_code ec;
        if (!build.empty()) fs::create_directories(dir, ec);
        if (build.empty() || ec || !fs::is_directory(fs::symlink_status(dir, ec)) || ec)
            return Alpha::Engine::fail("Cannot create profiles directory");
        const auto stamp = duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
        const auto name = "import-" + std::to_string(stamp) + ".json";
        if (auto status = Alpha::Engine::createDocumentFile(dir / name, bytes); !status)
            return Alpha::Engine::fail(status.error());
        return name;
    }
};
}
