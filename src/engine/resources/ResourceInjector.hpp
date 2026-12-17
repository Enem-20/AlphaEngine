#pragma once

#include <Alpha/Resolver/DependencyResolver.hpp>
#include <Alpha/Engine/ResourceManager.hpp>
#include <Alpha/Engine/Runtime.hpp>

#include <span>

namespace Alpha::Engine {

class ResourceInjector {
public:
    class Lease {
        friend class ResourceInjector;
        std::vector<std::shared_ptr<void>> pins_;
    };

    explicit ResourceInjector(ResourceManager& manager) : manager_(manager) {}
    ResourceInjector(ResourceManager& manager, RuntimeResources resources)
        : manager_(manager), resources_(std::make_shared<RuntimeResources>(std::move(resources))) {}

    [[nodiscard]] Status bind(std::string owner, std::string field, std::string name) {
        return resolver_.bind(std::move(owner), std::move(field), std::move(name));
    }

    template<class T> requires (!std::is_const_v<T>)
    [[nodiscard]] Result<Lease> resolve(T& object, std::string_view owner) const {
        auto plan = prepare(object, owner, resolver_);
        if (!plan) return std::unexpected(std::move(plan).error());
        plan->apply();
        return std::move(plan->lease);
    }

    template<plain_resource T, class... Path> requires ResourceManagementDetail::NamedInput<T, Path...>
    [[nodiscard]] Result<std::shared_ptr<T>> addResource(std::string name, std::shared_ptr<T> object,
                                                         Path&&... path) const {
        return attach(resolver_, std::move(name), std::move(object), std::forward<Path>(path)...);
    }

    template<class T, class... Path> requires ResourceManagementDetail::ValueInput<T, Path...>
    [[nodiscard]] Result<std::shared_ptr<std::remove_cvref_t<T>>> addResource(
            std::string name, T&& value, Path&&... path) const {
        using U = std::remove_cvref_t<T>;
        if constexpr (binary::shape<U>() == binary::Shape::borrowed) {
            auto plan = prepare(std::as_const(value), name, resolver_);
            if (!plan) return std::unexpected(std::move(plan).error());
            if (!plan->selection.persistent) return fail("Cannot snapshot a bound reference wrapper");
            auto bytes = serialize(value, std::span<const void* const>(plan->selection.excluded));
            if (!bytes) return std::unexpected(std::move(bytes).error());
            auto copy = deserializeShared<U>(*bytes);
            if (!copy) return std::unexpected(std::move(copy).error());
            DependencyResolver rules;
            if (auto status = rules.loadBindings(plan->selection.bindings()); !status)
                return std::unexpected(std::move(status).error());
            return attach<true>(rules, std::move(name), std::move(*copy), std::forward<Path>(path)...);
        } else {
            auto object = manager_.memory().makeShared<U>(std::forward<T>(value));
            if (!object) return object;
            return addResource(std::move(name), std::move(*object), std::forward<Path>(path)...);
        }
    }

    template<plain_resource T, class... Args> requires std::constructible_from<T, Args...>
    [[nodiscard]] Result<std::shared_ptr<T>> emplace(std::string name, Args&&... args) const {
        auto object = manager_.memory().makeShared<T>(std::forward<Args>(args)...);
        if (!object) return object;
        return addResource(std::move(name), std::move(*object));
    }

    template<class T>
    [[nodiscard]] Status save(const std::filesystem::path& path, const T& object,
                              std::string_view owner) const {
        auto plan = prepare(object, owner, resolver_);
        if (!plan) return std::unexpected(std::move(plan).error());
        return write(path, object, plan->selection);
    }

    template<class T> [[nodiscard]] Result<std::shared_ptr<T>> load(const std::filesystem::path& path) const {
        auto format = detail::slotFormat(path);
        if (!format) return std::unexpected(std::move(format).error());
        if (format->empty()) return read<T, std::string>(path);
        return read<T, Value>(path);
    }

private:
    struct Queries {
        std::vector<ResourceManager::NamedQuery> fields;
        std::size_t next{};
        bool collecting = true;
    };
    ResourceManager& manager_;
    std::shared_ptr<RuntimeResources> resources_;
    DependencyResolver resolver_;

