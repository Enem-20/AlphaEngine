#pragma once

#include "StageField.hpp"
#include "StyleDraft.hpp"
#include "MaterialDraft.hpp"
#include "WidgetSource.hpp"

namespace Editor {
inline Status checkStageFields(Surface& ui) {
    ui.begin(nullptr);
    StageField field;
    std::string stored{"0.5"};
    auto show = [&] {
        field.draw(ui, {800, 80, 270, 24}, "Red", stored, [&](std::string next) -> Status {
            stored = std::move(next);
            return {};
        }, StageField::Type::Text, {}, true, nullptr, [](std::string_view value) {
            return MaterialDraft::validate("r", value);
        });
    };
    auto replace = [&](std::string text) {
        const TextInput::Input events[]{{{Key::A, KeyModifier::Control}, {}}, {{}, std::move(text)}};
        field.handle(events, static_cast<Window*>(nullptr));
    };
    ui.mouse = {.x = 970, .y = 90, .pressed = true, .inside = true};
    show();
    ui.mouse = {};
    replace("2");
    if (!field.active() || !field.error.contains("0 to 1") || field.finish() || stored != "0.5")
        return fail("Invalid material tint was accepted or lost focus");
    show();
    field.drawError(ui, 0);
    replace("0.75");
    if (!field.error.empty() || !field.finish() || field.active() || stored != "0.75")
        return fail("Correcting a stage value failed");
    ui.mouse = {.x = 970, .y = 90, .pressed = true, .inside = true};
    show();
    replace("not a number");
    const TextInput::Input escape[]{{{Key::Escape}, {}}};
    field.handle(escape, static_cast<Window*>(nullptr));
    if (!field.error.empty() || field.active() || stored != "0.75") return fail("Invalid input survived Escape");
    ui.begin(nullptr);
    Box visible{};
    ui.region({100, 90, 200, 140}, 0, 0, 200, 140, [&] {
        ui.region({25, 80, 190, 100}, 0, 0, 190, 100, [&] { visible = ui.visible({-5, 50, 220, 22}); });
    });
    if (visible.x != 125 || visible.y != 220 || visible.w != 175 || visible.h != 10)
        return fail("Field error escaped the nested inspector region");
    ShaderReflection::Field tint{"tint", ShaderReflection::Kind::Vec3, 0};
    auto invalid = MaterialDraft::validate("tint", "1,2", &tint);
    if (invalid || !invalid.error().contains("float3") || !MaterialDraft::validate("tint", "1,2,3", &tint) ||
        MaterialDraft::validate("texture", "../out.png")) return fail("Missing shader input constraints");
    if (!StyleDraft::channel("255") || StyleDraft::channel("256") || StyleDraft::channel("4.5") ||
        !StyleDraft::color(false, "#12ab34ff") || StyleDraft::color(true, "#12ab34ff") || StyleDraft::color(false, "#gggggg"))
        return fail("Incorrect style color validation");
    WidgetSource source;
    source.load(R"({"Label":{"anchorMax":[0.5,1],"fontSize":24}})", false, true);
    if (source.validate(0, "anchorMin", "0.6", 0) || !source.validate(0, "anchorMin", "0.5", 0) ||
        source.validate(0, "pivot", "-1", 0) || source.validate(0, "fontSize", "257") ||
        !source.validate(0, "fontSize", "256") || source.validate(0, "color", "#abc") ||
        !source.validate(0, "color", "#112233ff")) return fail("Incorrect widget property limits");
    return {};
}
}
