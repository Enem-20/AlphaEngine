#ifndef ALPHA_DEPENDENCY_RESOLVER_HPP
#define ALPHA_DEPENDENCY_RESOLVER_HPP

#include <concepts>

#include <algorithm>
#include <expected>
#include <functional>
#include <memory>
#include <meta>
#include <string>
#include <string_view>
#include <type_traits>
#include <typeindex>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace Alpha {
    namespace Json { struct Value; }
    struct Inject {};
    inline constexpr Inject inject{};

    namespace DependencyResolverDetail {
        template<class T> struct ReferenceWrapper { static constexpr bool value = false; };
        template<class T> struct ReferenceWrapper<std::reference_wrapper<T>> {
            static constexpr bool value = true;
            using type = T;
        };
        template<class T> struct SharedPointer { static constexpr bool value = false; };
        template<class T> struct SharedPointer<std::shared_ptr<T>> {
            static constexpr bool value = true;
            using type = T;
        };
        template<class T> struct WeakPointer { static constexpr bool value = false; };
        template<class T> struct WeakPointer<std::weak_ptr<T>> {
            static constexpr bool value = true;
            using type = T;
        };
    }

    class DependencyResolver {
    public:
        enum class IssueCode {
            missingResource,
            ambiguousResource,
            typeMismatch,
            unsupportedMember,
            ownershipRequired,
            invalidPath
        };

        struct Issue {
            IssueCode code;
            std::string path;
            std::string message;
        };

        struct Report {
            std::size_t resolved = 0;
            std::vector<Issue> issues;

            [[nodiscard]] bool complete() const noexcept { return issues.empty(); }
            explicit operator bool() const noexcept { return complete(); }
        };

        DependencyResolver() = default;
        DependencyResolver(const DependencyResolver&) = delete;
        DependencyResolver& operator=(const DependencyResolver&) = delete;
        DependencyResolver(DependencyResolver&&) = delete;
        DependencyResolver& operator=(DependencyResolver&&) = delete;

        template<class T>
        std::expected<void, std::string> registerResource(T& resource, std::string name = {}) {
            static_assert(!std::is_volatile_v<T>);
            return addResource(typeid(std::remove_cv_t<T>), std::addressof(resource),
                               std::is_const_v<T>, {}, std::move(name));
        }

        template<class T>
        std::expected<void, std::string> registerShared(std::shared_ptr<T> resource, std::string name = {}) {
            static_assert(!std::is_volatile_v<T>);
            if (!resource) return std::unexpected("Cannot register a null resource");
            if (resource.use_count() == 0) return std::unexpected("Shared resource has no owner");
            const auto* address = resource.get();
            std::shared_ptr<const void> owner = std::move(resource);
            return addResource(typeid(std::remove_cv_t<T>), address,
                               std::is_const_v<T>, std::move(owner), std::move(name));
        }

        template<class T>
        void unregisterResource(T& resource) {
            removeResource(typeid(std::remove_cv_t<T>), std::addressof(resource));
        }

        template<class T>
        [[nodiscard]] Report resolve(T& object, std::string_view owner = {}) {
            static_assert(!std::is_const_v<T> && !std::is_volatile_v<T>);
            WalkState state;
            return inspect(object, std::string(owner), state);
        }

        template<class T, class Visitor>
        [[nodiscard]] std::expected<void, std::string> visitInjectionPoints(
                T& object, std::string_view owner, Visitor&& visitor) const {
            using U = std::remove_const_t<T>;
            const auto rules = _bindings.find(std::string(owner));
            std::size_t matched{};
            static constexpr auto members = std::define_static_array([] consteval {
                if constexpr (canInspect<U>())
                    return std::meta::nonstatic_data_members_of(^^U, std::meta::access_context::unchecked());
                else return std::vector<std::meta::info>{};
            }());
            template for (constexpr auto member : members) {
                if constexpr (std::meta::has_identifier(member) && !std::meta::is_bit_field(member) &&
                              (!hasInjectionPoints<U>() || isInjectionPoint(member))) {
                    const std::string name(std::meta::identifier_of(member));
                    std::string_view target;
                    if (rules != _bindings.end()) {
                        if (auto rule = rules->second.find(name); rule != rules->second.end()) {
                            ++matched;
                            target = rule->second;
                            if (target.empty()) continue;
                        }
                    }
                    using Declared = [:std::meta::type_of(member):];
                    auto status = visitor.template operator()<Declared, isInjectionPoint(member)>(
                        object.[:member:], name, target);
                    if (!status) return std::unexpected(std::string(owner) + "." + name + ": " + status.error());
                }
            }
            if (rules != _bindings.end() && matched != rules->second.size())
                return std::unexpected("Unknown injection member for " + std::string(owner));
            return {};
        }

        template<class T>
        [[nodiscard]] Report resolveDeferred(T& object, std::string_view owner = {}) {
            static_assert(!std::is_const_v<T> && !std::is_volatile_v<T>);
            cancelDeferred(object);
            auto state = std::make_shared<WalkState>();
            auto run = [this, &object, name = std::string(owner), state] {
                return inspect(object, name, *state);
            };
            Report report = run();
            if (!report.complete()) {
                _pending.push_back({std::addressof(object), std::string(owner), state, std::move(run), report});
            }
            return report;
        }

        template<class T>
        void cancelDeferred(T& object) {
            cancelDeferredAt(std::addressof(object));
        }

        void retryDeferred();
        [[nodiscard]] std::size_t pendingCount() const noexcept { return _pending.size(); }
        [[nodiscard]] std::vector<Issue> deferredIssues() const;

        std::expected<void, std::string> bind(std::string owner, std::string memberPath,
                                              std::string resourceName);
        std::expected<void, std::string> ignore(std::string owner, std::string memberPath);

        using Bindings = std::unordered_map<std::string, std::unordered_map<std::string, std::string>>;
        [[nodiscard]] const Bindings& rules() const noexcept { return _bindings; }
        [[nodiscard]] std::expected<void, std::string> replaceBindings(Bindings rules);

        // Compatibility entry points implemented by the optional JSON adapter.
        std::expected<void, std::string> loadBindings(const Json::Value& document);
        [[nodiscard]] Json::Value bindings() const;
        std::expected<void, std::string> loadBindingsJson(std::string_view json);
        [[nodiscard]] std::expected<std::string, std::string> saveBindingsJson() const;
        std::expected<void, std::string> loadBindingsFile(std::string_view path);

    private:
        struct Resource {
            std::type_index type;
            const void* address;
            bool isConst;
            std::shared_ptr<const void> owner;
            std::string name;
        };
        struct Match {
            const Resource* resource = nullptr;
            IssueCode code = IssueCode::missingResource;
            std::string message;
        };
        struct WalkState {
            std::unordered_map<std::string, const void*> resolvedPaths;
        };
        struct Visit {
            const void* address;
            std::type_index type;
            bool operator==(const Visit&) const = default;
        };
        struct VisitHash {
            std::size_t operator()(const Visit& visit) const noexcept {
                return std::hash<const void*>{}(visit.address) ^ (visit.type.hash_code() << 1);
            }
        };
        struct Pending {
            const void* object;
            std::string owner;
            std::shared_ptr<WalkState> state;
            std::function<Report()> run;
            Report report;
        };

        std::vector<Resource> _resources;
        Bindings _bindings;
        std::vector<Pending> _pending;

        std::expected<void, std::string> addResource(std::type_index type, const void* address,
            bool isConst, std::shared_ptr<const void> owner, std::string name);
        void removeResource(std::type_index type, const void* address);
        void cancelDeferredAt(const void* address);
        void invalidateDeferred(std::string_view owner, std::string_view path);
        [[nodiscard]] Match findResource(std::type_index type, bool acceptsConst,
                                         std::string_view owner, std::string_view path) const;
        [[nodiscard]] bool hasBinding(std::string_view owner, std::string_view path) const;
        [[nodiscard]] bool isIgnored(std::string_view owner, std::string_view path) const;
        void checkBindingPaths(std::string_view owner, const std::unordered_set<std::string>& visited,
                               Report& report) const;

        static consteval bool isInjectionPoint(std::meta::info member) {
            return !std::meta::annotations_of_with_type(member, ^^Inject).empty();
        }

        template<class T>
        static consteval bool hasInjectionPoints() {
            for (auto member : std::meta::nonstatic_data_members_of(^^T, std::meta::access_context::unchecked())) {
                if (isInjectionPoint(member)) return true;
            }
            return false;
        }

        template<class T>
        static consteval bool canInspect() {
            using U = std::remove_cv_t<T>;
            if constexpr (requires { sizeof(U); }) {
                return std::is_class_v<U> && !std::is_union_v<U> &&
                       !std::string_view(std::meta::display_string_of(^^U)).starts_with("std::");
            }
            return false;
        }

        template<class T>
        [[nodiscard]] Match find(std::string_view owner, std::string_view path) const {
            return findResource(typeid(std::remove_cv_t<T>), std::is_const_v<T>, owner, path);
        }

        template<class T>
        static T* addressOf(const Resource& resource) {
            return static_cast<T*>(const_cast<void*>(resource.address));
        }

        static void addIssue(Report& report, const std::string& path, const Match& match) {
            report.issues.push_back({match.code, path, match.message});
        }

        static void invalidatePath(WalkState& state, std::string_view path) {
            std::erase_if(state.resolvedPaths, [&](const auto& entry) {
                return entry.first == path || (entry.first.size() > path.size() &&
                    entry.first.starts_with(path) && entry.first[path.size()] == '.');
            });
        }

        template<class T>
        Report inspect(T& object, const std::string& owner, WalkState& state) {
            Report report;
            std::unordered_set<Visit, VisitHash> objects;
            std::unordered_set<std::string> paths;
            walk(object, owner, "", state, report, objects, paths);
            checkBindingPaths(owner, paths, report);
            return report;
        }

        template<bool explicitOnly = false, class T>
        void walk(T& object, const std::string& owner, const std::string& prefix,
                  WalkState& state, Report& report, std::unordered_set<Visit, VisitHash>& objects,
                  std::unordered_set<std::string>& paths) {
            if constexpr (!std::is_const_v<T> && !std::is_volatile_v<T> && canInspect<T>()) {
                constexpr bool selective = explicitOnly || hasInjectionPoints<T>();
                if (!objects.insert({std::addressof(object), typeid(T)}).second) return;
                static constexpr auto bases = std::define_static_array(
                    std::meta::bases_of(^^T, std::meta::access_context::unchecked()));
                template for (constexpr auto base : bases) {
                    using Base = [:std::meta::type_of(base):];
                    if constexpr (!selective && std::is_convertible_v<T*, Base*> && std::meta::has_identifier(^^Base)) {
                        const std::string basePath = prefix.empty() ? std::string(std::meta::identifier_of(^^Base))
                            : prefix + "." + std::string(std::meta::identifier_of(^^Base));
                        walk(static_cast<Base&>(object), owner, basePath, state, report, objects, paths);
                    }
                }
                static constexpr auto members = std::define_static_array(
                    std::meta::nonstatic_data_members_of(^^T, std::meta::access_context::unchecked()));
                template for (constexpr auto member : members) {
                    if constexpr (std::meta::has_identifier(member) && !std::meta::is_bit_field(member) &&
                                  (!selective || isInjectionPoint(member))) {
                        using Declared = [:std::meta::type_of(member):];
                        const std::string path = prefix.empty() ? std::string(std::meta::identifier_of(member))
                            : prefix + "." + std::string(std::meta::identifier_of(member));
                        paths.insert(path);
                        process<Declared, selective>(object.[:member:], owner, path, state, report, objects, paths);
                    }
                }
            }
        }

        template<class Declared, bool selective, class Field>
        void process(Field& field, const std::string& owner, const std::string& path,
                     WalkState& state, Report& report, std::unordered_set<Visit, VisitHash>& objects,
                     std::unordered_set<std::string>& paths) {
            using Raw = std::remove_reference_t<Declared>;
            using Value = std::remove_cv_t<Raw>;
            if (isIgnored(owner, path)) return;
            const bool bound = selective || hasBinding(owner, path);
            bool resolved = state.resolvedPaths.contains(path);
            if constexpr (std::is_volatile_v<Raw>) {
                if (bound) report.issues.push_back({IssueCode::unsupportedMember, path, "Volatile members cannot be injected"});
            } else if constexpr (std::is_reference_v<Declared>) {
                using Target = std::remove_reference_t<Declared>;
                if constexpr (requires { sizeof(Target); }) {
                    auto match = find<Target>(owner, path);
                    if (match.resource && match.resource->address != std::addressof(field)) {
                        report.issues.push_back({IssueCode::unsupportedMember, path,
                            "A C++ reference cannot be rebound; use std::reference_wrapper or construct it with the intended object"});
                    } else if (!match.resource && (bound || match.code != IssueCode::missingResource)) {
                        addIssue(report, path, match);
                    } else {
                        walk<selective>(field, owner, path, state, report, objects, paths);
                    }
                } else if (bound) {
                    report.issues.push_back({IssueCode::unsupportedMember, path, "Cannot verify a reference to an incomplete type"});
                }
            } else if constexpr (std::is_pointer_v<Value> && std::is_object_v<std::remove_pointer_t<Value>> &&
                                 !std::is_volatile_v<std::remove_pointer_t<Value>> &&
                                 requires { sizeof(std::remove_pointer_t<Value>); }) {
                using Target = std::remove_pointer_t<Value>;
                if constexpr (!std::is_const_v<Raw>) {
                    if (resolved && static_cast<const void*>(field) != state.resolvedPaths.at(path)) {
                        invalidatePath(state, path);
                        resolved = false;
                    }
                    if (!resolved) {
                        auto match = find<Target>(owner, path);
                        if (match.resource) {
                            field = addressOf<Target>(*match.resource);
                            state.resolvedPaths.emplace(path, match.resource->address);
                            ++report.resolved;
                        } else {
                            addIssue(report, path, match);
                        }
                    }
                    if (state.resolvedPaths.contains(path)) walk<selective>(*field, owner, path, state, report, objects, paths);
                } else if (bound) {
                    report.issues.push_back({IssueCode::unsupportedMember, path, "Pointer member is const"});
                }
            } else if constexpr (DependencyResolverDetail::ReferenceWrapper<Value>::value) {
                using Target = typename DependencyResolverDetail::ReferenceWrapper<Value>::type;
                if constexpr (requires { sizeof(Target); } && !std::is_const_v<Raw> && !std::is_volatile_v<Target>) {
                    if (resolved && static_cast<const void*>(std::addressof(field.get())) != state.resolvedPaths.at(path)) {
                        invalidatePath(state, path);
                        resolved = false;
                    }
                    if (!resolved) {
                        auto match = find<Target>(owner, path);
                        if (match.resource) {
                            field = std::ref(*addressOf<Target>(*match.resource));
                            state.resolvedPaths.emplace(path, match.resource->address);
                            ++report.resolved;
                        } else {
                            addIssue(report, path, match);
                        }
                    }
                    if (state.resolvedPaths.contains(path)) walk<selective>(field.get(), owner, path, state, report, objects, paths);
                } else if (bound) {
                    report.issues.push_back({IssueCode::unsupportedMember, path, "Reference wrapper cannot be injected"});
                }
            } else if constexpr (DependencyResolverDetail::SharedPointer<Value>::value ||
                                 DependencyResolverDetail::WeakPointer<Value>::value) {
                using Trait = std::conditional_t<DependencyResolverDetail::SharedPointer<Value>::value,
                    DependencyResolverDetail::SharedPointer<Value>, DependencyResolverDetail::WeakPointer<Value>>;
                using Target = typename Trait::type;
                if constexpr (requires { sizeof(Target); } && !std::is_const_v<Raw> && !std::is_volatile_v<Target>) {
                    if (resolved) {
                        const void* current;
                        if constexpr (DependencyResolverDetail::SharedPointer<Value>::value) current = field.get();
                        else current = field.lock().get();
                        if (current != state.resolvedPaths.at(path)) {
                            invalidatePath(state, path);
                            resolved = false;
                        }
                    }
                    if (!resolved) {
                        auto match = find<Target>(owner, path);
                        if (!match.resource) {
                            addIssue(report, path, match);
                        } else if (!match.resource->owner) {
                            report.issues.push_back({IssueCode::ownershipRequired, path, "Register this resource with registerShared"});
                        } else {
                            std::shared_ptr<Target> shared(match.resource->owner, addressOf<Target>(*match.resource));
                            field = shared;
                            state.resolvedPaths.emplace(path, match.resource->address);
                            ++report.resolved;
                        }
                    }
                    if (state.resolvedPaths.contains(path)) {
                        if constexpr (DependencyResolverDetail::SharedPointer<Value>::value) {
                            walk<selective>(*field, owner, path, state, report, objects, paths);
                        } else if (auto shared = field.lock()) {
                            walk<selective>(*shared, owner, path, state, report, objects, paths);
                        }
                    }
                } else if (bound) {
                    report.issues.push_back({IssueCode::unsupportedMember, path, "Smart pointer cannot be injected"});
                }
            } else if constexpr (!std::is_array_v<Value> && requires { sizeof(Value); }) {
                if (!resolved) {
                    auto match = find<const Value>(owner, path);
                    if (match.resource) {
                        if constexpr (std::is_assignable_v<Field&, const Value&>) {
                            if (match.resource->address != std::addressof(field)) {
                                field = *addressOf<const Value>(*match.resource);
                            }
                            state.resolvedPaths.emplace(path, match.resource->address);
                            ++report.resolved;
                        } else {
                            report.issues.push_back({IssueCode::unsupportedMember, path, "Value member is not copy-assignable"});
                        }
                    } else if (bound || match.code != IssueCode::missingResource) {
                        addIssue(report, path, match);
                    }
                }
                if (!bound || state.resolvedPaths.contains(path))
                    walk<selective>(field, owner, path, state, report, objects, paths);
            } else if (bound) {
                report.issues.push_back({IssueCode::unsupportedMember, path, "Member type cannot be injected"});
            }
        }
    };
}

#endif
