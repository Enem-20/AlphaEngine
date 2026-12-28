#pragma once

#include "ConsoleFilters.hpp"

namespace Editor {
inline Status checkConsoleFilters(Surface& ui) {
    ConsoleFilters output(true), console(false);
    Output::Line build{.source = Output::Build, .level = Output::Error};
    Output::Line warning{.source = Output::Game, .level = Output::Warning};
    Output::Line error{.source = Output::Game, .level = Output::Error};
    Output::Line info{.source = Output::Game, .level = Output::Info};
    if (console.accepts(build) || !output.accepts(build) || !console.accepts(info))
        return fail("Incorrect default log filters");
    auto select = [&](ConsoleFilters& filters, int x, int row) {
        ui.begin(nullptr);
        filters.beginFrame();
        ui.mouse = {.x = float(x), .y = 110, .pressed = true, .inside = true};
        filters.buttons(ui, {100, 100, 480, 160});
        if (!filters.active()) return false;
        ui.mouse.y = float(138 + row * 24);
        return filters.draw(ui, nullptr) && !filters.active();
    };
    if (!select(output, 130, 2) || !output.accepts(info) || output.accepts(build))
        return fail("Could not select Game directly in Output");
    if (!select(output, 230, 2) || output.accepts(warning) || output.accepts(build) || !output.accepts(error))
        return fail("Output did not combine source and severity");
    if (!select(console, 230, 1) || console.accepts(info) || !console.accepts(warning) ||
        !console.accepts(error) || console.accepts(build) || output.accepts(warning))
        return fail("Console and Output severity filters interfered");
    if (select(output, 130, 10) || output.active() || output.accepts(build))
        return fail("Outside click changed the source filter");
    if (!select(output, 130, 0) || !output.accepts(build) || output.accepts(warning))
        return fail("Resetting the source lost the severity filter");
    ui.begin(nullptr);
    return {};
}
}
