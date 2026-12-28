#pragma once

#include "CodeDebugger.hpp"

namespace Editor {
inline Status checkDebugGameView(Surface& ui, const std::filesystem::path& directory) {
    CodeDebugger code;
    auto click = [&](Box box, int x, int y, bool building = false) {
        ui.begin(nullptr);
        code.beginFrame();
        const bool choosing = code.choosing();
        PointerState mouse{.x=float(x),.y=float(y),.pressed=true,.inside=true};
        ui.mouse = choosing ? PointerState{} : mouse;
        code.draw(ui,{box.x,box.y,box.w,21},{box.x,box.y+24,box.w,box.h-24},
                  !building,building,[] {},[](auto&,int) {});
        ui.mouse = mouse;
        ui.mouse.pressed = choosing;
        code.drawMenus(ui,nullptr);
        return code.choosing();
    };
    constexpr Box full{20,60,670,100};
    if (!click(full,180,70) || !code.launch.embedded || click(full,180,118) || code.launch.embedded)
        return fail("Debug target menu did not select a separate window");
    if (!click(full,180,70) || click(full,10,10) || code.launch.embedded)
        return fail("Outside click changed debug target");
    if (!click(full,180,70) || click(full,180,94) || !code.launch.embedded)
        return fail("Debug target menu did not restore embedded output");
    if (click(full,180,70,true) || click(full,290,70,true))
        return fail("Debug selectors enabled during build");
    if (click(full,290,70) != bool(ALPHA_DEBUG_VULKAN)) return fail("Debug API ignores SDK support");
    if constexpr (ALPHA_DEBUG_VULKAN) {
        if (click(full,290,118) || code.launch.backend != GraphicsBackend::Vulkan)
            return fail("Debug API menu did not select Vulkan");
        constexpr Box narrow{60,745,195,62};
        if (!click(narrow,191,751) || click(narrow,191,706) || code.launch.backend != GraphicsBackend::OpenGL)
            return fail("Compact API menu did not open upwards or select OpenGL");
    }
    if (!click(full,180,70)) return fail("Debug output menu missing");
    code.beginFrame();
    code.drawMenus(ui,nullptr);
    if (code.choosing()) return fail("Hidden debug panel retained its menu");

    using Stream = Alpha::Engine::Authoring::DebugStream;
    Stream editor, game;
    if (auto status = editor.create(directory); !status) return status;
    if (auto status = game.connect(directory); !status) return status;
    std::uint8_t image[32]{};
    image[0] = 9;
    image[16] = 17;
    if (game.write(image,0,2,false) || game.write(image,Stream::maxWidth+1,2,false) ||
        !game.write(image,4,2,true)) return fail("Invalid debug frame size handling");

    GameFrame frame;
    auto& view = code.game;
    auto draw = [&](bool paused) {
        ui.begin(nullptr);
        frame.begin();
        return view.draw(editor,paused,code.launch.backend,ui,frame,{20,30,300,240});
    };
    if (auto result = draw(false); !result) return result;
    auto rect = view.picture();
    auto first = frame.frame().atlas;
    if (rect.x != 20 || rect.y != 90 || rect.w != 300 || rect.h != 150 ||
        frame.frame().count != 1 || !first.valid() || first.rgba[0] != 17 || first.rgba[16] != 9)
        return fail("Game image lost its orientation or aspect ratio");
    if (!draw(true) || frame.frame().atlas != first) return fail("Paused game lost its last frame");
    if (!game.write(image,4,2,false) || !game.write(image,4,2,false) || first.rgba[0] != 17 ||
        !draw(false) || frame.frame().atlas.revision == first.revision || frame.frame().atlas.rgba[0] != 9)
        return fail("Frame exchange overwrote the displayed frame or reused stale pixels");

    using T = InputEventType;
    InputEvent event;
    InputEvent outside[]{ {.type=T::MouseDown,.button=MouseButton::Left,.x=85,.y=36} };
    if (view.route(editor,outside,2,2) || game.receive(event)) return fail("Letterbox received game input");
    InputEvent play[]{
        {.type=T::MouseDown,.button=MouseButton::Left,.x=85,.y=82.5f},
        {.type=T::KeyDown,.key=Key::F5},
        {.type=T::KeyDown,.key=Key::Escape},
        {.type=T::Text,.text="Привет"},
        {.type=T::MouseUp,.button=MouseButton::Left,.x=190,.y=155},
        {.type=T::KeyDown,.key=Key::F5,.modifiers=KeyModifier::Shift}
    };
    if (!view.route(editor,play,2,2) || !game.receive(event) || event.type != T::MouseDown ||
        event.x != 2 || event.y != 1 || !game.receive(event) || event.key != Key::F5 ||
        !game.receive(event) || event.key != Key::Escape || !game.receive(event) || event.text != "Привет" ||
        !game.receive(event) || event.type != T::MouseUp || event.x <= 4 || game.receive(event))
        return fail("Debug game focus, key, text or pointer forwarding failed");
    InputEvent escape[]{ {.type=T::KeyDown,.key=Key::Escape,.modifiers=KeyModifier::Shift} };
    if (!view.route(editor,escape,1,1) || view.focused() || !game.receive(event) ||
        event.type != T::FocusLost || game.receive(event)) return fail("Debug game did not release input");
    view.clear();
    editor.close();
    if (game.active()) return fail("Debug stream still active after stop");
    game.close();
    ui.begin(nullptr);
    return ui.finish();
}
}
