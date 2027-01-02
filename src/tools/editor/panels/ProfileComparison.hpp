#pragma once

#include "ProfileAnalysis.hpp"
#include "ProfileBudget.hpp"
#include "ProfileExport.hpp"
#include "Surface.hpp"
#include <Alpha/Contracts/Window.hpp>
#include <cstdio>

namespace Editor {
class ProfileComparison {
    using Page = ProfileAnalysis::Page;
    using Stat = ProfileAnalysis::Stat;
    using Capture = ProfileAnalysis::Capture;
    using Path = std::filesystem::path;
    struct Slot {
        Capture snapshot;
        std::string title;
    };
    struct File {
        Path path;
        std::string name;
        std::filesystem::file_time_type modified;
    };
    std::array<Slot, 2> slots_;
    std::vector<ProfileAnalysis::Row> rows_;
    std::vector<File> files_;
    std::optional<unsigned> browsing_;
    bool importing_{};
    std::optional<ProfileImport> pending_;
    std::string preview_;
    std::string error_;
    std::string checked_;
    int offset_{};
    Page page_{};
    Stat stat_{Stat::P95};
    unsigned tolerance_{5};
    bool increases_{};

    static constexpr const char* pages[]{"CPU ms", "GPU ms", "RAM MiB", "New KiB", "Calls", "Held KiB", "Jobs", "Network", "Jobs ms"};
    static constexpr const char* stats[]{"p50", "p95", "p99", "Peak"};
    void refresh() {
        checked_.clear();
        offset_ = 0;
        rows_ = ProfileAnalysis::compare(slots_[0].snapshot, slots_[1].snapshot, page_, stat_, increases_, tolerance_);
    }
    void set(unsigned index, std::string name, Alpha::Engine::Result<Capture> sample) {
        if (!sample) {
            error_ = sample.error();
            return;
        }
        auto title = std::to_string(sample->frames) + "f  " + sample->scope + "  ";
        if (!sample->scene.empty()) title += sample->scene + "  ";
        slots_[index] = {std::move(*sample), title + name};
        browsing_.reset();
        files_.clear();
        error_.clear();
        refresh();
    }
    void browse(unsigned index, const Path& build) {
        files_.clear();
        offset_ = 0;
        error_.clear();
        browsing_ = index;
        std::error_code ec;
        const auto dir = build / "profiles";
        if (build.empty() || !std::filesystem::is_directory(std::filesystem::symlink_status(dir, ec)) || ec) {
            error_ = "No build/profiles directory. Use Timeline > JSON.";
            return;
        }
        for (std::filesystem::directory_iterator i(dir, ec), end; !ec && i != end; i.increment(ec)) {
            const auto& path = i->path();
            std::error_code skip;
            if (path.extension() != ".json" || !std::filesystem::is_regular_file(i->symlink_status(skip)) || skip)
                continue;
            const auto time = i->last_write_time(skip);
            if (skip) continue;
            const auto file = path.filename().u8string();
            files_.push_back({path, {file.begin(), file.end()}, time});
        }
        if (ec) error_ = ec.message();
        else if (files_.empty()) error_ = "No profiles. Use Timeline > JSON.";
        std::ranges::sort(files_, [](const File& a, const File& b) {
            return a.modified == b.modified ? a.name > b.name : a.modified > b.modified;
        });
    }
    void files(Surface& ui, Box box) {
        if (box.h < 21) return;
        if (ui.button({box.x, box.y, 62, 21}, "Back")) {
            browsing_.reset();
            files_.clear();
            error_.clear();
            offset_ = 0;
            return;
        }
        ui.text({box.x + 66, box.y, box.w - 66, 21}, !error_.empty() ? std::string_view(error_) :
                *browsing_ ? "Open B from profiles" : "Open A from profiles",
                error_.empty() ? Palette::secondary : Palette::warning);
        int y = box.y + 23;
        const int count = std::max(0, (box.h - 23) / 21);
        offset_ = std::clamp(offset_ + ui.scroll(box), 0, std::max(0, int(files_.size()) - count));
        for (int i = offset_; i < std::min(int(files_.size()), offset_ + count); ++i, y += 21) {
            const auto& item = files_[i];
            const Box row{box.x, y, box.w, 21};
            if (ui.hover(row)) ui.fill(row, Palette::hover);
            else if ((i - offset_) % 2 == 0) ui.fill(row, Palette::surface);
            ui.text({box.x + 4, y, box.w - 6, 21}, item.name);
            if (ui.click(row)) {
                set(*browsing_, item.name, ProfileReader::load(item.path));
                return;
            }
        }
    }
    void importProfile(Surface& ui, Box box, const Path& build, Alpha::Engine::Window* window) {
        int x = box.x, y = box.y;
        const int bottom = y + box.h;
        auto button = [&](int width, const char* title, bool enabled = true) {
            if (x + width > box.x + box.w) { x = box.x; y += 23; }
            const Box area{x, y, width - 2, 21};
            x += width;
            return y + 21 <= bottom && ui.button(area, title, false, enabled);
        };
        auto close = [&] {
            importing_ = false;
            pending_.reset();
            preview_.clear();
            error_.clear();
        };
        if (button(56, "Back")) { close(); return; }
        for (bool file : {false, true}) {
            if (!button(95, file ? "Paste path" : "Paste JSON", window != nullptr)) continue;
            pending_.reset();
            auto text = window->clipboardText();
            if (!text) { error_ = text.error(); return; }
            auto capture = ProfileImport::inspect(std::move(*text), file);
            if (!capture) { error_ = capture.error(); return; }
            error_.clear();
            pending_ = std::move(*capture);
            auto& p = pending_->preview;
            preview_ = p.scope + "  " + p.scene + "   " + std::to_string(p.frames) + " frames";
            return;
        }
        for (unsigned i = 0; i < 2; ++i) {
            if (!button(65, i ? "Save B" : "Save A", pending_.has_value())) continue;
            auto name = pending_->save(build);
            if (!name) { error_ = name.error(); return; }
            set(i, std::move(*name), std::move(pending_->preview));
            close();
            return;
        }
        y += 24;
        if (y + 20 <= bottom)
            ui.text({box.x, y, box.w, 20}, !error_.empty() ? std::string_view(error_) :
                !window ? "Clipboard unavailable" : pending_ ? std::string_view(preview_) :
                "Copy a profile or an absolute .json path", error_.empty() ? Palette::heading : Palette::warning);
        if (y + 41 <= bottom)
            ui.text({box.x, y + 21, box.w, 20}, "Save creates a copy in profiles and selects it for comparison.", Palette::muted);
    }
    void table(Surface& ui, Box box) {
        if (box.h < 20) return;
        const auto& a = slots_[0].snapshot;
        const auto& b = slots_[1].snapshot;
        const bool different = a.frames && b.frames &&
            (a.scope != b.scope || (!a.scene.empty() && !b.scene.empty() && a.scene != b.scene));
        const bool incomplete = a.incomplete || b.incomplete;
        if (!checked_.empty()) {
            ui.text({box.x, box.y, box.w, 19}, checked_, Palette::success);
            box.y += 20;
            box.h -= 20;
        } else if (!error_.empty() || different || incomplete) {
            ui.text({box.x, box.y, box.w, 19}, !error_.empty() ? std::string_view(error_) :
                incomplete ? "Partial profile: samples omitted" : "Different scenes or processes", Palette::warning);
            box.y += 20;
            box.h -= 20;
        }
        if (box.h < 20) return;
        if (rows_.empty()) {
            ui.text({box.x, box.y, box.w, 19}, !a.frames && !b.frames ? "Take a capture or open a saved profile" :
                increases_ ? "No paired increases above threshold" : "No measurements in this category", Palette::muted);
            return;
        }
        const bool wide = box.w >= 490, coverage = box.w >= 615;
        const int cell = wide ? 83 : 62;
        const int right = box.x + box.w;
        const int cols = right - cell * (wide ? 4 : 3);
        const int label = cols - box.x - (coverage ? 100 : 0);
        const int count = (box.h - 20) / 20;
        offset_ = std::clamp(offset_ + ui.scroll(box), 0, std::max(0, int(rows_.size()) - count));
        int y = box.y;
        ui.fill({box.x, y, box.w, 19}, Palette::section);
        ui.text({box.x + 3, y, label - 4, 19}, int(rows_.size()) > count ? "Metric (scroll)" : "Metric", Palette::secondary);
        if (coverage) ui.text({cols - 99, y, 99, 19}, "Samples A/B", Palette::secondary);
        for (int i = 0; i < (wide ? 4 : 3); ++i) {
            static constexpr const char* headers[]{"A", "B", "B - A", "Change"};
            ui.text({cols + i * cell, y, cell, 19}, headers[i], Palette::secondary);
        }
        char value[80];
        for (int i = offset_; i < std::min(int(rows_.size()), offset_ + count); ++i) {
            y += 20;
            const auto& row = rows_[i];
            const auto& key = row.key;
            if ((i - offset_) % 2 == 0) ui.fill({box.x, y, box.w, 19}, Palette::surface);
            const Box title{box.x + 3, y, label - 4, 19};
            if (!key.phase.empty() && label > 226) {
                ui.text({title.x, y, 94, 19}, key.phase, Palette::muted);
                ui.text({title.x + 97, y, label - 102, 19}, key.name);
            } else ui.text(title, !key.phase.empty() && ui.hover(title) ? key.phase : key.name);
            if (coverage) {
                std::snprintf(value, sizeof(value), "%zu/%zu", row.a.samples, row.b.samples);
                ui.text({cols - 99, y, 98, 19}, value, Palette::secondary);
            }
            auto number = [&](int column, double metric, bool present, unsigned color) {
                if (page_ == Page::Calls || page_ == Page::Jobs)
                    std::snprintf(value, sizeof(value), column == 2 ? "%+.0f" : "%.0f", metric);
                else std::snprintf(value, sizeof(value), column == 2 ? "%+.3f" : "%.3f", metric);
                ui.text({cols + column * cell, y, cell - 2, 19}, present ? value : "-", color);
            };
            const auto tone = !row.paired() ? Palette::muted : row.increased(stat_, tolerance_) ?
                Palette::warning : row.delta(stat_) < 0 ? Palette::success : Palette::secondary;
            number(0, row.a[stat_], row.a.samples, Palette::secondary);
            number(1, row.b[stat_], row.b.samples, Palette::heading);
            number(2, row.delta(stat_), row.paired(), tone);
            if (wide) {
                const bool percent = row.paired() && row.a[stat_] > 0;
                if (percent) std::snprintf(value, sizeof(value), "%+.1f%%", row.delta(stat_) / row.a[stat_] * 100.);
                ui.text({right - cell, y, cell - 2, 19}, percent ? value : "-", tone);
            }
        }
    }
public:
    void draw(Surface& ui, Box box, const Path& build, ProfileTimeline& timeline,
              Alpha::Engine::FrameProfiler& profiler, std::string_view scene, Alpha::Engine::Window* window) {
        if (box.w < 207 || box.h < 22) return;
        if (importing_) return importProfile(ui, box, build, window);
        if (browsing_) return files(ui, box);
        const int bottom = box.y + box.h, right = box.x + box.w;
        int x = box.x, y = box.y;
        auto button = [&](int width, std::string_view title, bool active = false, bool enabled = true) {
            if (x + width > right) { x = box.x; y += 23; }
            const Box area{x, y, width - 2, 21};
            x += width;
            return y + 21 <= bottom && ui.button(area, title, active, enabled);
        };
        for (unsigned i = 0; i < 2; ++i) {
            if (button(62, i ? "Take B" : "Take A", false, timeline.count() > 0)) {
                profiler.record(false);
                timeline.arm(false);
                auto data = ProfileExport::document(timeline, profiler, "editor+play", scene);
                if (data) set(i, "Timeline", ProfileReader::capture(*data));
                else error_ = data.error();
            }
            if (button(62, i ? "Open B" : "Open A")) {
                profiler.record(false);
                timeline.arm(false);
                browse(i, build);
                return;
            }
        }
        if (button(84, pages[unsigned(page_)], true)) {
            page_ = Page((unsigned(page_) + 1) % std::size(pages));
            refresh();
        }
        if (button(52, stats[unsigned(stat_)])) {
            stat_ = Stat((unsigned(stat_) + 1) % std::size(stats));
            refresh();
        }
        if (button(82, increases_ ? "Growth" : "All rows", increases_)) {
            increases_ = !increases_;
            refresh();
        }
        char text[48];
        std::snprintf(text, sizeof(text), "> %u%%", tolerance_);
        if (button(58, text)) {
            tolerance_ = tolerance_ == 0 ? 5 : tolerance_ == 5 ? 10 : tolerance_ == 10 ? 20 : 0;
            refresh();
        }
        if (button(52, "Swap", false, slots_[0].snapshot.frames && slots_[1].snapshot.frames)) {
            std::swap(slots_[0], slots_[1]);
            refresh();
        }
        if (button(86, "Trace jobs", profiler.tracingJobs(), !profiler.recording()))
            profiler.traceJobs(!profiler.tracingJobs());
        if (button(70, "Budget", false, slots_[0].snapshot.frames && slots_[1].snapshot.frames)) {
            std::error_code ec;
            auto path = build / "profile-budget.json";
            const bool custom = std::filesystem::exists(path, ec);
            error_.clear();
            checked_.clear();
            if (ec) error_ = ec.message();
            else if (auto result = ProfileBudget::check(slots_[0].snapshot, slots_[1].snapshot,
                                                        custom ? path : Path{}); !result)
                error_ = result.error();
            else checked_ = custom ? "Profile budget passed" : "CPU frame p95 passed (+5% limit)";
        }
        if (button(64, "Import")) {
            profiler.record(false);
            timeline.arm(false);
            error_.clear();
            importing_ = true;
            return;
        }
        y += 23;
        const int width = box.w >= 640 ? box.w / 2 : box.w;
        for (unsigned i = 0; i < 2; ++i) {
            if (y + 19 > bottom) return;
            int left = box.x + (width == box.w ? 0 : int(i) * width);
            ui.text({left, y, 20, 19}, i ? "B" : "A", Palette::heading);
            const auto& slot = slots_[i];
            ui.text({left + 20, y, width - 22, 19}, slot.title.empty() ?
                (i ? "Candidate" : "Baseline") : std::string_view(slot.title), Palette::secondary);
            if (width == box.w || i == 1) y += 20;
        }
        table(ui, {box.x, y, box.w, bottom - y});
    }
};
}
