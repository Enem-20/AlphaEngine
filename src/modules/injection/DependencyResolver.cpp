#include <Alpha/Resolver/DependencyResolver.hpp>

#include <fstream>
#include <iterator>

namespace Alpha {
    std::expected<void, std::string> DependencyResolver::addResource(
        std::type_index type, const void* address, bool isConst,
        std::shared_ptr<const void> owner, std::string name) {
        for (const auto& resource : _resources) {
            if (!name.empty() && resource.name == name)
                return std::unexpected("Resource name is already registered: " + name);
            if (resource.type == type && resource.address == address)
                return std::unexpected("Resource is already registered for this type");
        }
        _resources.push_back({type, address, isConst, std::move(owner), std::move(name)});
        retryDeferred();
        return {};
    }

    void DependencyResolver::removeResource(std::type_index type, const void* address) {
        cancelDeferredAt(address);
        std::erase_if(_resources, [&](const Resource& resource) {
            return resource.type == type && resource.address == address;
        });
        for (auto& pending : _pending) {
            std::vector<std::string> removedPaths;
            for (const auto& [path, resolvedAddress] : pending.state->resolvedPaths) {
                if (resolvedAddress == address) removedPaths.push_back(path);
            }
            std::erase_if(pending.state->resolvedPaths, [&](const auto& entry) {
                return std::ranges::any_of(removedPaths, [&](const std::string& path) {
                    return entry.first == path || (entry.first.size() > path.size() &&
                        entry.first.starts_with(path) && entry.first[path.size()] == '.');
                });
            });
        }
        retryDeferred();
    }

    void DependencyResolver::cancelDeferredAt(const void* address) {
        std::erase_if(_pending, [address](const Pending& pending) { return pending.object == address; });
    }

    void DependencyResolver::invalidateDeferred(std::string_view owner, std::string_view path) {
        for (auto& pending : _pending) {
            if (pending.owner != owner) continue;
            std::erase_if(pending.state->resolvedPaths, [&](const auto& entry) {
                return path.empty() || entry.first == path ||
                    (entry.first.size() > path.size() && entry.first.starts_with(path) && entry.first[path.size()] == '.');
            });
        }
    }

    void DependencyResolver::retryDeferred() {
        for (auto& pending : _pending) pending.report = pending.run();
        std::erase_if(_pending, [](const Pending& pending) { return pending.report.complete(); });
    }

    std::vector<DependencyResolver::Issue> DependencyResolver::deferredIssues() const {
        std::vector<Issue> issues;
        for (const auto& pending : _pending)
            issues.insert(issues.end(), pending.report.issues.begin(), pending.report.issues.end());
        return issues;
    }

    bool DependencyResolver::hasBinding(std::string_view owner, std::string_view path) const {
        auto object = _bindings.find(std::string(owner));
        return object != _bindings.end() && object->second.contains(std::string(path));
    }

    bool DependencyResolver::isIgnored(std::string_view owner, std::string_view path) const {
        auto object = _bindings.find(std::string(owner));
        if (object == _bindings.end()) return false;
        auto binding = object->second.find(std::string(path));
        return binding != object->second.end() && binding->second.empty();
    }

    DependencyResolver::Match DependencyResolver::findResource(
        std::type_index type, bool acceptsConst, std::string_view owner, std::string_view path) const {
        auto object = _bindings.find(std::string(owner));
        if (object != _bindings.end()) {
            auto binding = object->second.find(std::string(path));
            if (binding != object->second.end()) {
                for (const auto& resource : _resources) {
                    if (resource.name != binding->second) continue;
                    if (resource.type != type || (resource.isConst && !acceptsConst))
                        return {nullptr, IssueCode::typeMismatch, "Resource '" + binding->second + "' has an incompatible type or const qualification"};
                    return {&resource, IssueCode::missingResource, {}};
                }
                return {nullptr, IssueCode::missingResource, "Resource '" + binding->second + "' is not registered"};
            }
        }
        const Resource* result = nullptr;
        for (const auto& resource : _resources) {
            if (resource.type != type || (resource.isConst && !acceptsConst)) continue;
            if (result) return {nullptr, IssueCode::ambiguousResource, "Multiple resources have this type; add a named binding"};
            result = &resource;
        }
        if (!result) return {nullptr, IssueCode::missingResource, "No compatible resource is registered"};
        return {result, IssueCode::missingResource, {}};
    }

