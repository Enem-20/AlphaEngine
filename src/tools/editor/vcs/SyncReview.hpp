#pragma once

#include "RevisionUi.hpp"
#include "Repository.hpp"
#include "StudioFiles.hpp"

namespace Editor::Vcs {
// UI-only checks complement the workspace checks on the Perforce worker.
// The file list stays in the request, including the pinned depot revisions.
class SyncReview {
    int first_{};
    size_t conflicts_{};
    bool presented_{};
    std::string summary_, target_, notice_;

  public:
    enum class Choice { Wait, Cancel, Apply };
    void prepare(SyncPlan& plan, const std::filesystem::path& root, const StudioFiles& files) {
        first_ = 0;
        conflicts_ = 0;
        presented_ = false;
        size_t adds{}, deletes{};
        for (size_t i = 0; i < plan.files.size(); ++i) {
            auto& file = plan.files[i];
            adds += file.action == "add";
            deletes += file.action == "delete";
            if (file.conflict.empty()) {
                const auto path = root / Editor::pathFromUtf8(file.path);
                if (OfflineEdits::drafted(path)) file.conflict = "Review the local draft in Drafts first.";
                else if (auto s = files.checkReplacement(path); !s) file.conflict = s.error();
            }
            if (!file.conflict.empty()) {
                if (!conflicts_) first_ = int(i);
                ++conflicts_;
            }
        }
        summary_ = "Get Latest   /   CL " + plan.change + "     " + std::to_string(adds) + " new    " +
                   std::to_string(plan.files.size() - adds - deletes) + " updated    " + std::to_string(deletes) +
                   " deleted";
        target_ = (plan.stream.empty() ? "" : plan.stream + "    /    ") + plan.client;
        notice_ = conflicts_ ? std::to_string(conflicts_) + " blocked. Resolve these files and run Get Latest again."
                             : "Only these project files will be synced. Local drafts and shelves stay separate.";
    }
    Choice draw(Surface& ui, const SyncPlan& plan, std::string_view error, bool escape) {
        using namespace revision_ui;
        const int w = std::min(ui.width - 32, 940), h = std::min(ui.height - 32, 584);
        const int x = (ui.width - w) / 2, y = (ui.height - h) / 2;
        ui.fill({x, y, w, h}, Palette::panel);
        ui.outline({x, y, w, h}, Palette::border);
        ui.text({x + 16, y + 8, w - 32, 27}, summary_, Palette::heading);
        ui.text({x + 16, y + 36, w - 32, 24}, target_, Palette::muted);
        Box area{x + 12, y + 68, w - 24, h - 154};
        ui.fill(area, Palette::inset);
        const int step = conflicts_ ? 46 : 26;
        const auto end = scroll(ui, area, first_, int(plan.files.size()), step);
        for (int i = first_; i < end; ++i) {
            const auto& f = plan.files[i];
            const int line = area.y + (i - first_) * step;
            const auto revisions = (f.have.empty() ? "" : "#" + f.have + " -> ") + "#" + f.revision;
            ui.text({area.x + 8, line, 78, 24}, f.action, statusColor(f.action));
            ui.text({area.x + 90, line, 141, 24}, revisions, Palette::muted);
            ui.text({area.x + 234, line, area.w - 252, 24}, tail(f.path, area.w - 252), Palette::text);
            if (!f.conflict.empty())
                ui.text({area.x + 90, line + 22, area.w - 106, 22}, f.conflict, Palette::warning);
        }
        ui.text({x + 16, y + h - 80, w - 32, 30}, error.empty() ? std::string_view(notice_) : error,
                !error.empty() ? Palette::error
                : conflicts_   ? Palette::warning
                               : Palette::muted);
        if (escape || ui.button({x + w - 264, y + h - 42, 100, 30}, "Cancel")) return Choice::Cancel;
        // A mouse press intended for the underlying panel may arrive in the
        // same frame as the asynchronous preview. Require a visible review.
        const bool apply = ui.button({x + w - 156, y + h - 42, 144, 30}, "Sync files", true,
                                     !conflicts_ && error.empty());
        if (presented_ && apply)
            return Choice::Apply;
        presented_ = true;
        return Choice::Wait;
    }
};
} // namespace Editor::Vcs
