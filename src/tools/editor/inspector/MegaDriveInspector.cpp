#include "MegaDriveInspector.hpp"
#include "AssetBudget.hpp"

namespace Editor {
namespace {
struct Marker {
    const char* text;
    unsigned color;
};
Marker marker(MegaDriveProfile::Support kind) {
    using S = MegaDriveProfile::Support;
    switch (kind) {
        case S::Shared: return {"MD C++", Palette::success};
        case S::Core: return {"MD 2D", Palette::heading};
        case S::Baked: return {"Baked", Palette::heading};
        case S::Omitted: return {"Skipped", Palette::secondary};
        case S::Unsupported: return {"No MD", Palette::warning};
        default: return {"MD ?", Palette::secondary};
    }
}

unsigned tint(MegaDriveReport::Level level) {
    using L = MegaDriveReport::Level;
    return level == L::Error ? Palette::error : level == L::Warning ? Palette::warning : Palette::secondary;
}
}

std::unique_ptr<MegaDriveInspector> MegaDriveInspector::open(const EditorProject& project) {
    auto target = MegaDriveProfile::read(project);
    return target ? std::make_unique<MegaDriveInspector>(std::move(*target)) : nullptr;
}

void MegaDriveInspector::badge(Surface& ui, Box box, std::string_view type) const {
    auto info = marker(profile_.support(type));
    ui.text(box, info.text, info.color, true);
}

// The audit already knows how to distinguish a cartridge from other .bin
// files, reserve stack space and read the converter's VRAM allocation.
void MegaDriveInspector::readBudgets(const std::filesystem::path& root) {
    AssetAudit audit;
    AssetBudget(audit).linked(root, {}, [](const auto&, const auto&) {});
    budgets_.clear();
    for (const auto& budget : audit.budgets) {
        if (!budget.name.starts_with("Mega Drive ")) continue;
        auto name = budget.name.substr(11);
        const auto sep = name.find("   ");
        if (sep == name.npos) continue;
        auto label = name.substr(0, sep);
        const auto tail = name.rfind("   ");
        const auto detail = name.substr(tail + 3);
        auto value = budget.memory ? BuildMemory::kib(budget.used) + " / " + BuildMemory::kib(budget.limit) :
                                    std::to_string(budget.used) + " / " + std::to_string(budget.limit);
        budgets_.push_back({detail, Palette::secondary});
        if (label == "VRAM" && tail > sep)
            budgets_.push_back({name.substr(sep + 3, tail - sep - 3), budget.exceeded() ? Palette::error : Palette::text});
        budgets_.push_back({label + "   " + value, budget.exceeded() ? Palette::error : Palette::text});
    }
}

void MegaDriveInspector::describe(const Scene& scene, int selected) {
    const auto& r = report_;
    const auto total = r.errors + r.warnings;
    caption_ = total ? "MD  " + std::to_string(total) : r.otherScene ? "MD  -" : "MD";
    const MegaDriveReport::Finding* focus{};
    for (const auto& item : r.findings) {
        if (!focus || (item.index == selected && focus->index != selected) ||
            (item.index == focus->index && item.level > focus->level)) focus = &item;
    }
    hintColor_ = focus ? tint(focus->level) : Palette::secondary;
    hint_ = focus ? "MD   " + focus->message : "MD   320 x 224   /   Open MD for limits";
    if (!open_) return;
    rows_.clear();
    auto line = [&](std::string text, unsigned color = Palette::text, int index = -1) {
        rows_.push_back({std::move(text), color, index});
    };
    line(scene.name, Palette::heading);
    if (!profile_.scene.empty()) {
        auto file = profile_.scene.filename().u8string();
        line("ROM   " + std::string(file.begin(), file.end()), Palette::secondary);
    }
    if (!r.otherScene && profile_.error.empty()) {
        line("Screen   " + std::to_string(scene.canvasWidth) + " x " + std::to_string(scene.canvasHeight) +
             "  /  320 x 224");
        if (!profile_.legacy) {
            line("Runtime objects   " + std::to_string(r.shared) +
                 (profile_.capacity ? " / " + std::to_string(profile_.capacity) : ""),
                 profile_.capacity && r.shared > profile_.capacity ? Palette::error : Palette::text);
            for (const auto& system : profile_.systems) line("C++   " + system, Palette::success);
        }
        if (!profile_.legacy && (!profile_.adapter || !profile_.actors.empty()))
            line("Actor sprites   ~" + std::to_string(r.actors * 2) + " / 80");
        if (r.excluded) line("Skipped prefabs + children   " + std::to_string(r.excluded), Palette::secondary);
        if (r.omitted) line("Skipped components   " + std::to_string(r.omitted), Palette::secondary);
    }
    if (total) line(std::to_string(r.errors) + " errors   /   " + std::to_string(r.warnings) + " warnings",
                    r.errors ? Palette::error : Palette::warning);
    for (const auto& item : r.findings) {
        if (item.index >= 0) line(">  " + scene.objects[item.index].name, Palette::heading, item.index);
        line(item.message, tint(item.level), item.index);
    }
    line("Tile conversion", Palette::heading);
    line("16 x 32 px per actor frame");
    line("Up to 191 actor frames");
    line("1536 tiles before reservations");
    line("80 sprites   /   20 per line");
    line("4 palettes   /   15 visible each");
    line("64 KiB RAM   /   4 KiB stack");
    line("No Lua, shaders or networking");
    line("MD C++   shared in runtime", Palette::success);
    line("Baked   converted on build", Palette::heading);
    if (!profile_.omitted.empty()) {
        line("Skipped by profile", Palette::heading);
        for (const auto& type : profile_.omitted) line(type, Palette::secondary);
    }
    line("MD ?   check project adapter", Palette::secondary);
    line("Last build   /   saved files", Palette::heading);
    if (budgets_.empty()) line("Build a ROM, then reopen MD");
    rows_.insert(rows_.end(), budgets_.begin(), budgets_.end());
    line("F6 > Audit > Budgets", Palette::secondary);
}

bool MegaDriveInspector::draw(Surface& ui, Document& doc, int x, int width, bool preview, int& selected) {
    auto& edit = doc.edit;
    bool changed = page_ != edit.page || revision_ != doc.revision() || preview || preview_;
    preview_ = preview;
    if (changed) {
        page_ = edit.page;
        revision_ = doc.revision();
        report_ = MegaDriveReport::inspect(profile_, edit.scene(), doc.sceneFile());
    }
    if (changed || selection_ != edit.index) {
        first_ = 0;
        selection_ = edit.index;
        describe(edit.scene(), selection_);
    }
    if (!open_) {
        const int available = std::max(40, width - 138);
        const int button = std::clamp(available - 72, 40, 75);
        if (available >= 112) ui.text({x,40,available-button-2,26}, "Inspector");
        const Box toggle{x + available - button, 41, button, 24};
        if (!ui.button(toggle, {})) {
            const auto color = report_.errors ? Palette::error : report_.warnings ? Palette::warning : Palette::heading;
            ui.text(toggle, caption_, color, true);
            ui.text({x,134,width,18}, hint_, hintColor_);
            return false;
        }
        readBudgets(doc.path().parent_path().parent_path());
        open_ = true;
        first_ = 0;
        describe(edit.scene(), selection_);
    }
    if (ui.button({x+width-69,41,69,24}, "Back")) {
        open_ = false;
        return true;
    }
    ui.text({x,40,width-72,26}, "Mega Drive", Palette::heading);
    const Box area{x, 72, width, std::max(0, ui.height - 72 - 58)};
    const int count = area.h / 23;
    const int last = std::max(0, int(rows_.size()) - count);
    int move = ui.scroll(area);
    const int bottom = ui.height - 54;
    if (ui.button({x,bottom,52,24}, "Prev", false, first_ > 0)) move -= count;
    if (ui.button({x+width-52,bottom,52,24}, "Next", false, first_ < last)) move += count;
    first_ = std::clamp(first_ + move, 0, last);
    ui.text({x+52,bottom,width-104,24}, std::to_string(first_+1) + " / " + std::to_string(rows_.size()),
            Palette::secondary, true);
    for (int n=0; n<count && first_+n < int(rows_.size()); ++n) {
        const auto& row = rows_[first_+n];
        const Box box{x, area.y + n * 23, width, 23};
        if (row.index >= 0) {
            if (ui.hover(box)) ui.fill(box, Palette::hover);
            if (ui.click(box)) {
                selected = row.index;
                open_ = false;
                return true;
            }
        }
        ui.text(box, row.label, row.color);
    }
    return true;
}
}
