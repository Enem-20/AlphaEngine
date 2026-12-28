#pragma once

#include <Alpha/Json/Json.hpp>
#include <Alpha/Engine/Serialization.hpp>

#include <cmath>

namespace Alpha::Engine {

using Value = Alpha::Json::Value;

template<> struct binary::Embedded<Value> {
    static constexpr char tag = 'j';
    [[nodiscard]] static Result<std::string> encode(const Value& value) {
        return Json::Codec{}.serialize(value);
    }
    [[nodiscard]] static Result<Value> decode(std::string_view bytes) {
        return Json::Codec{}.parse(bytes);
    }
};

#if !ALPHA_HAS_STATIC_REFLECTION && ALPHA_DOCUMENT_FORMATS
template<class T> [[nodiscard]] Result<Value> toValue(const T& input, std::span<const void* const> excluded = {});
template<class T> [[nodiscard]] Result<T> fromValue(const Value& value);
template<class T> [[nodiscard]] Result<std::shared_ptr<T>> fromValueShared(const Value& value);
#else
namespace detail::document {

template<class T>
concept Mapped = requires(T& target, const T& source, typename T::DocumentForm form) {
    { source.documentForm() } -> std::same_as<typename T::DocumentForm>;
    { target.readDocumentForm(std::move(form)) } -> std::same_as<Status>;
};

using Json::Array;
using Json::Object;

template<class T> concept StringMap =
    binary::mapping<T> && std::same_as<typename T::key_type, std::string>;

inline constexpr auto objectEntrySize = sizeof(Object::value_type) + 4 * sizeof(void*);

template<class T> auto fieldRefs(T& value) {
    auto fields = binary::fields(value);
    using Tuple = decltype(fields);
    static_assert([]<std::size_t... I>(std::index_sequence<I...>) {
        return (std::is_lvalue_reference_v<std::tuple_element_t<I, Tuple>> && ...);
    }(std::make_index_sequence<std::tuple_size_v<Tuple>>{}), "fields() must return a tuple of references");
    return fields;
}

template<class T> inline constexpr bool nullable =
    binary::instanceOf<T, std::optional> || std::same_as<T, Value> || std::same_as<T, std::nullptr_t>;

template<class T> [[nodiscard]] Result<T> integer(const Value& value) {
    using I = std::conditional_t<std::is_signed_v<T>, std::make_signed_t<T>, std::make_unsigned_t<T>>;
    if (const auto* n = value.getIf<std::int64_t>(); n && std::in_range<I>(*n))
        return static_cast<T>(*n);
    if (const auto* n = value.getIf<std::uint64_t>(); n && std::in_range<I>(*n))
        return static_cast<T>(*n);
    return fail("Expected an integer in the target range");
}

template<class T> [[nodiscard]] Result<T> floating(const Value& value) {
    if (const auto* d = value.getIf<double>()) {
        if (!std::isfinite(*d) || std::abs(*d) > std::numeric_limits<T>::max())
            return fail("Floating point value out of range");
        const auto result = static_cast<T>(*d);
        if (*d != 0 && result == 0) return fail("Floating point underflow");
        return result;
    }
    bool negative = false;
    std::uint64_t magnitude{};
    if (const auto* n = value.getIf<std::int64_t>()) {
        negative = *n < 0;
        const auto bits = static_cast<std::uint64_t>(*n);
        magnitude = negative ? 0 - bits : bits;
    } else if (const auto* u = value.getIf<std::uint64_t>()) {
        magnitude = *u;
    } else return fail("Expected a number");
    if (std::bit_width(magnitude) > std::numeric_limits<T>::digits + std::countr_zero(magnitude))
        return fail("Lossy integer conversion");
    const auto result = static_cast<T>(magnitude);
    return negative ? -result : result;
}

struct Document {
    graph::Output<Value>* output{};
    graph::Input* inputGraph{};
    const Array* nodes{};
    binary::Limits budget;
    std::size_t remaining = binary::maxBytes;

    [[nodiscard]] Status text(std::string_view s) {
        if (s.size() > remaining) return fail("Document strings too large");
        remaining -= s.size();
        return budget.charge(s.size(), 1);
    }

    [[nodiscard]] Status container(std::size_t depth, std::size_t count, std::size_t width = sizeof(Value)) {
        if (depth >= Json::maxDepth) return fail("Document nested too deeply");
        if (count > budget.elements) return fail("Too many document elements");
        budget.elements -= count;
        return budget.charge(count, std::max(width, sizeof(Value)));
    }

