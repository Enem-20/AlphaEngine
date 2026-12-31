#pragma once

#include <filesystem>
#include <Alpha/Contracts/IO.hpp>
#include <optional>
#include <string>
#include <vector>

namespace Editor {
struct BuildMemory {
    unsigned long long total{}, used{}, reserve{};
    auto free() const { return total - used; }
    static std::string kibValue(unsigned long long bytes) {
        const auto tenths = bytes / 1024 * 10 + (bytes % 1024 * 10 + 512) / 1024;
        return std::to_string(tenths / 10) + "." + std::to_string(tenths % 10);
    }
    static std::string kib(unsigned long long bytes) { return kibValue(bytes) + " KiB"; }
    std::string summary() const {
        return "RAM after linking   " + kib(used) + " / " + kib(total) + "   Free " + kib(free());
    }
    std::string budget() const {
        return "Runtime reserve " + kib(reserve) +
               (free() >= reserve ? "   Margin " + kib(free() - reserve) : "   Short by " + kib(reserve - free()));
    }
    static std::optional<BuildMemory> read(const std::filesystem::path& file) {
        Alpha::IO::InputFile in(file);
        std::string version, extra;
        BuildMemory ram;
        if (!(in >> version >> ram.total >> ram.used >> ram.reserve) || version != "RAM1" || !ram.total ||
            ram.total > (1ull << 53) || ram.used > ram.total || ram.reserve > ram.total || in >> extra)
            return {};
        return ram;
    }
};

struct BuildResult {
    std::string label, directory, error;
    std::optional<BuildMemory> memory;
};
using BuildReport = std::vector<BuildResult>;
}
