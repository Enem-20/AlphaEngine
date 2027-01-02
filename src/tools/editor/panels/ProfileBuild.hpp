#pragma once

#include <Alpha/Contracts/IO.hpp>
#include <Alpha/Contracts/Result.hpp>
#include <algorithm>
#include <charconv>
#include <map>
#include <span>
#include <vector>

namespace Editor {
// Ninja can recompact the log and keep only the latest record for each
// output. Report the latest observed cost per output across invocations.
struct ProfileBuild {
    enum class Kind { Object, Link, Archive, Other };
    struct Row {
        Kind kind;
        unsigned ms;
        std::string output;
    };
    std::vector<Row> slowest;
    std::uint64_t compileMs{}, linkMs{}, archiveMs{};
    unsigned objects{}, links{}, archives{}, skipped{};
    bool limited{};
    static constexpr std::size_t byteLimit = 8 * 1024 * 1024;
    static constexpr unsigned outputLimit = 16384, displayLimit = 128;

    static Kind classify(std::string_view output) {
        const auto base = output.substr(output.find_last_of("/\\") + 1);
        if (base.ends_with(".o") || base.ends_with(".obj")) return Kind::Object;
        if (base.ends_with(".a") || base.ends_with(".lib")) return Kind::Archive;
        if (base.ends_with(".dll") || base.ends_with(".exe") || base.ends_with(".elf") ||
            base.ends_with(".dylib") || base.ends_with(".so") || base.contains(".so.")) return Kind::Link;
        if (!base.empty() && !base.contains('.') &&
            (output.starts_with("bin/") || output.starts_with("bin\\") ||
             (output.find_first_of("/\\") == output.npos))) return Kind::Link;
        return Kind::Other;
    }
    static ProfileBuild parse(std::string_view bytes, bool truncated = false) {
        ProfileBuild report;
        report.limited = truncated;
        struct Record { Kind kind; unsigned ms; };
        std::map<std::string_view, Record> unique;
        auto read = [&](std::string_view line) {
            if (line.ends_with('\r')) line.remove_suffix(1);
            auto field = [&]() {
                const auto tab = line.find('\t');
                if (tab == line.npos) { line = {}; return std::string_view{}; }
                const auto value = line.substr(0, tab);
                line.remove_prefix(tab + 1);
                return value;
            };
            auto integer = [](std::string_view value, auto& n, int base = 10) {
                if (value.empty()) return false;
                auto result = std::from_chars(value.data(), value.data() + value.size(), n, base);
                return result.ec == std::errc{} && result.ptr == value.data() + value.size();
            };
            unsigned start{}, end{};
            std::int64_t stamp{};
            std::uint64_t hash{};
            if (!integer(field(), start) || !integer(field(), end) || end < start || !integer(field(), stamp)) return false;
            const auto output = field();
            if (output.empty() || output.size() > 2048 || output.contains('\0') || !integer(line, hash, 16)) return false;
            const auto kind = classify(output);
            if (kind != Kind::Other) unique.try_emplace(output, Record{kind, end - start});
            return true;
        };
        // Read backwards so repeated outputs and compacted logs agree.
        auto end = bytes.rfind('\n');
        if (end == bytes.npos || end + 1 != bytes.size()) ++report.skipped;
        while (end != bytes.npos && end) {
            const auto prior = bytes.rfind('\n', end - 1);
            if (prior == bytes.npos && truncated) break;
            if (!read(bytes.substr(prior + 1, end - (prior + 1)))) ++report.skipped;
            if (unique.size() == outputLimit) { report.limited = true; break; }
            end = prior;
        }
        using View = std::pair<std::string_view, Record>;
        std::vector<View> all(unique.begin(), unique.end());
        for (const auto& [name, record] : all) {
            if (record.kind == Kind::Object) { ++report.objects; report.compileMs += record.ms; }
            else if (record.kind == Kind::Link) { ++report.links; report.linkMs += record.ms; }
            else { ++report.archives; report.archiveMs += record.ms; }
        }
        const auto count = std::min<std::size_t>(displayLimit, all.size());
        std::partial_sort(all.begin(), all.begin() + count, all.end(), [](const View& a, const View& b) {
            return a.second.ms != b.second.ms ? a.second.ms > b.second.ms : a.first < b.first;
        });
        for (const auto& [output, record] : std::span(all).first(count))
            report.slowest.push_back({record.kind, record.ms, std::string(output)});
        return report;
    }
    static Alpha::Engine::Result<ProfileBuild> load(const std::filesystem::path& directory) {
        namespace fs = std::filesystem;
        using Alpha::Engine::fail;
        std::error_code ec;
        const auto path = directory / ".ninja_log";
        if (directory.empty() || !fs::is_regular_file(fs::symlink_status(path, ec)) || ec)
            return fail("No regular .ninja_log in the active build directory");
        Alpha::IO::InputFile input(path, Alpha::IO::binary | Alpha::IO::ate);
        if (!input) return fail("Cannot open .ninja_log");
        const auto size = input.tellg();
        char header[15];
        if (size < 15 || !input.seekg(0).read(header, sizeof(header)) ||
            std::string_view(header, 13) != "# ninja log v" || header[13] < '5' || header[13] > '7' ||
            (header[14] != '\n' && header[14] != '\r')) return fail("Expected Ninja log v5, v6 or v7");
        const auto length = std::min<std::int64_t>(size - 15, byteLimit);
        std::string bytes(std::size_t(length), '\0');
        if (!input.seekg(size - length).read(bytes.data(), bytes.size())) return fail("Build log changed. Scan again.");
        return parse(bytes, length != size - 15);
    }
};
}
