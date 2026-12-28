#pragma once
#include "BuildConfirmation.hpp"

namespace Editor {
inline Status checkBuildConfirmation(Surface& ui) {
    using Action = BuildConfirmation::Action;
    BuildConfirmation dialog;
    std::vector<GameBuildPlan::Job> jobs;
    for (int i = 0; i < 32; ++i) {
        auto& job = jobs.emplace_back();
        job.id = "build_target_" + std::to_string(i);
        job.directory = std::filesystem::path(u8"project/тест сборки") / std::string(90, 'a') / job.id;
    }
    auto draw = [&](BuildOperation operation, int scroll = 0, int x = 0, int y = 0) {
        ui.begin(nullptr);
        ui.mouse.inside = true;
        ui.mouse.pressed = x != 0;
        ui.mouse.x = float(x);
        ui.mouse.y = float(y);
        ui.gestures = {.wheelX = 660, .wheelY = 405, .rows = scroll};
        return dialog.draw(ui, nullptr, operation, jobs);
    };
    if (draw(BuildOperation::Clean) != Action::Wait || draw(BuildOperation::Clean, 0, 20, 20) != Action::Wait)
        return fail("Build cleanup requires explicit confirmation");
    std::string id, folder;
    for (const auto& line : dialog.lines_) {
        if (line.target != 0) continue;
        if (line.text.size() > 80) return fail("Build directory overflow");
        (line.heading ? id : folder) += line.text;
    }
    const auto path = jobs.front().directory.generic_u8string();
    if (id != jobs.front().id || folder != std::string(path.begin(), path.end()))
        return fail("Build confirmation lost part of a target or path");
    if (draw(BuildOperation::Rebuild, 10000) != Action::Wait || dialog.offset_ <= 0)
        return fail("Build confirmation did not scroll to later targets");
    if (draw(BuildOperation::Reconfigure, -10000) != Action::Wait || dialog.offset_ != 0)
        return fail("Build confirmation could not return to the first target");
    if (draw(BuildOperation::Rebuild, 0, 870, 620) != Action::Cancel ||
        draw(BuildOperation::Reconfigure, 0, 984, 620) != Action::Confirm)
        return fail("Build confirmation buttons");
    jobs.resize(1);
    jobs.front().directory = std::filesystem::path(u8"build/длинное-имя-каталога-сборки-проекта/target");
    ui.begin(nullptr);
    ui.width = 320;
    ui.height = 240;
    if (dialog.draw(ui, nullptr, BuildOperation::Rebuild, jobs) != Action::Wait)
        return fail("Unexpected build action after resize");
    for (const auto& line : dialog.lines_) {
        std::string_view text = line.text;
        int count{};
        char32_t character{};
        while (!text.empty())
            if (!Utf8::next(text, character) || ++count > 26)
                return fail("Build confirmation split a UTF-8 path or exceeded compact width");
    }
    jobs.clear();
    if (draw(BuildOperation::Clean, 0, 984, 440) != Action::Wait)
        return fail("Empty build confirmation");
    ui.begin(nullptr);
    return ui.finish();
}
}