    void DependencyResolver::checkBindingPaths(std::string_view owner,
        const std::unordered_set<std::string>& visited, Report& report) const {
        auto object = _bindings.find(std::string(owner));
        if (object == _bindings.end()) return;
        for (const auto& [path, resource] : object->second) {
            if (visited.contains(path)) continue;
            const bool blocked = std::ranges::any_of(report.issues, [&](const Issue& issue) {
                return path.size() > issue.path.size() && path.starts_with(issue.path) && path[issue.path.size()] == '.';
            });
            if (!blocked) report.issues.push_back({IssueCode::invalidPath, path, "Binding refers to an unknown or unreachable member"});
        }
    }

    std::expected<void, std::string> DependencyResolver::bind(
        std::string owner, std::string memberPath, std::string resourceName) {
        if (owner.empty() || memberPath.empty() || resourceName.empty())
            return std::unexpected("Owner, member path and resource name cannot be empty");
        invalidateDeferred(owner, memberPath);
        _bindings[std::move(owner)][std::move(memberPath)] = std::move(resourceName);
        retryDeferred();
        return {};
    }

    std::expected<void, std::string> DependencyResolver::ignore(std::string owner, std::string memberPath) {
        if (owner.empty() || memberPath.empty())
            return std::unexpected("Owner and member path cannot be empty");
        invalidateDeferred(owner, memberPath);
        _bindings[std::move(owner)][std::move(memberPath)] = {};
        retryDeferred();
        return {};
    }

    std::expected<void, std::string> DependencyResolver::loadBindingsJson(std::string_view json) {
        auto document = Json::Codec{}.parse(json);
        if (!document) return std::unexpected(document.error());
        return loadBindings(*document);
    }

    std::expected<void, std::string> DependencyResolver::loadBindings(const Json::Value& document) {
        const auto* owners = document.getIf<Json::Object>();
        if (!owners) return std::unexpected("Expected an object of dependency bindings");
        Bindings parsed;
        for (const auto& [owner, node] : *owners) {
            if (owner.empty()) return std::unexpected("Owner name cannot be empty");
            const auto* fields = node.getIf<Json::Object>();
            if (!fields) return std::unexpected("Expected an object of member bindings for " + owner);
            auto& bindings = parsed[owner];
            for (const auto& [path, resource] : *fields) {
                if (path.empty()) return std::unexpected("Member path cannot be empty for " + owner);
                if (resource.getIf<std::nullptr_t>()) {
                    bindings.emplace(path, std::string{});
                } else if (const auto* name = resource.getIf<std::string>(); name && !name->empty()) {
                    bindings.emplace(path, *name);
                } else {
                    return std::unexpected("Expected a resource name or null for " + owner + "." + path);
                }
            }
        }

        for (const auto& pending : _pending) {
            auto oldBindings = _bindings.find(pending.owner);
            auto newBindings = parsed.find(pending.owner);
            if ((oldBindings == _bindings.end()) != (newBindings == parsed.end()) ||
                (oldBindings != _bindings.end() && newBindings != parsed.end() && oldBindings->second != newBindings->second)) {
                pending.state->resolvedPaths.clear();
            }
        }
        _bindings = std::move(parsed);
        retryDeferred();
        return {};
    }

    Json::Value DependencyResolver::bindings() const {
        Json::Object result;
        for (const auto& [owner, bindings] : _bindings) {
            Json::Object fields;
            for (const auto& [path, name] : bindings) {
                fields.emplace(path, name.empty() ? Json::Value(nullptr) : Json::Value(name));
            }
            result.emplace(owner, std::move(fields));
        }
        return result;
    }

    std::expected<std::string, std::string> DependencyResolver::saveBindingsJson() const {
        return Json::Codec{}.serialize(bindings());
    }

    std::expected<void, std::string> DependencyResolver::loadBindingsFile(std::string_view path) {
        std::ifstream file{std::string(path), std::ios::binary};
        if (!file) return std::unexpected("Cannot open bindings file: " + std::string(path));
        std::string json{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
        if (file.bad()) return std::unexpected("Cannot read bindings file: " + std::string(path));
        return loadBindingsJson(json);
    }
}
