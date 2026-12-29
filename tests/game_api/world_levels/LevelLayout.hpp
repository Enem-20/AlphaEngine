#pragma once
#include <Alpha/Engine/Levels/Geometry.hpp>

namespace Gameplay::Layout {
using namespace Alpha::Engine::Levels;
inline constexpr unsigned capacity = 2, count = 2;
inline constexpr Component portUi[]{{"UI/port.json"}, {"UI/info.json"}};
inline constexpr Component hillUi[]{{"UI/hill.json"}};
inline constexpr Placement port[]{
    {.name="Guide", .role=Role::Empty2D, .components=portUi, .componentCount=2},
    {.name="Lantern", .role=Role::Empty2D, .parent=0}
};
inline constexpr Placement hill[]{{.name="Tower", .role=Role::Empty2D, .components=hillUi, .componentCount=1}};
inline constexpr unsigned portIds[]{8, 10}, hillIds[]{12};
inline constexpr Level levels[count]{
    {.name="Port", .objects=port, .count=2, .sourceIds=portIds},
    {.name="Hill", .objects=hill, .count=1, .sourceIds=hillIds}
};
struct ScreenSource { const char* name; const char* source; };
// Mutable to simulate a layout change while an old save exists.
inline ScreenSource screenSources[]{
    {"UI/port.json", R"({"type":"Canvas","screen":"port"})"},
    {"UI/info.json", R"({"type":"Canvas","screen":"info"})"},
    {"UI/hill.json", R"({"type":"Canvas","screen":"hill","children":[{"type":"Label","id":"title"}]})"}
};
}
