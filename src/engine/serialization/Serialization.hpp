#pragma once

#include <Alpha/Contracts/Result.hpp>
#include <Alpha/Engine/detail/Records.hpp>
#include <Alpha/Engine/detail/Graph.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace Alpha::Engine {
namespace binary {

static_assert(CHAR_BIT == 8);
static_assert(std::endian::native == std::endian::little ||
              std::endian::native == std::endian::big);

inline constexpr std::size_t maxBytes = 128u << 20;
inline constexpr std::size_t maxElements = 1'000'000;

template<class, template<class...> class>
inline constexpr bool instanceOf = false;
template<template<class...> class C, class... T>
inline constexpr bool instanceOf<C<T...>, C> = true;

template<class T> inline constexpr bool array = std::is_bounded_array_v<T>;
template<class T, std::size_t N> inline constexpr bool array<std::array<T, N>> = true;
template<class T> inline constexpr bool mapping = instanceOf<T, std::map> || instanceOf<T, std::unordered_map>;
template<class T> inline constexpr bool set = instanceOf<T, std::set> || instanceOf<T, std::unordered_set>;

template<class T> inline constexpr bool unsupported = false;
template<class T> struct Embedded;
template<class T> inline constexpr bool tuple = instanceOf<T, std::tuple> || instanceOf<T, std::pair>;

template<class T> auto fields(T& value) {
    using U = std::remove_cv_t<T>;
    if constexpr (requires { U::fields(value); }) return U::fields(value);
    else if constexpr (requires { value.fields(); }) return value.fields();
#if ALPHA_HAS_STATIC_REFLECTION
    else static_assert(unsupported<U>, "Expected an aggregate or fields() returning std::tie");
#else
    else if constexpr (!std::is_aggregate_v<U> || std::is_union_v<U>)
        static_assert(unsupported<U>, "Expected a serializable value or fields() returning std::tie");
    else if constexpr (std::is_empty_v<U>) return std::tie();
    else if constexpr (!requires { U{{}}; }) static_assert(unsupported<U>, "Supply fields() returning std::tie for this type");
#include <Alpha/Engine/detail/AggregateFields.inc>
    else static_assert(unsupported<U>, "Increase ALPHA_COMPAT_FIELDS, use C++26 reflection or supply fields()");
#endif
}

enum class Shape { value, owned, borrowed, opaque };
template<class T, class... Seen> consteval Shape shape() {
    using U = std::remove_cvref_t<T>;
    if constexpr ((std::same_as<U, Seen> || ...)) return Shape::value;
    else if constexpr (graph::link<U> != graph::Link::none) {
        using P = graph::Pointee<U>;
        if constexpr (!std::is_object_v<P> || std::is_volatile_v<P> || !requires { sizeof(P); })
            return Shape::opaque;
        else if constexpr (graph::link<U> == graph::Link::raw || graph::link<U> == graph::Link::reference)
            return Shape::borrowed;
        else return std::max(Shape::owned, shape<P, U, Seen...>());
    }
    else if constexpr (std::is_arithmetic_v<U> || std::is_enum_v<U> || std::same_as<U, std::string> ||
                       std::is_null_pointer_v<U> || requires { Embedded<U>::tag; }) return Shape::value;
    else if constexpr (array<U>) return shape<decltype(std::declval<U&>()[0]), U, Seen...>();
    else if constexpr (instanceOf<U, std::vector> || instanceOf<U, std::optional> || mapping<U> || set<U>)
        return shape<typename U::value_type, U, Seen...>();
#if ALPHA_HAS_STATIC_REFLECTION
    else if constexpr (reflected<U> && !std::meta::bases_of(^^U, std::meta::access_context::unchecked()).empty())
        return Shape::opaque;
    else if constexpr (reflected<U>) {
        Shape result{};
        static constexpr auto list = storedMembers<U>();
        template for (constexpr auto member : list) {
            using F = FieldType<member>;
            if constexpr (std::is_reference_v<F>) result = std::max(result, Shape::borrowed);
            else result = std::max(result, shape<F, U, Seen...>());
        }
        return result;
    }
#endif
    else {
        auto members = []<class Tuple>(std::type_identity<Tuple>) {
            return []<std::size_t... I>(std::index_sequence<I...>) {
                return std::max({Shape::value, shape<std::tuple_element_t<I, Tuple>, U, Seen...>()...});
            }(std::make_index_sequence<std::tuple_size_v<Tuple>>{});
        };
        if constexpr (tuple<U>) return members(std::type_identity<U>{});
        else if constexpr ((ALPHA_HAS_STATIC_REFLECTION || !std::is_aggregate_v<U>) &&
                           !requires(U& value) { U::fields(value); } && !requires(U& value) { value.fields(); })
            return Shape::opaque;
        else return members(std::type_identity<decltype(fields(std::declval<U&>()))>{});
    }
}

template<class T, class... Parents>
void describe(std::string& out) {
    using U = std::remove_cvref_t<T>;
    if constexpr ((std::is_same_v<U, Parents> || ...)) {
        constexpr bool matches[] = {std::is_same_v<U, Parents>...};
        out += '@';
        out += std::to_string(std::find(std::begin(matches), std::end(matches), true) - std::begin(matches));
        out += ':';
    } else if constexpr (graph::link<U> != graph::Link::none) {
        graph::checkLink<U>();
        out += '&';
        out += static_cast<char>(graph::link<U>);
        describe<graph::Pointee<U>, U, Parents...>(out);
    } else if constexpr (std::is_same_v<U, bool>) {
        out += 'b';
    } else if constexpr (std::is_same_v<U, char>) {
        out += 'c';
    } else if constexpr (std::is_enum_v<U>) {
        out += 'e';
        describe<std::underlying_type_t<U>>(out);
    } else if constexpr (std::is_arithmetic_v<U>) {
        if constexpr (std::is_integral_v<U>) {
            static_assert(std::numeric_limits<U>::digits + std::is_signed_v<U> == sizeof(U) * 8);
            out += std::is_signed_v<U> ? 'i' : 'u';
        } else {
            static_assert(std::numeric_limits<U>::is_iec559 && (sizeof(U) == 4 || sizeof(U) == 8),
                          "Use IEEE-754 float or double");
            out += 'f';
        }
        out += static_cast<char>(sizeof(U));
    } else if constexpr (std::is_same_v<U, std::string>) {
        out += 's';
    } else if constexpr (requires { Embedded<U>::tag; }) {
        out += Embedded<U>::tag;
    } else if constexpr (array<U>) {
        out += 'a';
        if constexpr (std::is_bounded_array_v<U>) out += std::to_string(std::extent_v<U>);
        else out += std::to_string(std::tuple_size_v<U>);
        out += ':';
        describe<decltype(std::declval<U&>()[0]), U, Parents...>(out);
    } else if constexpr (instanceOf<U, std::vector> || instanceOf<U, std::optional>) {
        out += instanceOf<U, std::vector> ? 'v' : '?';
        describe<typename U::value_type, U, Parents...>(out);
    } else if constexpr (mapping<U>) {
        out += instanceOf<U, std::map> ? 'm' : 'M';
        describe<typename U::key_type, U, Parents...>(out);
        describe<typename U::mapped_type, U, Parents...>(out);
    } else if constexpr (set<U>) {
        out += instanceOf<U, std::set> ? 't' : 'T';
        describe<typename U::key_type, U, Parents...>(out);
    } else {
        out += tuple<U> ? '(' : '{';
        if constexpr (requires { &U::type; }) {
            if constexpr (!std::is_member_pointer_v<decltype(&U::type)> &&
                          std::is_convertible_v<decltype(U::type), std::string_view>) {
                const std::string_view id = U::type;
                out += std::to_string(id.size());
                out += ':';
                out += id;
            }
        }
        auto members = [&]<class Tuple>(std::type_identity<Tuple>) {
            [&]<std::size_t... I>(std::index_sequence<I...>) {
                static_assert(tuple<U> || (std::is_lvalue_reference_v<std::tuple_element_t<I, Tuple>> && ...),
                              "fields() must return a tuple of references");
                (describe<std::tuple_element_t<I, Tuple>, U, Parents...>(out), ...);
            }(std::make_index_sequence<std::tuple_size_v<Tuple>>{});
        };
#if ALPHA_HAS_STATIC_REFLECTION
        if constexpr (reflected<U>) {
            static constexpr auto list = reflectedMembers<U>();
            template for (constexpr auto member : list) {
                using Field = [:std::meta::type_of(member):];
                if constexpr (std::is_lvalue_reference_v<Field>)
                    describe<std::reference_wrapper<std::remove_reference_t<Field>>, U, Parents...>(out);
                else describe<Field, U, Parents...>(out);
            }
        } else
#endif
        if constexpr (tuple<U>) members(std::type_identity<U>{});
        else members(std::type_identity<decltype(fields(std::declval<U&>()))>{});
        out += tuple<U> ? ')' : '}';
    }
}

template<class T> std::string header() {
    std::string result = "AES\1";
    describe<T>(result);
    return result;
}

struct Limits {
    std::size_t elements = maxElements;
    std::size_t nesting{};
    std::size_t memory = 256u << 20;