    struct Selection {
        std::string owner;
        Json::Object fields;
        std::vector<const void*> excluded;
        std::vector<std::function<bool()>> matches;
        bool persistent = true;
        Value bindings() const { return Json::Object{{owner, fields}}; }
    };

    struct Plan {
        Selection selection;
        Lease lease;
        std::vector<std::function<void()>> changes;
        void apply() { for (auto& change : changes) change(); }
    };

    template<bool decoded = false, class T, class... Path>
    Result<std::shared_ptr<T>> attach(const DependencyResolver& rules, std::string name,
                                      std::shared_ptr<T> object, Path&&... path) const {
        if (!object || !object.use_count()) return fail("Expected an owned resource");
        auto plan = prepare(*object, name, rules);
        if (!plan) return std::unexpected(std::move(plan).error());
        auto resource = keep<decoded>(std::move(object), std::move(plan->lease));
        plan->apply();
        Status added;
        if constexpr (sizeof...(Path) == 0) added = manager_.addResource(name, resource);
        else {
            std::filesystem::path file(std::forward<Path>(path)...);
            if (file.empty()) added = fail("Empty resource path");
            else if (!plan->selection.persistent) added = fail("Cannot archive a bound reference wrapper");
            else added = manager_.addWithSaver(name, resource,
                [file = std::move(file), selection = std::move(plan->selection)](const T& current) {
                    return write(file, current, selection);
                });
        }
        if (!added) {
            plan->apply();
            return std::unexpected(std::move(added).error());
        }
        return resource;
    }

    template<bool decoded, class T> static std::shared_ptr<T> keep(std::shared_ptr<T> value, Lease lease) {
        if (lease.pins_.empty()) return value;
        if constexpr (decoded) {
            if (auto* root = std::get_deleter<graph::DeleteRoot<T>>(value)) {
                for (auto& pin : lease.pins_) root->pins.push_back(std::move(pin));
                return value;
            }
        }
        struct Scope { Lease lease; std::shared_ptr<T> object; };
        auto* ptr = value.get();
        auto owner = std::make_shared<Scope>(std::move(lease), std::move(value));
        return std::shared_ptr<T>(std::move(owner), ptr);
    }

    template<class T> static const void* address(const T& field) {
        if constexpr (std::is_pointer_v<T>) return field;
        else if constexpr (graph::link<T> == graph::Link::weak) return field.lock().get();
        else if constexpr (graph::link<T> == graph::Link::reference) return std::addressof(field.get());
        else return field.get();
    }

    template<class Declared, bool marked, class Field>
    Status stage(Plan& plan, Queries& queries, Field& field,
                 const std::string& name, std::string_view binding) const {
        constexpr auto kind = graph::link<Declared>;
        const bool required = marked || !binding.empty();
        if constexpr (kind == graph::Link::none || kind == graph::Link::unique) {
            if (required) return fail("Expected an injectable pointer or reference wrapper");
        } else {
            using Target = graph::Pointee<Declared>;
            using U = std::remove_const_t<Target>;
            if constexpr (!std::is_object_v<U> || std::is_volatile_v<U> || !requires { sizeof(U); }) {
                if (required) return fail("Expected a complete object type");
            } else {
                if constexpr (kind == graph::Link::reference) {
                    if (!required) return {};
                    if (!marked) plan.selection.persistent = false;
                }
                constexpr bool service = std::same_as<U, ResourceManager> || std::same_as<U, RuntimeResources>;
                if (queries.collecting) {
                    if constexpr (!service)
                        queries.fields.push_back({typeid(U), name, binding, required ? nullptr : address(field)});
                    return {};
                }
                U* ptr{};
                std::shared_ptr<void> pin;
                std::string selected;
                const auto* previous = address(field);
                if constexpr (service) {
                    if constexpr (kind != graph::Link::raw) return fail("Use a borrowed service pointer");
                    if constexpr (std::same_as<U, ResourceManager>) {
                        ptr = &manager_;
                        selected = "@manager";
                    } else {
                        ptr = resources_.get();
                        pin = resources_;
                        selected = "@resources";
                    }
                    if (!binding.empty() && binding != selected) return fail("Invalid service binding");
                    if (!required && previous && previous != ptr) return {};
                    if (!ptr) return required ? Status(fail("Missing runtime resource service")) : Status{};
                } else {
                    auto& match = queries.fields[queries.next++];
                    if (match.ambiguous) return fail("Ambiguous resource, specify a binding");
                    if (!match.object) {
                        if (!required) return {};
                        if (match.wrongType) return fail("Incompatible resource type for " + std::string(binding));
                        return fail("Missing resource " + std::string(binding.empty() ? name : binding));
                    }
                    pin = std::move(match.object);
                    selected = std::move(match.name);
                    ptr = static_cast<U*>(pin.get());
                }
                if (pin) plan.lease.pins_.push_back(pin);
                if constexpr (!std::is_const_v<Field>) {
                    if (previous != ptr) {
                        Declared next = [&]() -> Declared {
                            if constexpr (kind == graph::Link::raw) return ptr;
                            else if constexpr (kind == graph::Link::reference) return std::ref(*ptr);
                            else return std::shared_ptr<Target>(pin, ptr);
                        }();
                        plan.changes.emplace_back([&field, next = std::move(next)]() mutable {
                            std::swap(field, next);
                        });
                    }
                }
                plan.selection.fields.emplace(name, std::move(selected));
                plan.selection.excluded.push_back(std::addressof(field));
                if constexpr (!std::is_const_v<Field>)
                    plan.selection.matches.emplace_back([&field, ptr] { return address(field) == ptr; });
            }
        }
        return {};
    }

