#pragma once

#include <Alpha/Engine/Export.hpp>
#include <string_view>

namespace Alpha::Engine::detail {

[[nodiscard]] ALPHA_API bool registeredDocument(std::string_view suffix);

}
