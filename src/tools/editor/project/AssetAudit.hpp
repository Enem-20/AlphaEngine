#pragma once

#include <Alpha/Contracts/Result.hpp>
#include <cstdint>
#include <filesystem>
#include <stop_token>
#include <string>
#include <vector>

namespace Editor {
// Immutable after publication. Keys only refer to files in this snapshot.
// The graph also includes referring C++/CMake files, which do not count
// towards source asset bytes.
struct AssetAudit {
    using Key = std::size_t;
    using Bytes = std::uintmax_t;
    static constexpr Key none = Key(-1);
    struct File {
        std::string path;
        Bytes bytes{};
        bool asset{};
        std::vector<Key> uses, users;
        Key sameAs{none};
    };
    struct Finding {
        std::string detail;
        Key file{none};
    };
    struct Payload {
        std::string archive, path;
        unsigned bytes{};
        Key source{none};
    };
    struct Emulator {
        std::string path;
        Bytes frames{}, budget{}, p50{}, p95{}, p99{}, peak{}, late{}, held{}, ram{}, width{}, height{};
        bool moving{};
    };
    struct Budget {
        std::string name;
        Bytes used{}, limit{};
        bool memory{};
        Key file{none};
        // One 16-word row per CRAM bank in a Mega Drive video report.
        std::vector<unsigned> palette;
        const char* unit() const { return memory ? "bytes" : palette.empty() ? "objects" : "banks"; }
        bool exceeded() const { return used > limit; }
    };

    std::vector<File> files;
    std::vector<Key> sizes, duplicates, unlinked;
    std::vector<Finding> issues;
    std::vector<Budget> budgets;
    std::vector<Payload> packed;
    std::vector<std::filesystem::path> patterns;
    std::vector<Emulator> emulator;
    Bytes payloadBytes{};
    Bytes total{}, redundant{};
    std::size_t scenes{}, links{};

    static Alpha::Engine::Result<AssetAudit> inspect(const std::filesystem::path& project, std::stop_token stop = {});
    Bytes footprint(Key file) const;
    Alpha::Engine::Status save(const std::filesystem::path& file) const;
};
}