    [[nodiscard]] Status validate(const Value& node, std::size_t depth) {
        if (const auto* object = node.getIf<Object>()) {
            if (auto status = container(depth, object->size(), objectEntrySize); !status) return status;
            for (const auto& [key, child] : *object) {
                if (auto status = text(key); !status) return status;
                if (auto status = validate(child, depth + 1); !status) return status;
            }
        } else if (const auto* array = node.getIf<Array>()) {
            if (auto status = container(depth, array->size()); !status) return status;
            for (const auto& child : *array) {
                if (auto status = validate(child, depth + 1); !status) return status;
            }
        } else if (const auto* s = node.getIf<std::string>()) {
            return text(*s);
        } else if (const auto* d = node.getIf<double>(); d && !std::isfinite(*d)) {
            return fail("Non-finite document number");
        } else if (node.data.valueless_by_exception()) {
            return fail("Invalid document value");
        }
        return {};
    }

    template<class T> [[nodiscard]] Result<Value> write(const T& input, std::size_t depth) {
        if constexpr (graph::link<T> != graph::Link::none) {
            if (!output) return fail("Missing object graph");
            auto id = output->edge(input, [&](const auto& item) { return write(item, 3); });
            if (!id) return std::unexpected(std::move(id).error());
            return Value(*id);
        } else if constexpr (Mapped<T>) {
            return write(input.documentForm(), depth);
        } else if constexpr (std::same_as<T, Value>) {
            if (auto status = validate(input, depth); !status)
                return std::unexpected(std::move(status).error());
            return input;
        } else if constexpr (std::same_as<T, std::nullptr_t> || std::integral<T>) {
            return Value(input);
        } else if constexpr (std::is_enum_v<T>) {
            return Value(std::to_underlying(input));
        } else if constexpr (std::floating_point<T>) {
            static_assert(sizeof(T) <= sizeof(double), "Use float or double for documents");
            if (!std::isfinite(input)) return fail("Non-finite document number");
            return Value(static_cast<double>(input));
        } else if constexpr (std::same_as<T, std::string>) {
            if (auto status = text(input); !status)
                return std::unexpected(std::move(status).error());
            return Value(input);
        } else if constexpr (binary::instanceOf<T, std::optional>) {
            if (!input) return nullptr;
            if constexpr (nullable<typename T::value_type>) return write(std::tie(*input), depth);
            else return write(*input, depth);
        } else if constexpr (StringMap<T>) {
            if (auto status = container(depth, input.size(), objectEntrySize); !status)
                return std::unexpected(std::move(status).error());
            Object object;
            for (const auto& [key, item] : input) {
                if (auto status = text(key); !status)
                    return std::unexpected(std::move(status).error());
                auto child = write(item, depth + 1);
                if (!child) return child;
                object.emplace(key, std::move(*child));
            }
            return object;
        } else if constexpr (binary::array<T> || binary::Container<T> || binary::tuple<T>) {
            Array array;
            auto append = [&](const auto& item) -> Status {
                auto child = write(item, depth + 1);
                if (!child) return std::unexpected(std::move(child).error());
                array.push_back(std::move(*child));
                return {};
            };
            if constexpr (binary::tuple<T>) {
                if (auto status = container(depth, std::tuple_size_v<T>); !status)
                    return std::unexpected(std::move(status).error());
                if (auto status = binary::visitTuple(input, append); !status)
                    return std::unexpected(std::move(status).error());
            } else {
                if (auto status = container(depth, std::size(input)); !status)
                    return std::unexpected(std::move(status).error());
                array.reserve(std::size(input));
                for (const auto& item : input) {
                    if (auto status = append(item); !status)
                        return std::unexpected(std::move(status).error());
                }
            }
            return array;
        } else if constexpr (binary::reflected<T>) {
            static constexpr auto members = binary::reflectedMembers<T>();
            if (auto status = container(depth, members.size(), objectEntrySize); !status)
                return std::unexpected(std::move(status).error());
            Object object;
            template for (constexpr auto member : members) {
                constexpr auto key = std::meta::identifier_of(member);
                if (auto status = text(key); !status)
                    return std::unexpected(std::move(status).error());
                auto child = [&] {
                    if constexpr (std::is_lvalue_reference_v<binary::FieldType<member>>)
                        return write(std::ref(input.[:member:]), depth + 1);
                    else return write(input.[:member:], depth + 1);
                }();
                if (!child) return child;
                object.emplace(key, std::move(*child));
            }
            return object;
        } else {
            return write(fieldRefs(input), depth);
        }
    }

