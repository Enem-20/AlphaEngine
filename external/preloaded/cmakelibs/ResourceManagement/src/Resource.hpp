// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Sergey Zamaro
#pragma once

#include "Resourceable.hpp"
#include "ResourceManagementEXPORT.hpp"
#include <typeindex>
#include <variant>

namespace ResourceManagementDetail {

class RESOURCE_MANAGEMENT_EXPORT Resource {
public:
    using Saver = std::function<ResourceStatus(void*)>;
    Resource(std::shared_ptr<void> resource, std::type_index type, Saver saver);
    Resource(std::shared_ptr<void> resource, std::type_index type, Saver saver, std::string_view name);
    const std::shared_ptr<void>& getResource() const noexcept;
    [[nodiscard]] ResourceStatus save() const;
    std::type_index type() const noexcept { return _type; }
    const Saver& saver() const noexcept { return _saver; }
    const std::string* name() const noexcept { return std::get_if<std::string>(&_identity); }
    Binding* binding() noexcept { return std::get_if<Binding>(&_identity); }
    const Binding* binding() const noexcept { return std::get_if<Binding>(&_identity); }
private:
    std::shared_ptr<void> _resource;
    std::type_index _type;
    Saver _saver;
    std::variant<Binding, std::string> _identity;
public:
    static std::weak_ptr<Binding> registration(const std::shared_ptr<Resource>& record) {
        return std::shared_ptr<Binding>(record, record->binding());
    }
};

}
