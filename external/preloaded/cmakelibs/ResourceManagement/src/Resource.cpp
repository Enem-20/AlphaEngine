// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sergey Zamaro
#include "Resource.hpp"

namespace ResourceManagementDetail {

Resource::Resource(std::shared_ptr<void> resource, std::type_index type, Saver saver)
    : _resource(std::move(resource)), _type(type), _saver(std::move(saver)) {}

Resource::Resource(std::shared_ptr<void> resource, std::type_index type, Saver saver, std::string_view name)
    : _resource(std::move(resource)), _type(type), _saver(std::move(saver)),
      _identity(std::in_place_type<std::string>, name) {}

const std::shared_ptr<void>& Resource::getResource() const noexcept {
    return _resource;
}

ResourceStatus Resource::save() const {
    if (_saver) return _saver(_resource.get());
    return {};
}

}