    template<class T> [[nodiscard]] Status record(const Value& node, std::size_t depth) {
        const auto* object = node.getIf<Object>();
        if (!object) return fail("Expected an object");
        if (auto status = container(depth, object->size()); !status) return status;
        if (object->size() != binary::reflectedMembers<T>().size()) return fail("Wrong property count");
        return {};
    }

    [[nodiscard]] Result<const Value*> field(const Value& node, std::string_view name) {
        if (auto status = text(name); !status) return std::unexpected(std::move(status).error());
        if (const auto* child = node.find(name)) return child;
        return fail("Missing property " + std::string(name));
    }

    template<class T> Status decodeNode(std::size_t index, graph::Slot& slot) {
        if (auto status = budget.charge(1, sizeof(T)); !status) return status;
        const auto& body = (*(*nodes)[index].getIf<Array>())[1];
        if constexpr (graph::constructed<T>) {
            auto item = decode<T>(body, 3);
            if (!item) return std::unexpected(std::move(item).error());
            slot.create<T>(std::move(*item));
            return {};
        } else return read(body, slot.create<T>(), 3);
    }

    template<class Field> Status argument(const Value& node, std::size_t depth, std::optional<Field>& field,
                                          std::vector<std::function<Status()>>& after) {
        if constexpr (graph::link<Field> != graph::Link::none) {
            if (!inputGraph) return fail("Missing graph for constructor");
            auto id = integer<graph::Id>(node);
            if (!id) return std::unexpected(std::move(id).error());
            return inputGraph->argument(*id, [&]<class V>(std::size_t index, graph::Slot& slot) {
                return decodeNode<V>(index, slot);
            }, field, after);
        } else {
            auto child = decode<Field>(node, depth);
            if (!child) return std::unexpected(std::move(child).error());
            field.emplace(std::move(*child));
            return {};
        }
    }

    template<class T> [[nodiscard]] Result<T> decode(const Value& node, std::size_t depth, T* location = nullptr) {
        graph::Input::Scope temporary(location ? nullptr : inputGraph, false);
        if constexpr (graph::link<T> != graph::Link::none) {
            if (!inputGraph) return fail("Missing object graph");
            auto id = integer<graph::Id>(node);
            if (!id) return std::unexpected(std::move(id).error());
            return inputGraph->edge<T>(*id, [&]<class V>(std::size_t index, graph::Slot& slot) {
                return decodeNode<V>(index, slot);
            }, location);
        } else if constexpr (binary::constructElements<T>) {
            const auto* array = node.getIf<Array>();
            if (!array || array->size() != std::tuple_size_v<T>) return fail("Wrong sequence length");
            if (auto status = container(depth, array->size()); !status)
                return std::unexpected(std::move(status).error());
            return binary::construct<T>([&]<class Field, std::size_t i>(auto& out, auto& after) {
                return argument<Field>((*array)[i], depth + 1, out, after);
            });
        } else if constexpr (binary::constructRecord<T>) {
            if (auto status = record<T>(node, depth); !status) return std::unexpected(std::move(status).error());
            return binary::construct<T>([&]<class Field, std::size_t i>(auto& out, auto& after) -> Status {
                constexpr auto member = binary::reflectedMembers<T>()[i];
                auto child = field(node, std::meta::identifier_of(member));
                if (!child) return std::unexpected(std::move(child).error());
                return argument<Field>(**child, depth + 1, out, after);
            });
        } else {
            T out{};
            if (auto status = read(node, out, depth); !status) return std::unexpected(std::move(status).error());
            return out;
        }
    }

