#pragma once

#include "InputActionsStudio.hpp"

namespace Editor {
inline Status checkInputActions(Surface& ui, const std::filesystem::path& root) {
    auto defaults = InputActions::defaults();
    auto text = defaults.encode(), code = defaults.header();
    if (!text || !code) return fail("Could not produce input action defaults");
    auto rows = InputActions::decode(*text);
    if (!rows || rows->rows != defaults.rows || InputActions::decode(R"({"version":1,"bindings":[{}]})"))
        return fail("Input actions lost information or accepted a malformed binding");
    auto& row = defaults.rows.emplace_back(defaults.rows.front());
    if (defaults.header()) return fail("Duplicate input action accepted");
    row.action = "MoveAgain";
    if (defaults.header()) return fail("Input collision accepted");
    row.context = "Menu";
    if (!defaults.header()) return fail("Different contexts may reuse bindings");
    row.action = "Bad;Name";
    if (defaults.header()) return fail("Input action accepted invalid C++");
    if (auto s = writeDocumentFile(root / InputActions::source,*text); !s) return s;
    if (auto s = writeDocumentFile(root / InputActions::output,*code); !s) return s;
    StudioFiles files;
    InputActionsStudio panel;
    if (auto s = panel.open(root, {}, files); !s) return s;
    auto draw = [&](int x, int y, std::vector<TextInput::Input> input = {}) {
        ui.begin(nullptr);
        ui.mouse = {.x=float(x),.y=float(y),.pressed=x>0,.inside=true};
        panel.draw(ui,input,nullptr,0);
    };
    const int x = ui.width - 245;
    draw(x,85);
    draw(0,0,{{{},"Sprint"},{{Key::Enter},{}}});
    draw(x,139);
    draw(0,0,{{{},"Menu"},{{Key::Enter},{}}});
    draw(ui.width-42,174);
    draw(x,230);
    if (!panel.typing()) return fail("Input Actions did not listen for a key");
    draw(0,0,{{{Key::F1},{}}});
    draw(ui.width-42,287);
    if (panel.typing() || !panel.dirty()) return fail("Input map edit did not mark the document");
    draw(ui.width-145,17);
    if (panel.dirty() || !files.changes.contains(root / InputActions::source) ||
        !files.changes.contains(root / InputActions::output)) return fail("Input action save lost a companion");
    InputActionFiles reopened;
    InputActions map;
    if (auto s = reopened.open(root,root/InputActions::source,files,map); !s) return s;
    if (map.rows.front() != InputActions::Binding{"Sprint","Menu",2,unsigned(Key::F1),unsigned(GameButton::Down)})
        return fail("Input Actions lost player, context, key or gamepad changes");
    auto generated = readDocumentFile(root/InputActions::output);
    auto expected = map.header();
    if (!generated || !expected || *generated != *expected || !generated->contains("Context::Menu"))
        return fail("Input Actions wrote a stale header");
    if (auto s = writeDocumentFile(root/InputActions::output,"// Local edit"); !s) return s;
    if (reopened.save(map) || reopened.open(root,{},files,map)) return fail("Input Actions overwrote user code");
    ui.begin(nullptr);
    return ui.finish();
}
}
