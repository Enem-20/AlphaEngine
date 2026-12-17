#include <Alpha/Resolver/DependencyJson.hpp>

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