    template<class T> [[nodiscard]] Status read(const Value& node, T& out, std::size_t depth) {
        if constexpr (Mapped<T>) {
            typename T::DocumentForm form{};
            if (auto result = read(node, form, depth); !result) return result;
            return out.readDocumentForm(std::move(form));
        } else if constexpr (std::same_as<T, Value>) {
            if (auto status = validate(node, depth); !status) return status;
            out = node;
        } else if constexpr (std::same_as<T, std::nullptr_t>) {
            if (!node.getIf<T>()) return fail("Expected null");
            out = nullptr;
        } else if constexpr (std::same_as<T, bool>) {
            const auto* flag = node.getIf<bool>();
            if (!flag) return fail("Expected a boolean");
            out = *flag;
        } else if constexpr (std::integral<T>) {
            auto number = integer<T>(node);
            if (!number) return std::unexpected(std::move(number).error());
            out = *number;
        } else if constexpr (std::is_enum_v<T>) {
            std::underlying_type_t<T> raw{};
            if (auto status = read(node, raw, depth); !status) return status;
            if constexpr (requires { T{raw}; }) out = T{raw};
            else {
                static constexpr auto entries = std::define_static_array(std::meta::enumerators_of(^^T));
                template for (constexpr auto entry : entries) {
                    if (std::to_underlying([:entry:]) == raw) {
                        out = [:entry:];
                        return {};
                    }
                }
                return fail("Unknown enum value");
            }
        } else if constexpr (std::floating_point<T>) {
            auto number = floating<T>(node);
            if (!number) return std::unexpected(std::move(number).error());
            out = *number;
        } else if constexpr (std::same_as<T, std::string>) {
            const auto* s = node.getIf<std::string>();
            if (!s) return fail("Expected a string");
            if (auto status = text(*s); !status) return status;
            out = *s;
        } else if constexpr (binary::instanceOf<T, std::optional>) {
            if (node.getIf<std::nullptr_t>()) out.reset();
            else if constexpr (nullable<typename T::value_type>) {
                auto wrapped = std::tie(out.emplace());
                return read(node, wrapped, depth);
            } else {
                if constexpr (!graph::constructed<typename T::value_type> &&
                              std::default_initializable<typename T::value_type>) {
                    if (inputGraph && inputGraph->stableField)
                        return read(node, out.emplace(), depth);
                }
                auto child = decode<typename T::value_type>(node, depth);
                if (!child) return std::unexpected(std::move(child).error());
                out.emplace(std::move(*child));
            }
        } else if constexpr (StringMap<T>) {
            const auto* object = node.getIf<Object>();
            if (!object) return fail("Expected an object");
            if (auto status = container(depth, object->size(), binary::elementCost<T>); !status) return status;
            out.clear();
            for (const auto& [key, child] : *object) {
                if (auto status = text(key); !status) return status;
                auto item = decode<typename T::mapped_type>(child, depth + 1);
                if (!item) return std::unexpected(std::move(item).error());
                out.emplace(key, std::move(*item));
            }
        } else if constexpr (binary::Container<T>) {
            const auto* array = node.getIf<Array>();
            if (!array) return fail("Expected an array");
            if (auto status = container(depth, array->size(), binary::elementCost<T>); !status) return status;
            out.clear();
            if constexpr (binary::sequence<T>) {
                if constexpr (requires { out.resize(array->size()); } && !std::same_as<typename T::value_type, bool> &&
                              !graph::constructed<typename T::value_type> &&
                              std::default_initializable<typename T::value_type>) {
                    if (inputGraph && inputGraph->stableField) {
                        out.resize(array->size());
                        auto next = array->begin();
                        for (auto& item : out)
                            if (auto status = read(*next++, item, depth + 1); !status) return status;
                        return {};
                    }
                }
                if constexpr (requires { out.reserve(array->size()); }) out.reserve(array->size());
            }
            for (const auto& child : *array) {
                if constexpr (binary::mapping<T>) {
                    auto item = decode<std::pair<typename T::key_type, typename T::mapped_type>>(child, depth + 1);
                    if (!item) return std::unexpected(std::move(item).error());
                    if (!out.emplace(std::move(*item)).second) return fail("Duplicate map key");
                } else {
                    auto item = decode<typename T::value_type>(child, depth + 1);
                    if (!item) return std::unexpected(std::move(item).error());
                    if constexpr (binary::set<T>) {
                        if (!out.emplace(std::move(*item)).second) return fail("Duplicate set element");
                    } else out.push_back(std::move(*item));
                }
            }
        } else if constexpr (binary::array<T> || binary::tuple<T>) {
            const auto* array = node.getIf<Array>();
            if (!array) return fail("Expected a fixed-size array");
            if (auto status = container(depth, array->size()); !status) return status;
            std::size_t i = 0;
            auto next = [&](auto& item) { return read((*array)[i++], item, depth + 1); };
            if constexpr (binary::array<T>) {
                if (array->size() != std::size(out)) return fail("Wrong array length");
                for (auto& item : out) {
                    if (auto status = next(item); !status) return status;
                }
            } else {
                if (array->size() != std::tuple_size_v<T>) return fail("Wrong tuple length");
                return binary::visitTuple(out, next);
            }
        } else if constexpr (binary::constructRecord<T> || graph::link<T> != graph::Link::none) {
            auto item = decode<T>(node, depth, std::addressof(out));
            if (!item) return std::unexpected(std::move(item).error());
            out = std::move(*item);
        } else if constexpr (binary::reflected<T>) {
            if (auto status = record<T>(node, depth); !status) return status;
            static constexpr auto members = binary::reflectedMembers<T>();
            template for (constexpr auto member : members) {
                auto child = field(node, std::meta::identifier_of(member));
                if (!child) return std::unexpected(std::move(child).error());
                if (auto status = read(**child, out.[:member:], depth + 1); !status) return status;
            }
        } else {
            auto fields = fieldRefs(out);
            return read(node, fields, depth);
        }
        return {};
    }

