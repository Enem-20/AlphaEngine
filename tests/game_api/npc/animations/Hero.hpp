// AlphaEngine character v1
#pragma once
#include <Alpha/Engine/AnimationActor.hpp>

namespace GameAnimations::Rig_Hero {
using namespace Alpha::Engine::Animation;
inline constexpr Rig::Bone bones[]{{"Root", -1, {}}};
inline constexpr Key keys[]{{0, 0, Curve::Linear}, {1, 2}};
inline constexpr Rig::Track stride[]{{0, Channel::X, keys}};
inline constexpr Rig::Clip clips[]{{"Idle", 1, true, {}}, {"Walk", 1, true, stride}};
inline constexpr Rig rig{.spatial=true, .bones=bones, .clips=clips, .motionRoot=0};
inline constexpr Character actor{"Hero", rig, {}};
}