    [[nodiscard]] Status charge(std::size_t count, std::size_t size) {
        if (size && count > memory / size) return fail("Decoded data too large");
        memory -= count * size;
        return {};
    }
};

struct Writer {
    std::string bytes;
    Limits limits{};
    graph::Output<std::string>* objects{};
    [[nodiscard]] Status append(std::string_view data) {
        if (bytes.size() > maxBytes || data.size() > maxBytes - bytes.size())
            return fail("Archive too large");
        bytes.append(data);
        return {};
    }
    template<class T> [[nodiscard]] Status number(const T& value) {
        auto raw = std::bit_cast<std::array<char, sizeof(T)>>(value);
        if constexpr (std::endian::native == std::endian::big) std::reverse(raw.begin(), raw.end());
        return append({raw.data(), raw.size()});
    }
};

struct GraphReader {
    graph::Input objects;
    std::vector<std::string_view> payloads;
};

struct Reader {
    std::string_view bytes;
    Limits limits{};
    GraphReader* graphData{};
    [[nodiscard]] Result<std::string_view> take(std::size_t n) {
        if (n > bytes.size()) return fail("Truncated archive");
        auto data = bytes.substr(0, n);
        bytes.remove_prefix(n);
        return data;
    }
    template<class T> [[nodiscard]] Status number(T& value) {
        std::array<char, sizeof(T)> raw;
        auto data = take(raw.size());
        if (!data) return std::unexpected(std::move(data).error());
        data->copy(raw.data(), raw.size());
        if constexpr (std::endian::native == std::endian::big) std::reverse(raw.begin(), raw.end());
        value = std::bit_cast<T>(raw);
        return {};
    }
};

template<class Tuple, class F> [[nodiscard]] Status visitTuple(Tuple&& tupleValue, F&& visit) {
    return std::apply([&](auto&... items) {
        Status status;
        (void)((status = visit(items)) && ...);
        return status;
    }, std::forward<Tuple>(tupleValue));
}

template<class T> [[nodiscard]] Result<T> decode(Reader& io);

template<class Archive, class T> [[nodiscard]] Status transfer(Archive& io, T& value);

template<class T> Result<std::string> encodeNode(Writer& parent, const T& value) {
    Writer child{{}, parent.limits, parent.objects};
    if (auto status = transfer(child, value); !status) return std::unexpected(std::move(status).error());
    parent.limits = child.limits;
    auto& left = parent.objects->remaining;
    if (child.bytes.size() > left) return fail("Graph too large");
    left -= child.bytes.size();
    return std::move(child.bytes);
}

template<class T> Status decodeNode(Reader& parent, std::size_t index, graph::Slot& node) {
    if (auto status = parent.limits.charge(1, sizeof(T)); !status) return status;
    Reader child{parent.graphData->payloads[index], parent.limits, parent.graphData};
    if constexpr (graph::constructed<T>) {
        auto item = decode<T>(child);
        if (!item) return std::unexpected(std::move(item).error());
        node.create<T>(std::move(*item));
    } else {
        if (auto status = transfer(child, node.create<T>()); !status) return status;
    }
    if (!child.bytes.empty()) return fail("Trailing graph node data");
    parent.limits = child.limits;
    return {};
}

template<class T> Result<T> readLink(Reader& io, T* location = nullptr) {
    if (!io.graphData) return fail("Missing object graph");
    graph::Id id{};
    if (auto status = io.number(id); !status) return std::unexpected(std::move(status).error());
    return io.graphData->objects.edge<T>(id, [&]<class V>(std::size_t index, graph::Slot& node) {
        return decodeNode<V>(io, index, node);
    }, location);
}

template<class Archive, class T> [[nodiscard]] Status transfer(Archive& io, T& value) {
    using U = std::remove_cv_t<T>;
    constexpr bool reading = std::is_same_v<Archive, Reader>;
    if constexpr (graph::link<U> != graph::Link::none) {
        if constexpr (reading) {
            auto result = readLink<U>(io, std::addressof(value));
            if (!result) return std::unexpected(std::move(result).error());
            value = std::move(*result);
        } else {
            if (!io.objects) return fail("Missing object graph");
            auto id = io.objects->edge(value, [&](const auto& item) { return encodeNode(io, item); });
            if (!id) return std::unexpected(std::move(id).error());
            return io.number(*id);
        }
    } else if constexpr (std::is_same_v<U, bool>) {
        std::uint8_t flag{};
        if constexpr (!reading) flag = value;
        if (auto status = io.number(flag); !status) return status;
        if (flag > 1) return fail("Invalid boolean");
        if constexpr (reading) value = flag != 0;
    } else if constexpr (std::is_enum_v<U>) {
        std::underlying_type_t<U> raw{};
        if constexpr (!reading) raw = static_cast<std::underlying_type_t<U>>(value);
        if (auto status = transfer(io, raw); !status) return status;
        if constexpr (reading) value = static_cast<U>(raw);
    } else if constexpr (std::is_arithmetic_v<U>) {
        return io.number(value);
    } else if constexpr (requires { Embedded<U>::tag; }) {
        if constexpr (reading) {
            std::string bytes;
            if (auto status = transfer(io, bytes); !status) return status;
            auto decoded = Embedded<U>::decode(bytes);
            if (!decoded) return std::unexpected(std::move(decoded).error());
            value = std::move(*decoded);
        } else {
            auto bytes = Embedded<U>::encode(value);
            if (!bytes) return std::unexpected(std::move(bytes).error());
            return transfer(io, *bytes);
        }
    } else if constexpr (std::is_same_v<U, std::string> || instanceOf<U, std::vector> || mapping<U> || set<U>) {
        if (io.limits.nesting >= graph::maxDepth) return fail("Archive nested too deeply");
        struct Level {
            std::size_t& count;
            ~Level() { --count; }
        } level{io.limits.nesting};
        ++level.count;
        std::uint32_t count{};
        if constexpr (!reading) {
            if (value.size() > maxBytes) return fail("Container too large");
            count = static_cast<std::uint32_t>(value.size());
        }
        if (auto status = io.number(count); !status) return status;
        if constexpr (reading)
            if (count > io.bytes.size()) return fail("Invalid container length");
        if constexpr (std::is_same_v<U, std::string>) {
            if (auto status = io.limits.charge(count, 1); !status) return status;
            if constexpr (reading) {
                auto text = io.take(count);
                if (!text) return std::unexpected(std::move(text).error());
                value.assign(*text);
            } else return io.append(value);
        } else {
            if (count > io.limits.elements) return fail("Too many elements");
            io.limits.elements -= count;
            constexpr auto overhead = mapping<U> || set<U> ? 4 * sizeof(void*) : 0;
            constexpr auto width = sizeof(typename U::value_type) + overhead;
            if (auto status = io.limits.charge(count, width); !status) return status;
            if constexpr (!reading) {
                for (const auto& item : std::as_const(value)) {
                    if (auto status = transfer(io, item); !status) return status;
                }
            } else {
                value.clear();
                if constexpr (instanceOf<U, std::vector> && !std::same_as<typename U::value_type, bool> &&
                              !graph::constructed<typename U::value_type> &&
                              std::default_initializable<typename U::value_type>) {
                    if (io.graphData && io.graphData->objects.stableField) {
                        value.resize(count);
                        for (auto& item : value) if (auto status = transfer(io, item); !status) return status;
                        return {};
                    }
                }
                for (std::uint32_t i = 0; i < count; ++i) {
                    if constexpr (mapping<U>) {
                        auto key = decode<typename U::key_type>(io);
                        if (!key) return std::unexpected(std::move(key).error());
                        auto mapped = decode<typename U::mapped_type>(io);
                        if (!mapped) return std::unexpected(std::move(mapped).error());
                        if (!value.emplace(std::move(*key), std::move(*mapped)).second)
                            return fail("Duplicate map key");
                    } else {
                        auto item = decode<typename U::value_type>(io);
                        if (!item) return std::unexpected(std::move(item).error());
                        if constexpr (set<U>) {
                            if (!value.emplace(std::move(*item)).second)
                                return fail("Duplicate set element");
                        } else {
                            value.push_back(std::move(*item));
                        }
                    }
                }
            }
        }
    } else if constexpr (instanceOf<U, std::optional>) {
        bool present = value.has_value();
        if (auto status = transfer(io, present); !status) return status;
        if constexpr (reading) {
            if (!present) value.reset();
            else {
                if constexpr (!graph::constructed<typename U::value_type> &&
                              std::default_initializable<typename U::value_type>) {
                    if (io.graphData && io.graphData->objects.stableField)
                        return transfer(io, value.emplace());
                }
                auto child = decode<typename U::value_type>(io);
                if (!child) return std::unexpected(std::move(child).error());
                value.emplace(std::move(*child));
            }
        } else if (present) return transfer(io, *value);
    } else {
        auto empty = [&]() -> Status {
            std::uint8_t marker{};
            if (auto status = io.number(marker); !status) return status;
            if (marker) return fail("Invalid empty value");
            return {};
        };
        if constexpr (array<U>) {
            if (std::size(value) == 0) return empty();
            for (auto& item : value) {
                if (auto status = transfer(io, item); !status) return status;
            }
#if ALPHA_HAS_STATIC_REFLECTION
        } else if constexpr (reading && constructRecord<U>) {
            auto record = decode<U>(io);
            if (!record) return std::unexpected(std::move(record).error());
            value = std::move(*record);
        } else if constexpr (reflected<U>) {
            static constexpr auto list = reflectedMembers<U>();
            if constexpr (list.empty()) return empty();
            template for (constexpr auto member : list) {
                if constexpr (std::is_lvalue_reference_v<FieldType<member>>) {
                    auto ref = std::ref(value.[:member:]);
                    if (auto status = transfer(io, ref); !status) return status;
                } else if (auto status = transfer(io, value.[:member:]); !status) return status;
            }
#endif
        } else {
            auto visit = [&](auto&& items) -> Status {
                if constexpr (std::tuple_size_v<std::remove_cvref_t<decltype(items)>> == 0) return empty();
                else return visitTuple(items, [&](auto& item) { return transfer(io, item); });
            };
            if constexpr (tuple<U>) return visit(value);
            else return visit(fields(value));
        }
    }
    return {};
}

template<class T> [[nodiscard]] Result<T> decode(Reader& io) {
    graph::Input::Scope temporary(io.graphData ? &io.graphData->objects : nullptr, false);
    if constexpr (graph::link<T> == graph::Link::reference) return readLink<T>(io);
    else
#if ALPHA_HAS_STATIC_REFLECTION
    if constexpr (constructRecord<T> || constructElements<T>) {
        if constexpr (arity<T>() == 0) {
            std::uint8_t marker{};
            if (auto status = io.number(marker); !status) return std::unexpected(std::move(status).error());
            if (marker) return fail("Invalid empty value");
        }
        return construct<T>([&]<class Field, std::size_t>(auto& field, auto& after) -> Status {
            if constexpr (graph::link<Field> != graph::Link::none) {
                if (!io.graphData) return fail("Missing graph for constructor");
                graph::Id id{};
                if (auto status = io.number(id); !status) return status;
                return io.graphData->objects.argument(id, [&]<class V>(std::size_t index, graph::Slot& node) {
                    return decodeNode<V>(io, index, node);
                }, field, after);
            } else {
                auto child = decode<Field>(io);
                if (!child) return std::unexpected(std::move(child).error());
                field.emplace(std::move(*child));
                return {};
            }
        });
    } else
#endif
    {
        T result{};
        if (auto status = transfer(io, result); !status) return std::unexpected(std::move(status).error());
        return result;
    }
}

template<class T> Result<std::shared_ptr<T>> decodeGraph(Reader& io, bool stable) {
    GraphReader table;
    io.graphData = &table;
    graph::Id count{};
    if (auto status = io.number(count); !status) return std::unexpected(std::move(status).error());
    if (!count || count > graph::maxNodes || count > io.bytes.size() / 6)
        return fail("Invalid graph size");
    if (auto status = io.limits.charge(count, sizeof(graph::Slot) + sizeof(std::string_view)); !status)
        return std::unexpected(std::move(status).error());
    table.objects.nodes.reserve(count);
    table.payloads.reserve(count);
    for (graph::Id i = 0; i < count; ++i) {
        std::uint8_t mode{};
        std::uint32_t length{};
        if (!io.number(mode) || !io.number(length) || !length) return fail("Invalid graph node");
        if (auto status = table.objects.add(mode); !status) return std::unexpected(std::move(status).error());
        auto data = io.take(length);
        if (!data) return std::unexpected(std::move(data).error());
        if (mode == std::to_underlying(graph::Owner::alias)) {
            if (length % sizeof(graph::Id) || length / sizeof(graph::Id) > graph::maxDepth)
                return fail("Invalid graph route size");
            Reader route{*data};
            graph::Path path(length / sizeof(graph::Id));
            for (auto& part : path)
                if (auto status = route.number(part); !status) return std::unexpected(std::move(status).error());
            if (auto status = table.objects.route(std::move(path)); !status)
                return std::unexpected(std::move(status).error());
        }
        table.payloads.push_back(*data);
    }
    if (!io.bytes.empty()) return fail("Trailing graph data");
    return table.objects.root<T>(stable, [&]<class V>(std::size_t index, graph::Slot& node) {
        return decodeNode<V>(io, index, node);
    });
}

}

