#include "AssetAuditPanel.hpp"
#include "RetroPanel.hpp"
#include "BuildReport.hpp"
#include <chrono>

namespace Editor {
namespace {
std::string amount(AssetAudit::Bytes size) {
    return size < 1024 ? std::to_string(size) + " B" : BuildMemory::kib(size);
}
void bar(Surface& ui, Box box, AssetAudit::Bytes used, AssetAudit::Bytes capacity, unsigned color) {
    if (!capacity) return;
    ui.fill(box, Palette::field);
    if (used) {
        box.w = std::clamp(int(double(box.w) * std::min(used, capacity) / capacity), 1, box.w);
        ui.fill(box, color);
    }
}
void swatches(Surface& ui, Box box, const std::vector<unsigned>& palette) {
    const int cell = std::clamp(box.w / 64, 4, 14);
    for (int i = 0; i < int(palette.size()); ++i) {
        auto channel = [&](unsigned shift) { return ((palette[i] >> shift) & 7) * 255 / 7; };
        const auto rgb = channel(1) << 16 | channel(5) << 8 | channel(9);
        ui.fill({box.x + i * cell, box.y, cell - (i % 16 == 15 ? 3 : 0), box.h}, rgb);
    }
}
}

AssetAuditPanel::AssetAuditPanel(const std::filesystem::path& root) : root_(root) { scan(); }
AssetAuditPanel::~AssetAuditPanel() = default;
bool AssetAuditPanel::dirty() const { return retro_ && retro_->dirty(); }

void AssetAuditPanel::scan() {
    retro_.reset();
    ready_.store(false, std::memory_order_relaxed);
    notice_.clear();
    error_.clear();
    history_.clear();
    current_ = {};
    data_ = {};
    worker_ = std::jthread([this](std::stop_token stop) {
        auto report = AssetAudit::inspect(root_, stop);
        if (report) data_ = std::move(*report);
        else error_ = report.error();
        ready_.store(true, std::memory_order_release);
    });
}

void AssetAuditPanel::select(Location location) {
    current_ = location;
    if (current_.file != AssetAudit::none) footprint_ = data_.footprint(current_.file);
    notice_.clear();
}

void AssetAuditPanel::exportReport() {
    namespace fs = std::filesystem;
    const auto dir = root_ / "build";
    std::error_code ec;
    fs::create_directory(dir, ec);
    if (ec || !fs::is_directory(fs::symlink_status(dir, ec))) {
        notice_ = "Cannot write to the project build directory";
        return;
    }
    const auto stamp = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    const auto name = "asset-audit-" + std::to_string(stamp) + ".json";
    auto status = data_.save(dir / name);
    notice_ = status ? "Saved build/" + name : status.error();
}

void AssetAuditPanel::list(Surface& ui, Box box) {
    using enum View;
    const auto view = current_.view;
    const auto* selected = current_.file == AssetAudit::none ? nullptr : &data_.files[current_.file];
    const auto& keys = view == Unlinked ? data_.unlinked : view == Duplicates ? data_.duplicates : data_.sizes;
    std::size_t count = keys.size();
    std::string label;
    if (view == References && selected) {
        count = selected->uses.size() + selected->users.size();
        label = selected->path;
    } else if (view == Issues) {
        count = data_.issues.size();
        label = "Scene validation, missing references and limits";
    } else if (view == Budgets) {
        count = data_.budgets.size();
        label = "Authored scene estimates and last linked outputs on disk";
    } else if (view == Emulator) {
        count = data_.emulator.size();
        label = "Host time per retro_run   /   save *.retroprofile under build/<profile>/";
    } else if (view == Packed) {
        count = data_.packed.size();
        label = "Combined PAK payloads   /   " + amount(data_.payloadBytes) + "   /   excluding index and padding";
    } else if (view == Duplicates) label = "Identical content   /   " + amount(data_.redundant) + " repeated";
    else if (view == Unlinked) label = "No known users   /   dynamic loads may still use these files";
    else label = "Project source files   /   click a file to inspect references";
    ui.text({box.x + 4, box.y, box.w - 100, 24}, label, Palette::heading);
    const int rowHeight = view == Emulator ? 76 : view == Duplicates || view == Issues || view == Budgets ? 48 : 30;
    if (view == References && selected) {
        ui.text({box.x + 4, box.y + 25, box.w - 8, 23},
                "Source " + amount(selected->bytes) + "   /   With assets " + amount(footprint_) +
                "   /   Uses " + std::to_string(selected->uses.size()) +
                "   /   Used by " + std::to_string(selected->users.size()), Palette::secondary);
        box.y += 25;
        box.h -= 25;
    }
    const int capacity = std::max(1, (box.h - 28) / rowHeight);
    auto& offset = current_.offset;
    offset = std::clamp(offset + ui.scroll(box), 0, std::max(0, int(count) - capacity));
    const int last = std::min<int>(count, offset + capacity);
    if (!count) {
        ui.text({box.x, box.y + 36, box.w, 30}, "No entries", Palette::muted, true);
        return;
    }
    ui.text({box.x + box.w - 94, box.y, 94, 24},
            std::to_string(last) + " / " + std::to_string(count), Palette::secondary, true);
    auto open = [&](Key file) {
        if (history_.size() == 64) history_.erase(history_.begin());
        history_.push_back(current_);
        select({References, file});
    };
    for (int i = offset; i < last; ++i) {
        const Box row{box.x, box.y + 28 + (i - offset) * rowHeight, box.w, rowHeight - 2};
        const int x = row.x + 8, y = row.y, width = row.w - 16;
        ui.fill(row, ui.hover(row) ? Palette::hover : i % 2 ? Palette::surface : Palette::panel);
        Key target = AssetAudit::none;
        if (view == Issues) {
            auto& issue = data_.issues[i];
            target = issue.file;
            ui.text({x, y, width, 23}, issue.detail, Palette::warning);
            if (target != AssetAudit::none)
                ui.text({x, y + 22, width, 22}, data_.files[target].path, Palette::secondary);
        } else if (view == Budgets) {
            const auto& budget = data_.budgets[i];
            target = budget.file;
            const auto color = budget.exceeded() ? Palette::error : Palette::success;
            const auto measure = [](bool bytes, auto n) { return bytes ? amount(n) : std::to_string(n); };
            const auto text = measure(budget.memory, budget.used) + " / " + measure(budget.memory, budget.limit);
            ui.text({x, y, width, 23}, budget.name, Palette::text);
            if (budget.palette.empty())
                bar(ui, {x, y + 29, width - 278, 8}, budget.used, budget.limit, color);
            else
                swatches(ui, {x, y + 25, width - 278, 15}, budget.palette);
            ui.text({x + width - 266, y + 21, 266, 22}, text, color);
        } else if (view == Emulator) {
            auto& p = data_.emulator[i];
            auto us = [](auto n) { return std::to_string(n / 1000) + " us"; };
            ui.text({x,y,width,22},p.path + (p.moving ? "   /   Walk" : "   /   Idle") + "   /   " +
                std::to_string(p.frames) + " frames   /   " + std::to_string(p.width) + " x " + std::to_string(p.height));
            ui.text({x,y+23,width,22},"p50 " + us(p.p50) + "   p95 " + us(p.p95) + "   p99 " + us(p.p99) +
                "   Peak " + us(p.peak) + "   Budget " + us(p.budget),Palette::heading);
            ui.text({x,y+46,width,22},"Late " + std::to_string(p.late) + "   /   No video " + std::to_string(p.held) +
                "   /   Core RAM capacity " + amount(p.ram),p.late || p.held ? Palette::warning : Palette::secondary);
        } else if (view == Packed) {
            const auto& item = data_.packed[i];
            target = item.source;
            ui.text({x, y, width - 252, 27}, item.archive + "   /   " + item.path);
            bar(ui, {x + width - 245, y + 10, 114, 8}, item.bytes, data_.packed.front().bytes, Palette::focus);
            ui.text({x + width - 120, y, 120, 27}, amount(item.bytes), Palette::secondary);
        } else if (view == Duplicates) {
            const auto& file = data_.files[keys[i]];
            const Box original{x + width - 104, y + 22, 104, 21};
            ui.text({x, y, width - 116, 22}, file.path, Palette::text);
            ui.text({original.x, y, 104, 22}, amount(file.bytes), Palette::heading);
            ui.text({x, y + 22, width - 112, 22}, "= " + data_.files[file.sameAs].path, Palette::secondary);
            if (ui.button(original, "Other file")) return open(file.sameAs);
            target = keys[i];
        } else {
            if (view == References && selected) {
                const auto n = selected->uses.size();
                const bool uses = std::size_t(i) < n;
                target = uses ? selected->uses[i] : selected->users[i - n];
                ui.text({x, y, 80, 27}, uses ? "Uses >" : "< Used by", uses ? Palette::axisZ : Palette::heading);
                ui.text({x + 84, y, width - 204, 27}, data_.files[target].path);
            } else {
                target = keys[i];
                ui.text({x, y, width - 252, 27}, data_.files[target].path);
                bar(ui, {x + width - 245, y + 10, 114, 8}, data_.files[target].bytes,
                    data_.files[keys.front()].bytes, Palette::focus);
            }
            ui.text({x + width - 120, y, 120, 27}, amount(data_.files[target].bytes), Palette::secondary);
        }
        if (target != AssetAudit::none && ui.click(row)) return open(target);
    }
}

void AssetAuditPanel::draw(Surface& ui, Box box) {
    if (!ready_.load(std::memory_order_acquire)) {
        ui.text(box, "Inspecting saved project files...", Palette::secondary, true);
        return;
    }
    const int x = box.x, y = box.y, w = box.w;
    if (ui.button({x + w - 90, y, 90, 26}, "Rescan", false, !retro_ || !retro_->dirty())) return scan();
    if (!error_.empty()) {
        ui.text({x, y, w - 98, 26}, error_, Palette::error);
        return;
    }
    if (ui.button({x + w - 175, y, 80, 26}, "JSON")) exportReport();
    if (ui.button({x, y, 66, 26}, "Back", false, !history_.empty())) {
        select(history_.back());
        history_.pop_back();
    }
    ui.text({x + 74, y, w - 252, 26}, std::to_string(data_.sizes.size()) + " assets   " + amount(data_.total) +
            "   /   " + std::to_string(data_.links) + " links   /   " + std::to_string(data_.scenes) + " valid scenes",
            Palette::heading);
    const std::string tabs[]{"Size map", "References", "Issues " + std::to_string(data_.issues.size()),
        "Copies " + std::to_string(data_.duplicates.size()), "No users " + std::to_string(data_.unlinked.size()), "Budgets", "Packed",
        "PS1 VRAM", dirty()?"MD Tiles *":"MD Tiles", "Emulator"};
    int columns = w < 940 ? 5 : 10;
    const int step = w / columns;
    for (int i = 0; i < int(std::size(tabs)); ++i) {
        const View mode = View(i);
        if (ui.button({x + (i%columns)*step, y + 34 + (i/columns)*30, step - 4, 26}, tabs[i], current_.view == mode)) {
            history_.clear();
            select({mode});
        }
    }
    int gap = columns == 5 ? 30 : 0;
    Box body{x,y+66+gap,w,box.h-94-gap};
    if (current_.view == View::VRAM || current_.view == View::Tiles) {
        if (!retro_) retro_ = std::make_unique<RetroPanel>(root_,data_);
        if (current_.view == View::Tiles) retro_->megaDrive(ui,body,notice_);
        else retro_->playStation(ui,body,notice_);
    } else list(ui, body);
    if (!notice_.empty()) ui.text({x + 4, y + box.h - 26, w - 8, 24}, notice_, Palette::heading);
}
}
