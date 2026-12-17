#ifndef ALPHA_DEPENDENCY_JSON_HPP
#define ALPHA_DEPENDENCY_JSON_HPP

#include <Alpha/Resolver/DependencyResolver.hpp>
#include <Alpha/Json/Json.hpp>

#include <functional>

namespace Alpha::DependencyJson {
    struct Callbacks {
        std::function<Json::Result<void>(DependencyResolver&, const std::string& name,
                                         const Json::Value& description)> registerResource;
        std::function<Json::Result<void>(DependencyResolver&, const std::string& owner)> resolve;
    };

    namespace detail {
        Json::Result<void> apply(DependencyResolver&, const Json::Value&, const Callbacks&);
        Json::Result<Json::Value> describe(const DependencyResolver&, Json::Object, std::vector<std::string>);
    }

    template<Json::ParsesJson Parser = Json::Codec>
    [[nodiscard]] Json::Result<void> load(DependencyResolver& resolver, std::string_view text,
        const Callbacks& callbacks = {}, const Parser& parser = {}) {
        auto document = parser.parse(text);
        if (!document) return std::unexpected(std::move(document).error());
        return detail::apply(resolver, *document, callbacks);
    }

    template<Json::SerializesJson Serializer = Json::Codec>
    [[nodiscard]] Json::Result<std::string> save(const DependencyResolver& resolver,
        Json::Object resources = {}, std::vector<std::string> roots = {}, const Serializer& serializer = {}) {
        auto document = detail::describe(resolver, std::move(resources), std::move(roots));
        if (!document) return std::unexpected(std::move(document).error());
        return serializer.serialize(*document);
    }
}

#endif
