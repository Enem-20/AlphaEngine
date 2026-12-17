// SPDX-License-Identifier: MIT
#pragma once

#include <expected>
#include <string>

template<class T> using ResourceResult = std::expected<T, std::string>;
using ResourceStatus = ResourceResult<void>;
