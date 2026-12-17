/**
 * @file   ResourceManager.cpp
 * @brief  Source for ResourceManager API.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Sergey Zamaro
 */
#include "ResourceManager.hpp"
#include "Registry.hpp"

#include <atomic>
#include <fstream>
#include <limits>

namespace fs = std::filesystem;
using ResourceManagementDetail::Resource;
using ResourceManagementDetail::Registry;
using ResourceManagementDetail::Binding;

namespace {
struct Stamp {
    fs::file_time_type modified;
    std::uintmax_t size;
    bool operator==(const Stamp&) const = default;
};

ResourceResult<Stamp> stamp(const fs::path& path) {
    std::error_code ec;
    if (!fs::is_regular_file(path, ec)) return std::unexpected("Expected a regular resource file");
    auto modified = fs::last_write_time(path, ec);
    if (ec) return std::unexpected("Cannot read resource timestamp: " + ec.message());
    auto size = fs::file_size(path, ec);
    if (ec) return std::unexpected("Cannot read resource size: " + ec.message());
    return Stamp{modified, size};
}

ResourceStatus readBytes(const fs::path& path, std::byte* data, std::size_t size) {
    std::ifstream input(path, std::ios::binary);
    if (!input) return std::unexpected("Cannot open resource");
    if (size && !input.read(reinterpret_cast<char*>(data), static_cast<std::streamsize>(size)))
        return std::unexpected("Incomplete resource read");
    return {};
}

std::string_view fileKey(const fs::path& path) noexcept {
    const auto& name = path.native();
    return {reinterpret_cast<const char*>(name.data()), name.size() * sizeof(fs::path::value_type)};
}

using Snapshot = ResourceManager::Snapshot;
using FileResult = ResourceResult<std::shared_ptr<const Snapshot>>;

struct FileResource {
    static constexpr auto typeHash = hash_string("FileResource");
    const std::string name;
    const Stamp file;
    std::atomic_uint ready{};
    FileResult result{};

    FileResource(std::string_view key, Stamp before) : name(key), file(before) {}

    FileResult load(const ResourceMemory& memory, const fs::path& path, ResourceManager::Version next, void* context,
                    std::atomic_uint64_t& sequence) const {
        if (file.size > std::numeric_limits<std::streamsize>::max() || file.size > SIZE_MAX)
            return std::unexpected("Resource is too large");
        auto bytes = memory.allocate(static_cast<std::size_t>(file.size), alignof(std::byte));
        if (!bytes) return std::unexpected(std::move(bytes).error());
        if (auto status = readBytes(path, bytes->data(), bytes->size()); !status)
            return std::unexpected(std::move(status).error());
        auto after = stamp(path);
        if (!after || file != *after) return std::unexpected("Resource changed during read");
        const auto version = next ? next(context) : ++sequence;
        if (!version) return std::unexpected("Invalid resource version");
        return std::make_shared<Snapshot>(std::move(*bytes), version);
    }
};

const FileResource* asFile(const Resource* record, std::string_view name) {
    if (record->type() != typeid(FileResource)) return nullptr;
    auto* entry = static_cast<FileResource*>(record->getResource().get());
    return entry->name == name ? entry : nullptr;
}
}

class ResourceManager::Impl {
public:
    explicit Impl(ResourceMemory allocator) : memory(std::move(allocator)) {}
    const ResourceMemory memory;
    Registry registry;
    std::atomic_uint64_t sequence{};

    static ResourceStatus check(const Resource* record, std::type_index identity, const Name& name) {
        if (!record) return std::unexpected("Unknown resource");
        if (record->type() != identity) return std::unexpected("Resource type hash collision");
        if (name.text && (!record->name() || *record->name() != *name.text))
            return std::unexpected("Resource name hash collision");
        return {};
    }

    static Registry::Record prepare(const std::shared_ptr<Impl>& managerImpl, std::shared_ptr<void> value,
        std::uint64_t type, std::type_index identity, Saver saver);
};

Registry::Record ResourceManager::Impl::prepare(const std::shared_ptr<Impl>& managerImpl,
    std::shared_ptr<void> value, std::uint64_t type, std::type_index identity, Saver saver) {
    auto record = std::make_shared<Resource>(std::move(value), identity, std::move(saver));
    auto& link = *record->binding();
    link.owner = managerImpl;
    link.type = type;
    link.contains = [](const Binding& binding, std::uint64_t hash) {
        auto manager = std::static_pointer_cast<Impl>(binding.owner.lock());
        return manager && manager->registry.read({binding.type, hash}, [&](const Resource* item) {
            return item && item->binding() == &binding;
        });
    };
    link.rename = [](const Binding& binding, std::uint64_t oldHash,
                                std::string_view newName) -> ResourceStatus {
        if (newName.empty()) return std::unexpected("A resource needs a name");
        auto manager = std::static_pointer_cast<Impl>(binding.owner.lock());
        if (!manager) return std::unexpected("Resource was removed");
        const Registry::Key from{binding.type, oldHash};
        auto original = manager->registry.get(from);
        if (!original || original->binding() != &binding) return std::unexpected("Resource was removed");
        return manager->registry.rename(from, {binding.type, hash_string(newName)}, original, original);
    };
    return record;
}

