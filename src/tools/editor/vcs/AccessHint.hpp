#pragma once

#include "../project/EditorProject.hpp"
#include "Repository.hpp"
#include "Surface.hpp"

namespace Editor::Vcs {
struct AccessHint {
    static bool writable(const SaveCheckout& file) {
        return file.editable();
    }
    static bool canCheckout(const SaveCheckout& file) {
        return !file.syncing && !file.added && !SaveCheckout::writable(file.state) &&
               (file.reason == AccessReason::None || file.reason == AccessReason::Checkout);
    }
    static std::string_view checkoutLabel(const SaveCheckout& file) {
        if (file.syncing) return "Checking...";
        return file.state == SaveState::Draft ? "Retry" : "Check out";
    }
    static std::string_view saveHint(const SaveCheckout& file) {
        if (file.syncing) return "Checking out in background";
        const bool saved = file.state == SaveState::Draft;
        if (file.added) return "Open for add. Review in Drafts";
        if (file.reason == AccessReason::Locked) return "Locked by another user. Saves stay local";
        if (file.reason == AccessReason::Outdated) return "Sync required. Saves stay local";
        if (file.reason == AccessReason::Pending) return saved ? "Conflict. Compare in Drafts" : "Review existing open";
        if (file.reason == AccessReason::Mapping) return "Check workspace settings";
        return saved ? "Saved locally. Auto checkout pending" : "Auto checkout on save";
    }
    static std::string_view title(const SaveCheckout& file) {
        if (file.syncing) return "Checking out...";
        switch (file.state) {
        case SaveState::Draft: return file.reason == AccessReason::Pending ? "Draft / conflict" : "Local draft";
        case SaveState::Open:
            if (!file.message.empty()) return "Checked out / offline";
            return file.exclusive ? "Exclusive checkout" : "Checked out";
        case SaveState::Offline: return file.localSave ? "Offline / local save" : "Offline";
        case SaveState::Untracked: return "Local file";
        case SaveState::Checking: return file.localSave ? "Local save" : "Checking Perforce...";
        case SaveState::Blocked:
            switch (file.reason) {
            case AccessReason::Locked: return file.localSave ? "Locked / local save" : "Locked by another workspace";
            case AccessReason::Outdated: return file.localSave ? "Outdated / local save" : "Sync required";
            case AccessReason::Mapping: return "Outside workspace";
            case AccessReason::Pending: return "Check existing open";
            default:
                if (file.localSave) return file.exclusive ? "Local save (+l)" : "Local save";
                return file.exclusive ? "Read only (+l)" : "Read only";
            }
        default: return {};
        }
    }
    static std::string_view help(const SaveCheckout& file) {
        if (file.canDraft()) {
            if (file.reason == AccessReason::Locked)
                return "Keep editing. Saves stay local until the owner releases the lock and you check out.";
            if (file.reason == AccessReason::Outdated)
                return "Review local changes, then use Version Control > Perforce > Get Latest before checking out.";
            return "Save locally now. The editor checks out automatically when online. Cannot shelve or submit local drafts.";
        }
        switch (file.state) {
        case SaveState::Draft:
            return file.reason == AccessReason::Pending ?
                "Draft kept separately. Compare it with the working file in Version Control > Drafts before resolving." :
                "Saved outside the workspace. Automatic checkout pending. Cannot shelve or submit until applied.";
        case SaveState::Checking: return "Wait for the workspace check. You can keep browsing.";
        case SaveState::Offline: return "Check Perforce settings and the local data folder.";
        case SaveState::Untracked: return "Saved to the working folder. Use Reconcile to include this file in a changelist.";
        case SaveState::Open: return "You can edit. Use Version Control to review or revert your work.";
        case SaveState::Blocked:
            switch (file.reason) {
            case AccessReason::Checkout: return "Choose Check out in the inspector or Files > Version Control.";
            case AccessReason::Locked: return "Ask the owner to submit, revert or unlock. Refresh and check out.";
            case AccessReason::Outdated: return "Use Version Control > Perforce > Get Latest, then check out.";
            case AccessReason::Mapping: return "Open Version Control > Setup and check the workspace root and view.";
            case AccessReason::Pending: return "Review open files in Changes. Check the user and workspace in Setup.";
            default: return "Check the server, login and workspace in Version Control > Setup. Refresh.";
            }
        default: return {};
        }
    }
    // Simple shapes also work with projects that don't include icon fonts.
    static void icon(Surface& ui, Box box, const SaveCheckout& file) {
        const int x = box.x + (box.w - 12) / 2, y = box.y + (box.h - 14) / 2;
        if (file.state == SaveState::Unbound) return;
        if (file.state == SaveState::Draft) {
            ui.outline({x+1, y, 11, 14}, Palette::warning);
            for (int i : {4, 8}) ui.fill({x+4, y+i, 5, 2}, Palette::warning);
        } else if (file.state == SaveState::Checking) {
            for (int i = 0; i != 3; ++i) ui.fill({x + i * 4, y + 6, 2, 2}, Palette::muted);
        } else if (file.state == SaveState::Untracked) {
            ui.fill({x + 5, y + 2, 2, 10}, Palette::heading);
            ui.fill({x + 1, y + 6, 10, 2}, Palette::heading);
        } else if (file.state == SaveState::Open) {
            for (int i = 0; i < 3; ++i) ui.fill({x + i, y + 6 + i, 2, 3}, Palette::success);
            for (int i = 0; i < 8; ++i) ui.fill({x + 3 + i, y + 9 - i, 2, 3}, Palette::success);
        } else {
            const unsigned color = file.state == SaveState::Offline ? Palette::error : Palette::warning;
            ui.outline({x + 2, y, 8, 8}, color);
            ui.fill({x, y + 5, 12, 9}, color);
            ui.fill({x + 5, y + 8, 2, 4}, Palette::panel);
        }
    }
    static void tooltip(Surface& ui, const SaveCheckout& file) {
        if (file.state == SaveState::Unbound) return;
        int width = std::min(ui.width - 12, 650);
        auto lines = [&](std::string_view text, auto consume) {
            int cols = std::max(1, (width - 24) / 9);
            while (!text.empty()) {
                size_t n = std::min<size_t>(text.size(), cols);
                if (n < text.size()) {
                    auto word = text.rfind(' ', n);
                    if (word != text.npos && word > n/2) n = word;
                    while (n && (text[n] & 0xc0) == 0x80) --n;
                    if (!n) return;
                }
                consume(text.substr(0,n));
                text.remove_prefix(n);
                while (text.starts_with(' ')) text.remove_prefix(1);
            }
        };
        const auto advice = help(file);
        int h = 37;
        for (std::string_view value : {std::string_view(file.message), advice})
            lines(value,[&](auto) {h += 22;});
        int x = std::clamp(int(ui.mouse.x) + 12, 6, ui.width - width - 6);
        int y = int(ui.mouse.y) + 19;
        if (y + h > ui.height - 6) y = std::max(6, int(ui.mouse.y) - h - 8);
        ui.fill({x,y,width,h}, Palette::surface);
        ui.outline({x,y,width,h}, Palette::divider);
        ui.text({x + 10,y + 4,width - 20,24}, "Perforce   /   " + std::string(title(file)), Palette::heading);
        y += 29;
        for (std::string_view value : {std::string_view(file.message), advice})
            lines(value,[&](auto line) {
                ui.text({x+10,y,width-20,22}, line, Palette::text);
                y += 22;
            });
    }
    static void draw(Surface& ui, const std::filesystem::path& path, Box box) {
        if (ui.hover(box)) tooltip(ui, Editor::project.files().access(path));
    }
};
} // namespace Editor::Vcs
