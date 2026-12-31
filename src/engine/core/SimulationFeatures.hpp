#pragma once

// A packed game knows which optional systems its scenes contain. The
// desktop SDK and editor must also accept components created at run time.
#if ALPHA_SCENE_ADAPTIVE_UPDATE || ALPHA_EDITOR || (!ALPHA_PS1 && !ALPHA_PACKED_GAME)
#define ALPHA_HAS_ADAPTIVE_UPDATE 1
#else
#define ALPHA_HAS_ADAPTIVE_UPDATE 0
#endif

// Movement tuning is opt-in even on desktop. The stock motor retains its
// original storage layout, hot path and network representation.
#if ALPHA_SCENE_CHARACTER_LOCOMOTION || ALPHA_EDITOR
#define ALPHA_HAS_CHARACTER_LOCOMOTION 1
#else
#define ALPHA_HAS_CHARACTER_LOCOMOTION 0
#endif

#if ALPHA_SCENE_CHARACTER_LOD || ALPHA_EDITOR || (!ALPHA_PS1 && !ALPHA_PACKED_GAME)
#define ALPHA_HAS_CHARACTER_LOD 1
#else
#define ALPHA_HAS_CHARACTER_LOD 0
#endif

// An explicit NavMesh passed to NpcSystem::step can carry an overlay even
// when the game has no serialized navigation components.
#if !ALPHA_PS1 || ALPHA_SCENE_DYNAMIC_NAVIGATION
#define ALPHA_HAS_DYNAMIC_NAVIGATION 1
#else
#define ALPHA_HAS_DYNAMIC_NAVIGATION 0
#endif
