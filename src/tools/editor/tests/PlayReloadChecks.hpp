#pragma once

#include "Project.hpp"

namespace Editor {
inline Status checkLivePlayScreen(PlaySession& session, Runtime& runtime) {
    const auto frames = session.frames;
    auto* owner = session.object(runtime, 0);
    auto replace = [&](std::string_view text) {
        return session.reloadSource(runtime, "src/ui.lua", text, .016f);
    };
    auto first = replace(R"(
        local n = ui:state(2,"reload_probe")
        ui:mount(Canvas{screen="live_test",Label{id="value",text="old"}})
        function Update(dt) n:set(n:get()+1) end
    )");
    if (!first) return fail(first.error());
    if (!*first) return {}; // A custom game may have no Lua HUD.
    auto widget = [&] { return runtime.ui().widget("live_test", "value"); };
    auto* label = widget();
    if (!label || replace(R"(
        ui:mount(Canvas{screen="live_test",Label{id="value",text="bad"}})
        function Update(dt) error("rejected frame") end
    )") || widget() != label) return fail("Play did not roll back a failed HUD");
    auto next = replace(R"(
        local n = ui:state(0,"reload_probe")
        assert(n:get()==3)
        ui:mount(Canvas{screen="live_test",Label{id="value",text="new"}})
    )");
    if (!next) return fail(next.error());
    if (*next != 1 || !widget() || !session.paused || session.frames != frames || session.object(runtime, 0) != owner)
        return fail("HUD reload changed the game or pause state");
    return {};
}

inline Status checkPlayReload(PlaySession& session, Runtime& runtime, const Document& document,
                              const PlayModules::Lease& original, std::weak_ptr<const PlayApi>& retired) {
    if (auto status = checkLivePlayScreen(session, runtime); !status) return status;
    auto replace = [&](const PlayModules::Lease& api) {
        return session.replaceCode(runtime, document.edit.data, api);
    };
    auto invalid = std::make_shared<PlayApi>(*original);
    invalid->version--;
    if (replace(invalid)) return fail("Accepted an incompatible Play API");
    *invalid = *original;
    invalid->reloadKey = {};
    if (replace(invalid)) return fail("Accepted a module without state compatibility checks");
    if (original->reloadKey.empty()) return {};
    *invalid = *original;
    ++invalid->instanceSize;
    if (replace(invalid)) return fail("Accepted a changed Play instance size");
    *invalid = *original;
    invalid->reloadKey = "changed";
    if (replace(invalid)) return fail("Accepted different game headers");
    *invalid = *original;
    invalid->validate = [](const PlayApi::Component&) -> Status { return fail("Rejected component"); };
    if (replace(invalid)) return fail("Ignored Play scene validation");

    PlayModules staged(Editor::project.bin, Editor::project.library);
    if (staged.acquire([](const PlayModules::Lease&) -> Status { return fail("Reject"); }))
        return fail("Published a rejected module");
    auto next = staged.acquire();
    if (!next) return fail(next.error());
    if (*next == original) return fail("Expected a separate module instance");
    auto* object = session.object(runtime, 0);
    const auto frames = session.frames;
    if (auto status = replace(*next); !status) return status;
    retired = *next;
    if (!session.paused || session.frames != frames || session.object(runtime, 0) != object)
        return fail("Play state reset during reload");
    return replace(original);
}
}
