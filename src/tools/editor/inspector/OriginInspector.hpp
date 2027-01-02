#pragma once
#include "OriginChanges.hpp"
#include "Surface.hpp"

namespace Editor {
class OriginInspector {
    Document* document_{};
    int page_{}, object_{}, first_{};
    std::uint64_t revision_{};
    std::optional<OriginChanges> changes_;
    std::string error_;

    void refresh(Document& doc) {
        revision_ = doc.revision();
        auto result = OriginChanges::inspect(doc);
        if (result) {
            changes_ = std::move(*result);
            error_.clear();
        } else {
            changes_.reset();
            error_ = result.error();
        }
    }

  public:
    void close() {
        document_ = nullptr;
        changes_.reset();
        error_.clear();
    }
    void open(Document& doc) {
        auto* object = doc.edit.object();
        if (!object || !object->originNode) return close();
        document_ = &doc;
        page_ = doc.edit.page;
        object_ = object->id;
        first_ = 0;
        refresh(doc);
    }
    bool draw(Surface& ui, Document& doc, int x, int w, bool enabled) {
        if (!document_) return false;
        auto* object = doc.edit.object();
        if (!enabled || document_ != &doc || doc.edit.page != page_ || !object || object->id != object_) {
            close();
            return false;
        }
        if (ui.button({x, 158, 60, 24}, "Back")) {
            close();
            return true;
        }
        if (ui.button({x + w - 76, 158, 76, 24}, "Refresh") || doc.revision() != revision_) refresh(doc);
        const int count = changes_ ? int(changes_->entries().size()) : 0;
        ui.text({x + 64, 158, w - 144, 24}, "Overrides " + std::to_string(count), Palette::heading, true);
        if (!error_.empty()) ui.text({x, 186, w, 23}, error_, Palette::error);
        else ui.text({x, 186, w, 23}, changes_->owner(), Palette::secondary);
        if (!count) {
            if (changes_) ui.text({x, 215, w, 24}, "No local overrides", Palette::muted);
            return true;
        }

        constexpr int top = 214, line = 78;
        const int height = ui.height - top - 26, visible = std::max(1, height / line);
        first_ = std::clamp(first_ + ui.scroll({x, top, w, height}), 0, std::max(0, count - visible));
        for (int i = first_; i < std::min(count, first_ + visible); ++i) {
            const int y = top + (i - first_) * line;
            const auto& change = changes_->entries()[i];
            const bool shared = OriginChanges::publishable(change);
            const auto& entries = changes_->entries();
            const bool group = !change.type.empty() && (i == first_ || entries[i - 1].type != change.type) &&
                ((i + 1 < count && entries[i + 1].type == change.type) || (i && entries[i - 1].type == change.type));
            const int reset = group ? (w >= 295 ? 134 : 98) : 0;
            ui.group({x - 7, y, w + 14, line - 4}, change.title(), shared ? 139 : 75);
            ui.text({x, y + 25, 54, 22}, "Local", Palette::secondary);
            ui.text({x, y + 47, 54, 22}, "Origin", Palette::secondary);
            ui.text({x + 55, y + 25, w - 56, 22}, change.local.empty() ? "(empty)" : change.local);
            ui.text({x + 55, y + 47, w - 56 - reset, 22}, change.inherited.empty() ? "(empty)" : change.inherited);
            if (group && ui.button({x + w - reset, y + 47, reset - 1, 22}, w >= 295 ? "Revert component" : "Revert group")) {
                if (auto result = changes_->revertComponent(doc, change); !result) error_ = result.error();
                break;
            }
            if (shared && ui.button({x + w - 133, y + 1, 62, 23}, "Apply")) {
                if (auto result = changes_->apply(doc, change); !result) error_ = result.error();
                break;
            }
            if (ui.button({x + w - 69, y + 1, 68, 23}, "Revert")) {
                if (auto result = changes_->revert(doc, change); !result) error_ = result.error();
                break;
            }
        }
        return true;
    }
};
}
