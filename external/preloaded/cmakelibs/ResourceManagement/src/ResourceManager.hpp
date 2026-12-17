/**
 * @file   ResourceManager.hpp
 * @brief  Header for ResourceManager API.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Sergey Zamaro
 */
#pragma once

#include "ResourceMemory.hpp"
#include "Resourceable.hpp"
#include "ResourceManagementEXPORT.hpp"
#include <filesystem>
#include <optional>
#include <span>
#include <typeindex>

template<class T> struct ResourceCodec;

template<class T>
concept plain_resource = std::is_object_v<T> && !std::is_array_v<T> &&
    std::same_as<T, std::remove_cv_t<T>> && !is_resourceable<T>;

template<class T>
concept writable_resource = plain_resource<T> &&
    requires(const T& value, const std::filesystem::path& path) {
        { ResourceCodec<T>::save(value, path) } -> std::same_as<ResourceStatus>;
    };

template<class T>
concept shared_resource_decoder = plain_resource<T> && requires(const std::filesystem::path& path) {
    { ResourceCodec<T>::loadShared(path) } -> std::same_as<ResourceResult<std::shared_ptr<T>>>;
};

template<class T>
concept readable_resource = shared_resource_decoder<T> ||
    (plain_resource<T> && requires(const std::filesystem::path& path) {
        { ResourceCodec<T>::load(path) } -> std::same_as<ResourceResult<T>>;
    });

namespace ResourceManagementDetail {

template<class T, class... Path>
concept NamedInput = plain_resource<T> && (sizeof...(Path) == 0 ||
    (sizeof...(Path) == 1 && (std::convertible_to<Path, std::filesystem::path> && ...) && writable_resource<T>));

template<class T> inline constexpr bool directValue =
    !std::is_pointer_v<T> && !std::is_member_pointer_v<T> && !std::is_null_pointer_v<T>;
template<class T> inline constexpr bool directValue<std::shared_ptr<T>> = false;
template<class T, class D> inline constexpr bool directValue<std::unique_ptr<T, D>> = false;
template<class T> inline constexpr bool directValue<std::weak_ptr<T>> = false;
template<class T> inline constexpr bool directValue<std::reference_wrapper<T>> = false;

template<class T>
concept SnapshotCodec = requires(const T& source) {
    { ResourceCodec<T>::snapshot(source) } -> std::same_as<ResourceResult<std::shared_ptr<T>>>;
};

template<class T, class... Path>
concept ValueInput = directValue<std::remove_cvref_t<T>> && !std::is_volatile_v<std::remove_reference_t<T>> &&
    NamedInput<std::remove_cvref_t<T>, Path...> &&
    (SnapshotCodec<std::remove_cvref_t<T>> || std::constructible_from<std::remove_cvref_t<T>, T>);

}

class RESOURCE_MANAGEMENT_EXPORT ResourceManager {
    class Impl;
    std::shared_ptr<Impl> _impl;
    using Saver = std::function<ResourceStatus(void*)>;
    using Registration = std::weak_ptr<ResourceManagementDetail::Binding>;
    struct Addition {
        std::shared_ptr<void> value;
        std::uint64_t name;
        Registration registration;
    };

    struct Name {
        std::uint64_t hash;
        std::optional<std::string_view> text;
        Name(std::uint64_t id) : hash(id) {}
        template<class S> requires std::convertible_to<const S&, std::string_view>
        Name(const S& value) : hash(hash_string(value)), text(std::string_view(value)) {}
    };
    template<class T> using Key = std::conditional_t<is_resourceable<T>, std::uint64_t, Name>;

    template<class T> static std::uint64_t typeKey() noexcept {
        static const auto key = typeid(T).hash_code();
        return key;
    }

    template<writable_resource T>
    static Saver pathSaver(std::filesystem::path path) {
        return [path = std::move(path)](void* object) {
            return ResourceCodec<T>::save(*static_cast<const T*>(object), path);
        };
    }

    template<class T>
    static Saver defaultSaver() {
        if constexpr (requires(const T& value) { value.serialize(); }) {
            return [](void* p) {
                const auto& obj = *static_cast<T*>(p);
                return saveResource(obj, std::filesystem::path(obj.identity.getPath()));
            };
        } else return {};
    }

public:
    ResourceManager();
    explicit ResourceManager(ResourceMemory memory);
    [[nodiscard]] const ResourceMemory& memory() const noexcept;
    ~ResourceManager();
    ResourceManager(const ResourceManager&) = delete;
    ResourceManager& operator=(const ResourceManager&) = delete;

