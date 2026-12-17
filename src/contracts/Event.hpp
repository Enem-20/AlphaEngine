#pragma once

#include <cstdint>

namespace Alpha::Engine {
enum class Event : std::uint32_t { Awake, OnEnable, Start, Update, OnDisable, OnDestroy };
}