ResourceManager::ResourceManager() : ResourceManager(ResourceMemory{}) {}
ResourceManager::ResourceManager(ResourceMemory memory) : _impl(std::make_shared<Impl>(std::move(memory))) {}
const ResourceMemory& ResourceManager::memory() const noexcept { return _impl->memory; }
ResourceManager::~ResourceManager() { unloadResources(); }

ResourceManager* ResourceManager::getInstance() {
    static ResourceManager instance;
    return &instance;
}

void ResourceManager::unloadResources() { _impl->registry.clear(); }

ResourceStatus ResourceManager::saveAllResources() const {
    for (const auto& record : _impl->registry.records())
        if (auto result = record->save(); !result) return result;
    return {};
}

void ResourceManager::selectNamed(std::span<NamedQuery> queries) const {
    for (auto& query : queries) {
        query.object.reset();
        query.name.clear();
        query.ambiguous = query.wrongType = false;
    }
    _impl->registry.inspectRecords([&](const Registry::Record& record) {
        const auto* name = record->name();
        if (!name) return;
        for (auto& query : queries) {
            if (!query.binding.empty() && *name != query.binding) continue;
            if (query.type != record->type()) {
                if (!query.binding.empty()) query.wrongType = true;
                continue;
            }
            if (query.identity && query.identity != record->getResource().get()) continue;
            if (query.object && query.name == query.preferred) continue;
            if (query.object && *name != query.preferred) {
                query.ambiguous = true;
                continue;
            }
            query.ambiguous = false;
            query.name = *name;
            query.object = record->getResource();
        }
    });
}

ResourceStatus ResourceManager::addNamed(std::shared_ptr<void> value, std::uint64_t type,
                                         std::type_index identity, std::string_view name, Saver saver) {
    if (!value) return std::unexpected("Null resource");
    if (!value.use_count()) return std::unexpected("Resource has no owner");
    if (name.empty()) return std::unexpected("A resource needs a name");
    auto record = std::make_shared<Resource>(std::move(value), identity, std::move(saver), name);
    if (!_impl->registry.replace({type, hash_string(name)}, {}, record))
        return std::unexpected("Duplicate resource name or hash collision");
    return {};
}

ResourceStatus ResourceManager::renameNamed(std::uint64_t type, std::type_index identity,
                                            Name from, std::string_view to) {
    if (to.empty()) return std::unexpected("A resource needs a name");
    const Registry::Key key{type, from.hash};
    auto record = _impl->registry.get(key);
    if (auto check = Impl::check(record.get(), identity, from); !check) return check;
    if (!record->name()) return std::unexpected("Expected a named resource");
    if (*record->name() == to) return {};
    auto next = std::make_shared<Resource>(record->getResource(), identity, record->saver(), to);
    return _impl->registry.rename(key, {type, hash_string(to)}, record, next);
}

ResourceStatus ResourceManager::setSaver(std::uint64_t type, std::type_index identity, Name name, Saver saver) {
    const Registry::Key key{type, name.hash};
    auto record = _impl->registry.get(key);
    if (auto check = Impl::check(record.get(), identity, name); !check) return check;
    if (!record->name()) return std::unexpected("Expected a named resource");
    auto next = std::make_shared<Resource>(record->getResource(), identity, std::move(saver), *record->name());
    if (!_impl->registry.replace(key, record, next)) return std::unexpected("Resource registration changed");
    return {};
}

ResourceResult<ResourceManager::Registration> ResourceManager::addResourcePrivate(
    std::shared_ptr<void> value, std::uint64_t type, std::type_index identity,
    const std::string& name, Saver saver) {
    if (name.empty()) return std::unexpected("A resource needs a name");
    auto record = Impl::prepare(_impl, std::move(value), type, identity, std::move(saver));
    if (!_impl->registry.replace({type, hash_string(name)}, {}, record))
        return std::unexpected("Duplicate resource name or hash collision");
    return Resource::registration(record);
}

ResourceStatus ResourceManager::addResourcesPrivate(std::span<Addition> entries,
    std::uint64_t type, std::type_index identity, Saver saver) {
    Registry::Batch batch;
    for (auto& entry : entries) {
        auto record = Impl::prepare(_impl, std::move(entry.value), type, identity, saver);
        entry.registration = Resource::registration(record);
        if (!batch.append({type, entry.name}, std::move(record)))
            return std::unexpected("Duplicate resource name or hash collision");
    }
    if (!_impl->registry.insert(batch))
        return std::unexpected("Duplicate resource name or hash collision");
    return {};
}

ResourceStatus ResourceManager::removeResourcePrivate(std::uint64_t type, std::type_index identity,
                                                       std::uint64_t hash) {
    return removeResourcePrivate(type, identity, Name{hash});
}

