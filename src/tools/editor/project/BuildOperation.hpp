#pragma once
#include <string_view>

namespace Editor {
enum class BuildOperation { Build, Clean, Rebuild, Reconfigure };

constexpr std::string_view buildTitle(BuildOperation operation) {
    switch (operation) {
    case BuildOperation::Build: return "Build Game";
    case BuildOperation::Clean: return "Clean";
    case BuildOperation::Rebuild: return "Rebuild";
    case BuildOperation::Reconfigure: return "Reset CMake";
    }
    return {};
}
}
