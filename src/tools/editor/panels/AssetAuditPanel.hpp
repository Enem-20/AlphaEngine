#pragma once

#include "AssetAudit.hpp"
#include "Surface.hpp"
#include <atomic>
#include <memory>
#include <thread>

namespace Editor {
class RetroPanel;
class AssetAuditPanel {
    using Key = AssetAudit::Key;
    enum class View { Sizes, References, Issues, Duplicates, Unlinked, Budgets, Packed, VRAM, Tiles, Emulator };
    struct Location {
        View view{};
        Key file{AssetAudit::none};
        int offset{};
    };
    std::filesystem::path root_;
    Location current_;
    std::vector<Location> history_;
    AssetAudit::Bytes footprint_{};
    std::string notice_;
    AssetAudit data_;
    std::unique_ptr<RetroPanel> retro_;
    std::string error_;
    std::atomic<bool> ready_{};
    // Declared last so cancellation and joining precede destruction of results.
    std::jthread worker_;

    void scan();
    void select(Location location);
    void exportReport();
    void list(Surface& ui, Box box);
public:
    explicit AssetAuditPanel(const std::filesystem::path& root);
    ~AssetAuditPanel();
    bool dirty() const;
    void draw(Surface& ui, Box box);
};
}