    static ResourceManager* getInstance();

    template<plain_resource T, class... Args> requires std::constructible_from<T, Args...>
    [[nodiscard]] ResourceResult<std::shared_ptr<T>> create(std::string_view name, Args&&... args) {
        auto resource = memory().makeShared<T>(std::forward<Args>(args)...);
        if (!resource) return resource;
        if (auto status = addResource(name, *resource); !status)
            return std::unexpected(std::move(status).error());
        return resource;
    }

    template<plain_resource T>
    [[nodiscard]] ResourceStatus addResource(std::string_view name, std::shared_ptr<T> resource) {
        return addNamed(std::move(resource), typeKey<T>(), typeid(T), name, {});
    }

    template<writable_resource T>
    [[nodiscard]] ResourceStatus addResource(std::string_view name, std::shared_ptr<T> resource,
                                             std::filesystem::path path) {
        if (path.empty()) return std::unexpected("Empty resource path");
        return addNamed(std::move(resource), typeKey<T>(), typeid(T), name, pathSaver<T>(std::move(path)));
    }

    template<plain_resource T, class Save>
        requires std::same_as<std::invoke_result_t<Save&, const T&>, ResourceStatus>
    [[nodiscard]] ResourceStatus addWithSaver(std::string_view name, std::shared_ptr<T> resource, Save save) {
        return addNamed(std::move(resource), typeKey<T>(), typeid(T), name,
            [fn = std::move(save)](void* object) mutable {
                return std::invoke(fn, *static_cast<const T*>(object));
            });
    }

    struct NamedQuery {
        std::type_index type;
        std::string preferred;
        std::string_view binding;
        const void* identity;
        std::string name{};
        std::shared_ptr<void> object{};
        bool ambiguous{}, wrongType{};
    };
    void selectNamed(std::span<NamedQuery> queries) const;

    template<class T, class... Path> requires ResourceManagementDetail::ValueInput<T, Path...>
    [[nodiscard]] ResourceStatus addResource(std::string_view name, T&& value, Path&&... path) {
        using U = std::remove_cvref_t<T>;
        if constexpr (ResourceManagementDetail::SnapshotCodec<U>) {
            auto owned = ResourceCodec<U>::snapshot(std::as_const(value));
            if (!owned) return std::unexpected(std::move(owned).error());
            return addResource(name, std::move(*owned), std::forward<Path>(path)...);
        } else {
            auto owned = memory().makeShared<U>(std::forward<T>(value));
            if (!owned) return std::unexpected(std::move(owned).error());
            return addResource(name, std::move(*owned), std::forward<Path>(path)...);
        }
    }

    template<class T, class D, class... Path>
        requires ResourceManagementDetail::NamedInput<T, Path...> &&
                 std::constructible_from<std::shared_ptr<T>, std::unique_ptr<T, D>>
    [[nodiscard]] ResourceStatus addResource(std::string_view name, std::unique_ptr<T, D>&& resource,
                                             Path&&... path) {
        return addResource(name, std::shared_ptr<T>(std::move(resource)), std::forward<Path>(path)...);
    }

    template<class T, class... Path> requires ResourceManagementDetail::NamedInput<T, Path...>
    [[nodiscard]] ResourceStatus addResource(std::string_view name, const std::weak_ptr<T>& resource,
                                             Path&&... path) {
        auto owned = resource.lock();
        if (!owned) return std::unexpected("Expired resource");
        return addResource(name, std::move(owned), std::forward<Path>(path)...);
    }

    template<class T, class... Path> requires ResourceManagementDetail::ValueInput<const T&, Path...>
    [[nodiscard]] ResourceStatus addSnapshot(std::string_view name, const T* const& source, Path&&... path) {
        if (!source) return std::unexpected("Null snapshot source");
        return addResource(name, *source, std::forward<Path>(path)...);
    }

    template<class T, class... Path> requires ResourceManagementDetail::ValueInput<const T&, Path...>
    [[nodiscard]] ResourceStatus addSnapshot(std::string_view name, std::reference_wrapper<T> source,
                                             Path&&... path) {
        return addSnapshot(name, std::addressof(source.get()), std::forward<Path>(path)...);
    }

