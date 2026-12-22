#include <Alpha/Resolver/DependencyJson.hpp>

#include <fstream>
#include <iterator>

namespace Alpha {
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
            const auto* fields = node.getIf<Json::Object>();
            if (!fields) return std::unexpected("Expected an object of member bindings for " + owner);
            auto& bindings = parsed[owner];
            for (const auto& [path, resource] : *fields) {
                if (resource.getIf<std::nullptr_t>()) {
                    bindings.emplace(path, std::string{});
                } else if (const auto* name = resource.getIf<std::string>(); name && !name->empty()) {
                    bindings.emplace(path, *name);
                } else {
                    return std::unexpected("Expected a resource name or null for " + owner + "." + path);
                }
            }
        }

        return replaceBindings(std::move(parsed));
    }

    Json::Value DependencyResolver::bindings() const {
        Json::Object result;
        for (const auto& [owner, bindings] : rules()) {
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

namespace Alpha::DependencyJson {
    Json::Result<void> detail::apply(DependencyResolver& resolver, const Json::Value& document,
                                     const Callbacks& callbacks) {
        const auto* fields = document.getIf<Json::Object>();
        if (!fields) return std::unexpected("Expected a dependency configuration object");

        const Json::Object* resources = nullptr;
        std::vector<std::string> roots;
        for (const auto& [key, node] : *fields) {
            if (key == "resources") {
                resources = node.getIf<Json::Object>();
                if (!resources) return std::unexpected("Expected an object for resources");
                if (resources->contains("")) return std::unexpected("Resource name cannot be empty");
                if (!resources->empty() && !callbacks.registerResource)
                    return std::unexpected("Missing registerResource callback");
            } else if (key == "resolve") {
                const auto* list = node.getIf<Json::Array>();
                if (!list) return std::unexpected("Expected an array for resolve");
                for (const auto& entry : *list) {
                    const auto* owner = entry.getIf<std::string>();
                    if (!owner || owner->empty()) return std::unexpected("Expected a non-empty owner name in resolve");
                    roots.push_back(*owner);
                }
                if (!roots.empty() && !callbacks.resolve) return std::unexpected("Missing resolve callback");
            } else if (key != "bindings") {
                return std::unexpected("Unknown dependency configuration field: " + key);
            }
        }

        if (const auto* bindings = document.find("bindings")) {
            if (auto result = resolver.loadBindings(*bindings); !result) return result;
        }
        if (resources) {
            for (const auto& [name, description] : *resources) {
                if (auto result = callbacks.registerResource(resolver, name, description); !result)
                    return std::unexpected("resources." + name + ": " + result.error());
            }
        }
        for (const auto& owner : roots) {
            if (auto result = callbacks.resolve(resolver, owner); !result)
                return std::unexpected("resolve." + owner + ": " + result.error());
        }
        return {};
    }

    Json::Result<Json::Value> detail::describe(const DependencyResolver& resolver, Json::Object resources,
                                   std::vector<std::string> roots) {
        if (resources.contains("")) return std::unexpected("Resource name cannot be empty");
        Json::Array owners;
        for (auto& owner : roots) {
            if (owner.empty()) return std::unexpected("Owner name cannot be empty");
            owners.emplace_back(std::move(owner));
        }
        Json::Object document;
        document.emplace("bindings", resolver.bindings());
        if (!resources.empty()) document.emplace("resources", std::move(resources));
        if (!owners.empty()) document.emplace("resolve", std::move(owners));
        return Json::Value(std::move(document));
    }
}
