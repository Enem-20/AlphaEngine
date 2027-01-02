#pragma once

#include "ComponentInspector.hpp"
#include <Alpha/Engine/Authoring/ComponentGroup.hpp>

namespace Editor {
namespace group_check {
struct Lamp {
    static constexpr char editorGroup[] = "  Lighting  ";
    float radius{};
};
struct Spell { static constexpr auto editorGroup = "Effects"; };
struct Legacy { int editorGroup{}; };
struct Empty { static constexpr char editorGroup[] = "  "; };
static_assert(Authoring::componentGroup<Lamp>() == "Lighting" && sizeof(Lamp) == sizeof(float));
static_assert(Authoring::componentGroup<Spell>() == "Effects");
static_assert(Authoring::componentGroup<Legacy>().empty() && Authoring::componentGroup<Empty>().empty());
static_assert(Authoring::componentGroup<int>().empty());
}

inline Status checkComponentGroups(Surface& ui, const std::filesystem::path& dir) {
    using G = ComponentGroups;
    static_assert(G::of("NetworkSession") == G::Network && G::of("NetworkAnimator") == G::Network);
    static_assert(G::of("RigidBody2D") == G::Physics && G::of("MeshCollider3D") == G::Physics);
    static_assert(G::of("Lua/Network.lua") == G::Scripts && G::of("UI/hud.json") == G::Screens);
    static_assert(G::of("MeshRenderer") == G::Models && G::of("NetworkInventory") == G::Project);
    PlayApi api{};
    api.describe = [](std::vector<ComponentSource>& out) {
        out.emplace_back().value = {"NetworkIdentity", {{"networkId", 0}, {"fields", 0, ""}}};
        out.emplace_back().value.type = "Camera3D"; // Forbidden on this object.
        out.emplace_back().value.type = "NetworkTransform";
        out.emplace_back().value = {"Health", {{"hp", 100}}};
    };
    api.allow = [](const auto&, const auto&) { return true; };
    api.current = [](GameObject*, const auto&, const auto& field) { return field.value; };
    Document doc(dir / "scenes.json");
    doc.catalog = &api;
    doc.edit.scene().append({"Test", "Rectangle", 0, 0, 10, 10, "#ffffff"});
    doc.edit.select({0}, 0);
    ComponentInspector panel;
    panel.refresh(api, doc);
    std::string focus, draft;
    int fields{};
    auto click = [&](int x, int y, int width = 360, int height = 0) {
        ui.begin(nullptr);
        if (height) ui.height = height;
        ui.mouse = {.x = float(x), .y = float(y), .pressed = x > 0, .inside = true};
        fields = 0;
        panel.draw(ui, doc, {20, width, 0}, nullptr, focus, draft, [](auto&&...) {},
                   [&](auto&&...) { ++fields; }, [](Box, auto, auto) { return false; });
    };
    const auto rev = doc.revision();
    panel.open();
    // Project, Rendering and Network. The empty Cameras and Models groups are omitted.
    click(30, 139, 225);
    click(30, 109, 225); // NetworkTransform needs an identity.
    if (!panel.adding() || rev != doc.revision()) return fail("Group enabled a missing dependency");
    click(30, 12, 225);
    click(30, 110); // Network in the second row of the wide grid.
    click(30, 80);
    const auto& components = doc.edit.object()->components;
    if (panel.adding() || components.size() != 1 || components[0].type != "NetworkIdentity")
        return fail("Cannot add from component group");
    panel.open();
    click(30, 110);
    click(30, 80); // Already attached.
    if (!panel.adding() || components.size() != 1) return fail("Duplicate component enabled");
    panel.search("hEaLtH");
    click(30, 80);
    if (components.size() != 2 || components[1].type != "Health") return fail("Search outside selected group");
    const auto attached = doc.revision();
    click(30, 12);
    click(240, 45); // Project.
    click(0, 0);
    if (fields != 1) return fail("Attached group did not filter fields");
    click(30, 12);
    click(30, 45); // All groups.
    click(0, 0);
    if (fields != 2 || attached != doc.revision() || components.front().type != "NetworkIdentity")
        return fail("Group navigation changed component order or history");
    api.describe = [](std::vector<ComponentSource>& out) {
        for (auto type : {"Anchor", "Bolt", "Gem", "Health", "Magic", "Quest", "Speed", "Wall", "Zone"})
            out.emplace_back().value.type = type;
    };
    panel.refresh(api, doc);
    panel.open();
    click(30, 80, 360, 340);
    click(225, 80, 360, 340); // M-R
    click(30, 110, 360, 340);
    ui.begin(nullptr);
    if (panel.adding() || doc.edit.object()->components.back().type != "Magic")
        return fail("Alphabet jump used an unfiltered catalogue index");

    // The same project can mix tagged and untagged types. The inspector
    // must use the module metadata, regardless of filenames or field names.
    api.describe = [](std::vector<ComponentSource>& out) {
        out.emplace_back().value = {"Lamp", {{"radius", 10}}};
        out.back().editorGroup = Authoring::componentGroup<group_check::Lamp>();
        out.emplace_back().value = {"Magic", {{"power", 1}}};
        out.back().editorGroup = Authoring::componentGroup<group_check::Spell>();
        out.emplace_back().value.type = "Legacy";
    };
    doc.edit.scene().append({"New", "Rectangle", 0, 0, 10, 10, "#ffffff"});
    doc.edit.select({1}, 1);
    panel.refresh(api, doc);
    panel.open();
    click(30, 80, 225);  // Project
    click(30, 170, 225); // Lighting, after All project, Other and Effects
    click(30, 12, 225);  // Back to Project
    click(30, 170, 225);
    click(30, 80, 225);
    auto& tagged = doc.edit.object()->components;
    if (panel.adding() || tagged.size() != 1 || tagged[0].type != "Lamp") return fail("Project subgroup navigation");
    panel.open();
    panel.search("eFfeCtS");
    click(30, 80);
    if (panel.adding() || tagged.size() != 2 || tagged[1].type != "Magic") return fail("Project group search");
    const auto head = doc.revision();
    click(30, 12);
    click(240, 45); // Effects, only project components attached
    click(0, 0);
    if (fields != 1) return fail("Project-only object lost subgroup filter");
    api.describe = [](std::vector<ComponentSource>& out) {
        out.emplace_back().value = {"Lamp", {{"radius", 10}}};
        out.back().editorGroup = "Lights";
        out.emplace_back().value = {"Magic", {{"power", 1}}};
        out.back().editorGroup = "Lights";
        out.emplace_back().value.type = "Legacy";
    };
    panel.refresh(api, doc);
    click(0, 0);
    if (fields != 2 || head != doc.revision()) return fail("Changing groups altered the scene or left a stale filter");
    panel.open();
    click(30, 80);
    click(240, 80); // Other
    click(30, 80);
    if (panel.adding() || tagged.size() != 3 || tagged[2].type != "Legacy") return fail("Untagged project component");
    const int lens = doc.edit.scene().append({"Lens", "Empty3D", 0, 0, 10, 10, "#ffffff"});
    doc.edit.select({lens}, lens);
    doc.edit.object()->components.emplace_back("Camera3D");
    click(350, 46);
    if (!doc.edit.object()->hasCamera()) return fail("Removed the only camera in the scene");
    doc.edit.scene().append({"Other", "Camera", 0, 0, 10, 10, "#ffffff"});
    click(350, 46);
    if (doc.edit.object()->hasCamera()) return fail("Camera stayed required after adding a second camera");
    return {};
}
}