    template<class T> Result<Value> encodeGraph(const T& value, std::span<const void* const> excluded) {
        graph::Output<Value> table;
        table.excluded = excluded;
        output = &table;
        auto root = table.visit<graph::Link::none>(std::addressof(value),
            [&](const auto& item) { return write(item, 3); });
        if (!root) return std::unexpected(std::move(root).error());
        if (auto status = table.finalize(); !status) return std::unexpected(std::move(status).error());
        if (auto status = container(1, table.nodes.size(), 3 * sizeof(Value)); !status)
            return std::unexpected(std::move(status).error());
        Array items;
        items.reserve(table.nodes.size());
        for (auto& node : table.nodes) {
            Array pair;
            pair.reserve(2);
            pair.emplace_back(std::to_underlying(node.owner));
            if (node.owner == graph::Owner::alias) {
                if (auto status = container(3, node.alias.size()); !status)
                    return std::unexpected(std::move(status).error());
                pair.emplace_back(Array(node.alias.begin(), node.alias.end()));
            } else pair.emplace_back(std::move(node.value));
            items.emplace_back(std::move(pair));
        }
        Object result;
        result.emplace("$graph", 1);
        result.emplace("nodes", std::move(items));
        return result;
    }

    template<class T> Result<std::shared_ptr<T>> decodeGraph(const Value& value, bool stable) {
        const auto* object = value.getIf<Object>();
        const auto* version = value.find("$graph");
        const auto* entries = value.find("nodes");
        if (!object || object->size() != 2 || !version || integer<int>(*version) != 1 || !entries)
            return fail("Invalid graph envelope");
        nodes = entries->getIf<Array>();
        if (!nodes || nodes->empty() || nodes->size() > graph::maxNodes) return fail("Invalid graph size");
        if (auto status = container(1, nodes->size(), sizeof(graph::Slot)); !status)
            return std::unexpected(std::move(status).error());
        graph::Input table;
        inputGraph = &table;
        table.nodes.reserve(nodes->size());
        for (const auto& item : *nodes) {
            const auto* pair = item.getIf<Array>();
            if (!pair || pair->size() != 2) return fail("Invalid graph node");
            auto mode = integer<std::uint8_t>((*pair)[0]);
            if (!mode) return std::unexpected(std::move(mode).error());
            if (auto status = table.add(*mode); !status) return std::unexpected(std::move(status).error());
            if (*mode == std::to_underlying(graph::Owner::alias)) {
                const auto* route = (*pair)[1].getIf<Array>();
                if (!route || route->size() > graph::maxDepth) return fail("Invalid graph route size");
                if (auto status = container(3, route->size()); !status)
                    return std::unexpected(std::move(status).error());
                graph::Path path;
                path.reserve(route->size());
                for (const auto& number : *route) {
                    auto id = integer<graph::Id>(number);
                    if (!id) return std::unexpected(std::move(id).error());
                    path.push_back(*id);
                }
                if (auto status = table.route(std::move(path)); !status)
                    return std::unexpected(std::move(status).error());
            }
        }
        return table.root<T>(stable, [&]<class V>(std::size_t index, graph::Slot& slot) {
            return decodeNode<V>(index, slot);
        });
    }
};

}

template<class T> [[nodiscard]] Result<Value> toValue(const T& input, std::span<const void* const> excluded = {}) {
    if constexpr (binary::shape<T>() != binary::Shape::value)
        return detail::document::Document{}.encodeGraph(input, excluded);
    else return detail::document::Document{}.write(input, 0);
}

template<class T> [[nodiscard]] Result<T> fromValue(const Value& value) {
    if constexpr (binary::shape<T>() != binary::Shape::value) {
        auto root = detail::document::Document{}.decodeGraph<T>(value, false);
        if (!root) return std::unexpected(std::move(root).error());
        return std::move(**root);
    } else return detail::document::Document{}.decode<T>(value, 0);
}

template<class T> [[nodiscard]] Result<std::shared_ptr<T>> fromValueShared(const Value& value) {
    if constexpr (binary::shape<T>() != binary::Shape::value)
        return detail::document::Document{}.decodeGraph<T>(value, true);
    else {
        auto item = fromValue<T>(value);
        if (!item) return std::unexpected(std::move(item).error());
        return std::make_shared<T>(std::move(*item));
    }
}
#endif

}