template<class T> [[nodiscard]] Result<std::string> serialize(const T& value, std::span<const void* const> excluded = {}) {
    binary::Writer io{binary::header<T>()};
    if constexpr (binary::shape<T>() != binary::Shape::value) {
        graph::Output<std::string> table;
        table.excluded = excluded;
        io.objects = &table;
        auto root = table.visit<graph::Link::none>(std::addressof(value), [&](const auto& item) { return binary::encodeNode(io, item); });
        if (!root) return std::unexpected(std::move(root).error());
        if (auto status = table.finalize(); !status) return std::unexpected(std::move(status).error());
        if (!io.number(graph::Id(table.nodes.size()))) return fail("Graph too large");
        for (auto& node : table.nodes) {
            if (node.owner == graph::Owner::alias) {
                if (!io.number(std::to_underlying(node.owner)) ||
                    !io.number(std::uint32_t(node.alias.size() * sizeof(graph::Id)))) return fail("Graph too large");
                for (const auto part : node.alias)
                    if (auto status = io.number(part); !status) return std::unexpected(std::move(status).error());
                continue;
            }
            if (!io.number(std::to_underlying(node.owner)) || !io.number(std::uint32_t(node.value.size())) ||
                !io.append(node.value)) return fail("Graph too large");
        }
    } else if (auto status = binary::transfer(io, value); !status)
        return std::unexpected(std::move(status).error());
    return std::move(io.bytes);
}