    template<writable_resource T>
    [[nodiscard]] ResourceStatus setResourcePath(Name name, std::filesystem::path path) {
        if (path.empty()) return std::unexpected("Empty resource path");
        return setSaver(typeKey<T>(), typeid(T), name, pathSaver<T>(std::move(path)));
    }

    template<is_resourceable T>
    [[nodiscard]] ResourceStatus addResource(std::shared_ptr<T> resource,
        std::type_identity_t<std::function<ResourceStatus(T&)>> saver = {}) {
        if (!resource) return std::unexpected("Null resource");
        Saver save;
        if (saver) {
            save = [fn = std::move(saver)](void* p) { return fn(*static_cast<T*>(p)); };
        } else save = defaultSaver<T>();
        std::lock_guard lock(resource->identity._identityMutex);
        if (resource->identity._registering) return std::unexpected("Resource registration in progress");
        if (resource->identity.activeBinding()) return std::unexpected("Resource already managed");
        auto registration = addResourcePrivate(resource, typeKey<T>(), typeid(T),
                                               resource->identity.resourceName(), std::move(save));
        if (!registration) return std::unexpected(std::move(registration).error());
        resource->identity._registration = std::move(*registration);
        return {};
    }

    template<is_resourceable T>
    [[nodiscard]] ResourceStatus addResources(std::span<const std::shared_ptr<T>> resources) {
        if (resources.empty()) return {};
        if (resources.size() == 1) return addResource(resources.front());
        std::vector<Addition> entries;
        entries.reserve(resources.size());
        const auto reserve = [&](const std::shared_ptr<T>& resource) -> ResourceStatus {
            if (!resource) return std::unexpected("Null resource");
            std::lock_guard lock(resource->identity._identityMutex);
            if (resource->identity._registering) return std::unexpected("Resource registration in progress");
            if (resource->identity.activeBinding()) return std::unexpected("Resource already managed");
            const auto& name = resource->identity.resourceName();
            if (name.empty()) return std::unexpected("A resource needs a name");
            entries.push_back({resource, hash_string(name), {}});
            resource->identity._registering = true;
            return {};
        };
        ResourceStatus result;
        for (const auto& resource : resources)
            if (!(result = reserve(resource))) break;
        if (result) result = addResourcesPrivate(entries, typeKey<T>(), typeid(T), defaultSaver<T>());

        for (std::size_t i = 0; i < entries.size(); ++i) {
            std::lock_guard lock(resources[i]->identity._identityMutex);
            if (result) resources[i]->identity._registration = std::move(entries[i].registration);
            resources[i]->identity._registering = false;
        }
        return result;
    }

    template<class T> requires (plain_resource<T> || is_resourceable<T>)
    [[nodiscard]] ResourceStatus removeResource(Key<T> name) {
        return removeResourcePrivate(typeKey<T>(), typeid(T), name);
    }

    template<class T> requires (plain_resource<T> || is_resourceable<T>)
    [[nodiscard]] ResourceResult<std::shared_ptr<T>> getResource(Key<T> name) const {
        auto data = getResourcePrivate(typeKey<T>(), typeid(T), name);
        if (!data) return std::unexpected(std::move(data).error());
        return std::static_pointer_cast<T>(std::move(*data));
    }

    template<plain_resource T>
    [[nodiscard]] ResourceStatus renameResource(Name oldName, std::string_view newName) {
        return renameNamed(typeKey<T>(), typeid(T), oldName, newName);
    }

    template<is_resourceable T>
    [[nodiscard]] ResourceStatus renameResource(std::uint64_t oldHash, std::string newName) {
        auto current = getResource<T>(oldHash);
        if (!current) return std::unexpected(std::move(current).error());
        return (*current)->identity.changeName(std::move(newName), _impl.get(), oldHash);
    }

    template<readable_resource T>
    [[nodiscard]] static ResourceResult<std::shared_ptr<T>> loadResource(const std::filesystem::path& path) {
        if constexpr (shared_resource_decoder<T>) {
            auto result = ResourceCodec<T>::loadShared(path);
            if (result && !*result) return std::unexpected("Null decoded resource");
            if (result && !result->use_count()) return std::unexpected("Decoded resource has no owner");
            return result;
        } else {
            auto value = ResourceCodec<T>::load(path);
            if (!value) return std::unexpected(std::move(value).error());
            return std::make_shared<T>(std::move(*value));
        }
    }

