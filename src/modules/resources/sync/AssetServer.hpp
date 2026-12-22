#pragma once
#include <atomic>
#include <filesystem>
#include <optional>
#include <set>
#include <string>

namespace Alpha::Sync {
struct Server {
    std::filesystem::path root;
    std::set<std::string> files;
    std::string key;
    unsigned port{};
    std::atomic<unsigned> bound{};
    std::atomic<bool> stop{};
    bool valid() const;
    std::optional<std::string> snapshot() const;
    int serve();
#ifdef ALPHA_SYNC_TEST
    std::atomic<unsigned> faults{};
#endif
};
}
