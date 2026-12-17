#pragma once

#include <Alpha/Contracts/Result.hpp>
#include <Alpha/Json/Json.hpp>

namespace Alpha::Engine::detail {

[[nodiscard]] Result<std::string> encodeCbor(const Json::Value& value);
[[nodiscard]] Result<Json::Value> decodeCbor(std::string_view bytes);

}