ResourceResult<std::shared_ptr<void>> ResourceManager::getResourcePrivate(
    std::uint64_t type, std::type_index identity, std::uint64_t hash) const {
    return getResourcePrivate(type, identity, Name{hash});
}

ResourceStatus ResourceManager::removeResourcePrivate(std::uint64_t type, std::type_index identity,
                                                       Name name) {
    const Registry::Key key{type, name.hash};
    for (;;) {
        auto record = _impl->registry.get(key);
        if (auto check = Impl::check(record.get(), identity, name); !check) return check;
        if (_impl->registry.replace(key, record, {})) return {};
    }
}

ResourceResult<std::shared_ptr<void>> ResourceManager::getResourcePrivate(
    std::uint64_t type, std::type_index identity, Name name) const {
    return _impl->registry.read({type, name.hash}, [identity, &name](const Resource* record)
        -> ResourceResult<std::shared_ptr<void>> {
        if (auto check = Impl::check(record, identity, name); !check)
            return std::unexpected(std::move(check).error());
        return record->getResource();
    });
}

ResourceResult<std::vector<std::byte>> ResourceManager::loadResourcePrivate(const fs::path& path) {
    auto file = stamp(path);
    if (!file) return std::unexpected(std::move(file).error());
    std::vector<std::byte> data;
    if (file->size > std::numeric_limits<std::streamsize>::max() || file->size > data.max_size())
        return std::unexpected("Resource is too large");
    data.resize(static_cast<std::size_t>(file->size));
    if (auto status = readBytes(path, data.data(), data.size()); !status)
        return std::unexpected(std::move(status).error());
    return data;
}

ResourceStatus ResourceManager::saveResourcePrivate(const std::vector<std::byte>& data, const fs::path& path) {
    if (data.size() > static_cast<std::size_t>(std::numeric_limits<std::streamsize>::max()))
        return std::unexpected("Resource is too large");
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) return std::unexpected("Cannot open resource for writing");
    if (!data.empty())
        output.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    output.close();
    if (!output) return std::unexpected("Incomplete resource write");
    return {};
}

FileResult ResourceManager::cachedFile(const fs::path& path) const {
    const auto name = fileKey(path);
    return _impl->registry.read({FileResource::typeHash, hash_string(name)}, [&](const Resource* record)
        -> FileResult {
        if (!record) return std::unexpected("File not cached");
        const auto* entry = asFile(record, name);
        if (!entry) return std::unexpected("File name or type hash collision");
        if (!entry->ready.load(std::memory_order_acquire)) return std::unexpected("File load in progress");
        return entry->result;
    });
}

FileResult ResourceManager::readFile(const fs::path& path, Version nextVersion, void* context) {
    return readFileImpl(path, nextVersion, context, path, true);
}

FileResult ResourceManager::readFileOnce(const fs::path& path, Version nextVersion, void* context,
                                         const fs::path& logicalPath) {
    return readFileImpl(path, nextVersion, context, logicalPath.empty() ? path : logicalPath, false);
}

FileResult ResourceManager::readFileImpl(const fs::path& path, Version nextVersion, void* context,
                                         const fs::path& cacheKey, bool refresh) {
    if (path.empty()) return std::unexpected("Empty resource path");
    const auto name = fileKey(cacheKey);
    const Registry::Key key{FileResource::typeHash, hash_string(name)};
    for (;;) {
        auto current = _impl->registry.get(key);
        auto* entry = current ? asFile(current.get(), name) : nullptr;
        if (current && !entry) return std::unexpected("File name or type hash collision");
        if (entry && !entry->ready.load(std::memory_order_acquire)) {
            do {
                entry->ready.wait(0, std::memory_order_relaxed);
            } while (!entry->ready.load(std::memory_order_acquire));
            return entry->result;
        }
        if (entry && !refresh) return entry->result;
        auto before = stamp(path);
        if (!before) return std::unexpected(std::move(before).error());
        if (entry && entry->file == *before) return entry->result;

        auto pending = std::make_shared<FileResource>(name, *before);
        auto record = std::make_shared<Resource>(pending, typeid(FileResource), Saver{});
        if (!_impl->registry.replace(key, current, record)) continue;
        current.reset();
        pending->result = pending->load(memory(), path, nextVersion, context, _impl->sequence);
        if (!pending->result) _impl->registry.replace(key, record, {});
        pending->ready.store(1, std::memory_order_release);
        pending->ready.notify_all();
        return pending->result;
    }
}

ResourceStatus ResourceManager::invalidateFile(const fs::path& path) {
    if (path.empty()) return std::unexpected("Empty resource path");
    const auto name = fileKey(path);
    const Registry::Key key{FileResource::typeHash, hash_string(name)};
    for (;;) {
        auto record = _impl->registry.get(key);
        if (!record) return {};
        if (!asFile(record.get(), name)) return std::unexpected("File name or type hash collision");
        if (_impl->registry.replace(key, record, {})) return {};
    }
}