    template<class T> Result<Plan> prepare(T& object, std::string_view owner,
                                           const DependencyResolver& resolver) const {
        if (owner.empty()) return fail("Missing injection owner");
        Plan plan;
        plan.selection.owner = owner;
        Queries queries;
        auto visit = [&]<class Declared, bool marked>(auto& field, const std::string& name, std::string_view binding) {
            return stage<Declared, marked>(plan, queries, field, name, binding);
        };
        auto status = resolver.visitInjectionPoints(object, owner, visit);
        if (!status) return std::unexpected(std::move(status).error());
        if (!queries.fields.empty()) manager_.selectNamed(queries.fields);
        queries.collecting = false;
        status = resolver.visitInjectionPoints(object, owner, visit);
        if (!status) return std::unexpected(std::move(status).error());
        return plan;
    }

    template<class Data> struct Archive {
        static constexpr auto type = "Alpha.Injected.1";
        std::string owner;
        Value bindings;
        Data data;
    };

    template<class T> static Status write(const std::filesystem::path& path, const T& object,
                                           const Selection& selected) {
        if (!selected.persistent) return fail("Mark an injected reference wrapper for persistence");
        for (auto& matches : selected.matches)
            if (!matches()) return fail("An injected field changed, resolve it before saving");
        auto format = detail::slotFormat(path);
        if (!format) return std::unexpected(std::move(format).error());
        Value bindings = selected.bindings();
        std::span<const void* const> excluded = selected.excluded;
        if (format->empty()) {
            auto data = serialize(object, excluded);
            if (!data) return std::unexpected(std::move(data).error());
            return saveFile(path, Archive<std::string>{selected.owner, std::move(bindings), std::move(*data)});
        }
        auto data = toValue(object, excluded);
        if (!data) return std::unexpected(std::move(data).error());
        return saveFile(path, Archive<Value>{selected.owner, std::move(bindings), std::move(*data)});
    }

    template<class T, class Data>
    Result<std::shared_ptr<T>> read(const std::filesystem::path& path) const {
        auto input = loadFile<Archive<Data>>(path);
        if (!input) return std::unexpected(std::move(input).error());
        DependencyResolver rules;
        if (auto status = rules.loadBindings(input->bindings); !status)
            return std::unexpected(std::move(status).error());
        if (!input->bindings.find(input->owner) || input->bindings.template getIf<Json::Object>()->size() != 1)
            return fail("Invalid injection owner");
        auto root = [&] {
            if constexpr (std::same_as<Data, Value>) return fromValueShared<T>(input->data);
            else return deserializeShared<T>(input->data);
        }();
        if (!root) return std::unexpected(std::move(root).error());
        auto plan = prepare(**root, input->owner, rules);
        if (!plan) return std::unexpected(std::move(plan).error());
        plan->apply();
        return keep<true>(std::move(*root), std::move(plan->lease));
    }
};

}
