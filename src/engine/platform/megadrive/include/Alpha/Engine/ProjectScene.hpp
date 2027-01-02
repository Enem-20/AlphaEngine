#pragma once

#include <Alpha/Contracts/Reflection.hpp>
#include <Alpha/Contracts/Transform.hpp>
#include <Alpha/Engine/ComponentSystems.hpp>
#include <limits>
#if ALPHA_HAS_STATIC_REFLECTION
#include <meta>
#endif

namespace Alpha::Engine::MegaDrive::project {
namespace queries = Game::scene_detail;

// Non-constexpr calls make invalid input a compile error with a named reason
// on both the host compiler and the freestanding cross compiler.
void fieldOutsideRange();
void fieldMustBeIntegral();
void unknownField();

// The host writes only validated identifiers and round-trip numeric literals.
// Check the conversion using the cartridge compiler's actual field width.
template<class T> consteval T scalar(double value) {
    static_assert(std::is_arithmetic_v<T>, "A cartridge component requires a scalar field");
    if (value < double(std::numeric_limits<T>::lowest()) || value > double(std::numeric_limits<T>::max()))
        fieldOutsideRange();
    if constexpr (std::is_integral_v<T>) {
        static_assert(sizeof(T) <= 4);
        if (double(T(value)) != value) fieldMustBeIntegral();
    }
    return T(value);
}

#if ALPHA_HAS_STATIC_REFLECTION
template<unsigned N> struct Key {
    char data[N];
    consteval Key(const char (&s)[N]) { for (unsigned i = 0; i < N; ++i) data[i] = s[i]; }
};
template<Key Name> struct Field {
    static constexpr auto name = Name;
    double value;
};
template<std::meta::info Member, class... Fields>
consteval auto read(Fields... fields) {
    using Type = [:std::meta::type_of(Member):];
    constexpr auto name = std::meta::identifier_of(Member);
    double value{};
    if (!((name == Fields::name.data && (value = fields.value, true)) || ...)) unknownField();
    return scalar<Type>(value);
}
template<class T, class... Fields>
consteval T component(Fields... fields) {
    using namespace std::meta;
    static constexpr auto members = std::define_static_array(nonstatic_data_members_of(^^T, access_context::unprivileged()));
    static_assert(std::is_aggregate_v<T>, "Expected an aggregate scene component");
    // Fully authored records don't need their project's runtime defaults.
    if constexpr (members.size() == sizeof...(fields)) {
        return [&]<std::size_t... I>(std::index_sequence<I...>) consteval {
            return T{read<members[I]>(fields...)...};
        }(std::make_index_sequence<members.size()>{});
    } else {
        T result{};
        unsigned found{};
        template for (constexpr auto member : members) {
            if constexpr (((identifier_of(member) == Fields::name.data) || ...)) {
                result.[:member:] = read<member>(fields...);
                ++found;
            }
        }
        if (found != sizeof...(fields)) unknownField();
        return result;
    }
}
#endif

template<unsigned Id, class... Types>
struct Entity {
    static constexpr unsigned id = Id;
    std::tuple<Types...> values;
    template<class T> static constexpr bool contains = queries::once<T, Types...>;
    template<class T> constexpr T& get() { return std::get<T>(values); }
    template<class T> constexpr const T& get() const { return std::get<T>(values); }
};

template<unsigned Id, class... Types>
consteval auto entity(Types... data) {
    static_assert((queries::once<Types, Types...> && ...), "Duplicate component on an object");
    return Entity<Id, Types...>{{data...}};
}

template<class... Objects>
struct Records {
    std::tuple<Objects...> objects;
    static constexpr unsigned count = sizeof...(Objects);
    template<class T> static constexpr unsigned matches = (0u + ... + unsigned(Objects::template contains<T>));
    constexpr void visit(auto fn) {
        std::apply([&](auto&... row) { (fn(row), ...); }, objects);
    }
    constexpr void visit(auto fn) const {
        std::apply([&](const auto&... row) { (fn(row), ...); }, objects);
    }
    template<class T> constexpr const T& single() const {
        static_assert(matches<T> == 1, "Expected exactly one component of this type in the scene");
        constexpr auto slot = [] {
            unsigned i{};
            (void)((Objects::template contains<T> || (++i, false)) || ...);
            return i;
        }();
        return std::get<slot>(objects).template get<T>();
    }
    template<unsigned Id> constexpr auto& object() const {
        constexpr auto slot = [] {
            unsigned i{};
            (void)(((Id == Objects::id) || (++i, false)) || ...);
            return i;
        }();
        static_assert(slot < count, "Missing authored object");
        return std::get<slot>(objects);
    }
};

template<class... Systems>
struct Plan {
    using Order = queries::SystemOrder<Systems...>;
    static_assert(Order::plan.valid && (queries::once<Systems, Systems...> && ...),
                  "Invalid or duplicate cartridge systems");
    template<class S, class... Components>
    static consteval bool checkSystem() {
        if constexpr (requires { &S::startEach; }) {
            static_assert(queries::ComponentStart<S> && !requires { &S::start; }, "Expected one static startEach");
            using Query = decltype(queries::startQuery(&S::startEach));
            static_assert(Query::template declared<Transform, Components...>,
                          "Select all startEach components in game.megadrive.json");
        }
        if constexpr (requires { &S::updateEach; }) {
            static_assert(queries::ComponentUpdate<S> && !requires { &S::update; }, "Expected one static updateEach");
            using Query = decltype(queries::stepQuery(&S::updateEach));
            static_assert(Query::template declared<Transform, Components...>,
                          "Select all updateEach components in game.megadrive.json");
        }
        return true;
    }
    template<class... Components> static consteval bool checkComponents() {
        return (checkSystem<Systems, Components...>() && ...);
    }
    template<class S, class Row>
    static consteval bool modifies() {
        if constexpr (!queries::ComponentUpdate<S>) return false;
        else return decltype(queries::stepQuery(&S::updateEach))::template writes<Row>;
    }
    template<class Row>
    static constexpr bool writable = (modifies<Systems, Row>() || ...);
    template<class S>
    static constexpr void initialize(auto& records) {
        if constexpr (queries::ComponentStart<S>) {
            using Query = decltype(queries::startQuery(&S::startEach));
            records.visit([](auto& row) { Query::visit(row, &S::startEach); });
        }
    }
    template<class... Rows>
    static consteval auto bake(Rows... rows) {
        return initializeScene(Records<Rows...>{{rows...}});
    }
    template<class Scene>
    static consteval auto initializeScene(Scene records) {
        [&]<std::size_t... I>(std::index_sequence<I...>) {
            (initialize<std::tuple_element_t<Order::plan.indices[I], std::tuple<Systems...>>>(records), ...);
        }(std::index_sequence_for<Systems...>{});
        return records;
    }
};
}
