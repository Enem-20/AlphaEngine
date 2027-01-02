#pragma once

#include "ProfileBuild.hpp"
#include "Surface.hpp"
#include <future>
#include <cstdio>

namespace Editor {
class ProfileBuildPanel {
    std::future<Alpha::Engine::Result<ProfileBuild>> scan_;
    std::filesystem::path directory_;
    ProfileBuild report_;
    std::string error_;
    int offset_{};
    bool visible_{};
public:
    // Return false to leave the original platform memory reports visible.
    bool draw(Surface& ui, Box box, const std::filesystem::path& directory) {
        if (box.h < 22 || box.w < 156) return false;
        if (scan_.valid() && scan_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            auto result = scan_.get();
            if (result) report_ = std::move(*result);
            else error_ = result.error();
        }
        if (ui.button({box.x, box.y, 65, 21}, "Memory", !visible_)) visible_ = false;
        if (ui.button({box.x + 68, box.y, 88, 21}, scan_.valid() ? "Scanning" : "Scan Ninja", visible_,
                      !scan_.valid() && !directory.empty())) {
            visible_ = true;
            error_.clear();
            offset_ = 0;
            directory_ = directory;
            scan_ = std::async(std::launch::async, ProfileBuild::load, directory);
        }
        if (!visible_) return false;
        const int bottom = box.y + box.h;
        int y = box.y + 24;
        auto line = [&](std::string_view text, unsigned tone = Palette::secondary) {
            if (y + 19 <= bottom) ui.text({box.x + 2, y, box.w - 4, 19}, text, tone);
            y += 20;
        };
        if (scan_.valid()) { line("Reading .ninja_log ..."); return true; }
        if (directory_ != directory) { line("Build directory changed. Scan again."); return true; }
        if (!error_.empty()) { line(error_, Palette::warning); return true; }
        if (report_.slowest.empty()) { line("No compile or link records"); return true; }
        char label[160];
        std::snprintf(label, sizeof(label), "%u objects %.2f s   %u links %.2f s   %u archives %.2f s",
            report_.objects, report_.compileMs / 1000., report_.links, report_.linkMs / 1000.,
            report_.archives, report_.archiveMs / 1000.);
        line(label, Palette::heading);
        if (report_.limited || report_.skipped) {
            std::snprintf(label, sizeof(label), "%s%u incomplete or invalid rows",
                          report_.limited ? "Recent entries only. " : "", report_.skipped);
            line(label, Palette::warning);
        }
        const int rows = std::max(0, (bottom - y) / 20);
        const auto count = int(report_.slowest.size());
        offset_ = std::clamp(offset_ + ui.scroll(box), 0, std::max(0, count - rows));
        for (int i = offset_; i < std::min(count, offset_ + rows); ++i, y += 20) {
            const auto& item = report_.slowest[i];
            const auto kind = item.kind == ProfileBuild::Kind::Object ? "Obj" :
                item.kind == ProfileBuild::Kind::Link ? "Link" : "Lib";
            const Box row{box.x, y, box.w, 19};
            if ((i - offset_) % 2 == 0) ui.fill(row, Palette::surface);
            std::snprintf(label, sizeof(label), "%.3f s", item.ms / 1000.);
            ui.text({box.x + 3, y, 85, 19}, label, Palette::heading);
            ui.text({box.x + 90, y, 44, 19}, kind, Palette::secondary);
            std::string_view name = item.output;
            if (!ui.hover(row)) name.remove_prefix(name.find_last_of("/\\") + 1);
            ui.text({box.x + 134, y, box.w - 136, 19}, name);
        }
        return true;
    }
};
}
