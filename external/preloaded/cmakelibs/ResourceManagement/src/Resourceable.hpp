/**
 * @file   Resourceable.hpp
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Sergey Zamaro
 */

#pragma once

#include "ResourceManagementEXPORT.hpp"
#include "ResourceResult.hpp"
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

class RESOURCE_MANAGEMENT_EXPORT ResourceManager;

namespace ResourceManagementDetail {
struct Binding {
    std::weak_ptr<void> owner;
    std::uint64_t type{};
    bool (*contains)(const Binding&, std::uint64_t){};
    ResourceStatus (*rename)(const Binding&, std::uint64_t, std::string_view){};
};
}

constexpr auto fnv1a_32(const char* str, std::size_t len) -> std::uint32_t {
    constexpr std::uint32_t initialHash = 2166136261U;
    constexpr std::uint32_t salt = 16777619U;
    std::uint32_t hash = initialHash;
    for (std::size_t i = 0; i < len; ++i) {
        hash ^= static_cast<unsigned char>(str[i]);
        hash *= salt;
    }
    return hash;
}

constexpr auto fnv1a_64(const char* str, std::size_t len) noexcept -> std::uint64_t {
    constexpr std::uint64_t initialHash = 14695981039346656037ULL;
    constexpr std::uint64_t salt = 1099511628211ULL;
    std::uint64_t hash = initialHash;
    for (std::size_t i = 0; i < len; ++i) {
        hash ^= static_cast<unsigned char>(str[i]);
        hash *= salt;
    }
    return hash;
}

constexpr auto hash_string(std::string_view sv) noexcept {
    return fnv1a_64(sv.data(), sv.size());
}

class ResourceIdentity final {
    std::string name_, path_;
    friend class ::ResourceManager;
    mutable std::mutex _identityMutex;
    bool _registering = false;
    std::weak_ptr<::ResourceManagementDetail::Binding> _registration;
    auto& resourceName() { return name_; }
    auto activeBinding() const {
        auto binding = _registration.lock();
        if (binding && !binding->contains(*binding, hash_string(name_)))
            binding.reset();
        return binding;
    }
    ResourceStatus changeName(std::string name, const void* owner,
                              std::uint64_t expected) {
        std::lock_guard lock(_identityMutex);
        if (_registering) return std::unexpected("Resource registration in progress");
        const auto binding = activeBinding();
        if (owner && (!binding || owner != binding->owner.lock().get() ||
                      hash_string(name_) != expected))
            return std::unexpected("Resource registration changed");
        if (name_ == name) return {};
        if (binding) {
            auto status = binding->rename(*binding, hash_string(name_), name);
            if (!status) return status;
        }
        name_ = std::move(name);
        return {};
    }
public:
    [[nodiscard]] ResourceStatus setName(std::string name) {
        return changeName(std::move(name), nullptr, 0);
    }
    std::string getName() const {
        std::lock_guard lock(_identityMutex); return name_;
    }
    std::uint64_t getNameHash() const {
        std::lock_guard lock(_identityMutex); return hash_string(name_);
    }
    void setPath(std::string path) {
        std::lock_guard lock(_identityMutex); path_ = std::move(path);
    }
    std::string getPath() const {
        std::lock_guard lock(_identityMutex); return path_;
    }
};

template<class T>
concept is_resourceable = requires(T& obj) {
    { obj.identity } -> std::same_as<ResourceIdentity&>;
};