template<class T> [[nodiscard]] Result<T> deserialize(std::string_view bytes) {
    if (bytes.size() > binary::maxBytes) return fail("Archive too large");
    const auto header = binary::header<T>();
    if (!bytes.starts_with(header)) return fail("Wrong archive type or version");
    binary::Reader io{bytes.substr(header.size())};
    if constexpr (binary::shape<T>() != binary::Shape::value) {
        auto root = binary::decodeGraph<T>(io, false);
        if (!root) return std::unexpected(std::move(root).error());
        return std::move(**root);
    }
    auto result = binary::decode<T>(io);
    if (!result) return result;
    if (!io.bytes.empty()) return fail("Trailing archive data");
    return result;
}

template<class T> [[nodiscard]] Result<std::shared_ptr<T>> deserializeShared(std::string_view bytes) {
    if constexpr (binary::shape<T>() == binary::Shape::value) {
        auto result = deserialize<T>(bytes);
        if (!result) return std::unexpected(std::move(result).error());
        return std::make_shared<T>(std::move(*result));
    } else {
        if (bytes.size() > binary::maxBytes) return fail("Archive too large");
        const auto header = binary::header<T>();
        if (!bytes.starts_with(header)) return fail("Wrong archive type or version");
        binary::Reader io{bytes.substr(header.size())};
        return binary::decodeGraph<T>(io, true);
    }
}

}