    template<writable_resource T>
    [[nodiscard]] static ResourceStatus saveResource(const T& value, const std::filesystem::path& path) {
        return ResourceCodec<T>::save(value, path);
    }

    template<is_resourceable T>
    [[nodiscard]] static ResourceResult<std::shared_ptr<T>> loadResource(const std::filesystem::path& path) {
        auto bytes = loadResourcePrivate(path);
        if (!bytes) return std::unexpected(std::move(bytes).error());
        auto decoded = T::deserialize(*bytes);
        if constexpr (std::is_pointer_v<decltype(decoded)>) {
            if (!decoded) return std::unexpected("Could not deserialize resource");
            return std::shared_ptr<T>(decoded);
        } else {
            if (!decoded) return std::unexpected(std::move(decoded).error());
            if (!*decoded) return std::unexpected("Null decoded resource");
            return std::shared_ptr<T>(std::move(*decoded));
        }
    }

    template<is_resourceable T>
    [[nodiscard]] static ResourceStatus saveResource(const T& resource, const std::filesystem::path& path) {
        auto data = resource.serialize();
        if constexpr (std::same_as<decltype(data), std::vector<std::byte>>) {
            return saveResourcePrivate(data, path);
        } else {
            if (!data) return std::unexpected(std::move(data).error());
            return saveResourcePrivate(*data, path);
        }
    }

    [[nodiscard]] ResourceStatus saveAllResources() const;
    void unloadResources();

    struct Snapshot {
    private:
        ResourceBlock storage;
    public:
        const std::string_view bytes;
        const std::uint64_t version;
        Snapshot(ResourceBlock block, std::uint64_t id) noexcept
            : storage(std::move(block)),
              bytes(storage.size() ? reinterpret_cast<const char*>(storage.data()) : "", storage.size()),
              version(id) {}
        Snapshot(const Snapshot&) = delete;
    };
    using Version = std::uint64_t (*)(void*) noexcept;
    [[nodiscard]] ResourceResult<std::shared_ptr<const Snapshot>> readFile(
        const std::filesystem::path& path, Version nextVersion = nullptr, void* context = nullptr);
    [[nodiscard]] ResourceResult<std::shared_ptr<const Snapshot>> readFileOnce(
        const std::filesystem::path& path, Version nextVersion = nullptr, void* context = nullptr,
        const std::filesystem::path& logicalPath = {});
    [[nodiscard]] ResourceResult<std::shared_ptr<const Snapshot>> cachedFile(
        const std::filesystem::path& path) const;
    [[nodiscard]] ResourceStatus invalidateFile(const std::filesystem::path& path);

private:
    [[nodiscard]] ResourceResult<std::shared_ptr<const Snapshot>> readFileImpl(
        const std::filesystem::path& path, Version, void*, const std::filesystem::path& key, bool refresh);
    [[nodiscard]] ResourceStatus addNamed(std::shared_ptr<void>, std::uint64_t, std::type_index,
                                         std::string_view, Saver);
    [[nodiscard]] ResourceStatus renameNamed(std::uint64_t, std::type_index, Name, std::string_view);
    [[nodiscard]] ResourceStatus setSaver(std::uint64_t, std::type_index, Name, Saver);
    [[nodiscard]] ResourceResult<Registration> addResourcePrivate(std::shared_ptr<void>, std::uint64_t,
        std::type_index, const std::string&, Saver);
    [[nodiscard]] ResourceStatus addResourcesPrivate(std::span<Addition>, std::uint64_t, std::type_index, Saver);
    [[nodiscard]] ResourceStatus removeResourcePrivate(std::uint64_t, std::type_index, std::uint64_t);
    [[nodiscard]] ResourceResult<std::shared_ptr<void>> getResourcePrivate(
        std::uint64_t, std::type_index, std::uint64_t) const;
    [[nodiscard]] ResourceStatus removeResourcePrivate(std::uint64_t, std::type_index, Name);
    [[nodiscard]] ResourceResult<std::shared_ptr<void>> getResourcePrivate(
        std::uint64_t, std::type_index, Name) const;
    [[nodiscard]] static ResourceResult<std::vector<std::byte>> loadResourcePrivate(const std::filesystem::path&);
    [[nodiscard]] static ResourceStatus saveResourcePrivate(
        const std::vector<std::byte>&, const std::filesystem::path&);
};
