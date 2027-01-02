#pragma once

#include "SceneComponents.hpp"
#include <Alpha/Engine/Levels/Geometry.hpp>
#if ALPHA_EDITOR
#include <Alpha/Engine/ObjectRef.hpp>
#endif

namespace Gameplay::Layout {
using namespace Alpha::Engine::Levels;
#if ALPHA_EDITOR
consteval Alpha::Engine::StaticObjectRef sceneObject(std::string_view scene, unsigned id) {
    return {scene, id};
}
#endif
}
