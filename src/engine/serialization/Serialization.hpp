#pragma once
#include <Alpha/Engine/detail/BinarySchema.hpp>
#include <Alpha/Engine/detail/BinaryStream.hpp>
#include <cstring>

namespace Alpha::Engine {
namespace binary {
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

// The archive uses little-endian integers. Only copy a contiguous block when
// every byte is significant and the scalar codec would emit exactly these bytes.
template<class T> inline constexpr bool integerBlock = [] {
    if constexpr (std::is_integral_v<T> && !std::is_volatile_v<T> && !std::same_as<std::remove_cv_t<T>, bool>)
        return std::endian::native == std::endian::little && std::has_unique_object_representations_v<T>;
    else return false;
}();

template<class Archive, class T> Status transferBlock(Archive& io, T* data, std::size_t count) {
    static_assert(integerBlock<T>);
    if (!count) return {};
    if (count > maxBytes / sizeof(T)) return fail("Archive too large");
    const auto bytes = count * sizeof(T);
    if constexpr (std::is_same_v<Archive, Reader>) {
        auto source = io.take(bytes);
        if (!source) return std::unexpected(std::move(source).error());
        std::memcpy(data, source->data(), bytes);
        return {};
    } else return io.append({reinterpret_cast<const char*>(data), bytes});
}

template<class U> Status readItems(Reader& io, U& value, std::uint32_t count) {
    value.clear();
    if constexpr (sequence<U> && std::is_arithmetic_v<typename U::value_type>) {
        if (count > io.bytes.size() / sizeof(typename U::value_type)) return fail("Invalid vector length");
        if constexpr (instanceOf<U, std::vector> && integerBlock<typename U::value_type>) {
            value.resize(count);
            return transferBlock(io, value.data(), count);
        }
        if constexpr (requires { value.reserve(count); }) value.reserve(count);
    }
    if constexpr (sequence<U> && requires { value.resize(count); } && !std::same_as<typename U::value_type, bool> &&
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
    return {};
}

template<class Archive, class T> Status transferContainer(Archive& io, T& value) {
    using U = std::remove_cv_t<T>;
    constexpr bool reading = std::is_same_v<Archive, Reader>;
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
        if (auto status = io.limits.charge(count, elementCost<U>); !status) return status;
        if constexpr (!reading) {
            if constexpr (instanceOf<U, std::vector> && integerBlock<typename U::value_type>)
                return transferBlock(io, value.data(), count);
            for (const auto& item : std::as_const(value)) {
                if (auto status = transfer(io, item); !status) return status;
            }
        } else {
            return readItems(io, value, count);
        }
    }
    return {};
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
    } else if constexpr (std::is_same_v<U, std::string> || Container<U>) {
        return transferContainer(io, value);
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
            if constexpr (integerBlock<std::remove_reference_t<decltype(*std::data(value))>>)
                return transferBlock(io, std::data(value), std::size(value));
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
    if (auto status = readGraphTable(io, table); !status) return std::unexpected(std::move(status).error());
    return table.objects.root<T>(stable, [&]<class V>(std::size_t index, graph::Slot& node) {
        return decodeNode<V>(io, index, node);
    });
}

}

template<class T> [[nodiscard]] Result<std::string> serialize(const T& value, std::span<const void* const> excluded = {}) {
    binary::Writer io{std::string(binary::archiveHeader<T>())};
    if constexpr (binary::shape<T>() != binary::Shape::value) {
        graph::Output<std::string> table;
        table.excluded = excluded;
        io.objects = &table;
        auto root = table.visit<graph::Link::none>(std::addressof(value), [&](const auto& item) { return binary::encodeNode(io, item); });
        if (!root) return std::unexpected(std::move(root).error());
        if (auto status = table.finalize(); !status) return std::unexpected(std::move(status).error());
        if (auto status = binary::writeGraphTable(io, table); !status)
            return std::unexpected(std::move(status).error());
    } else if (auto status = binary::transfer(io, value); !status)
        return std::unexpected(std::move(status).error());
    return std::move(io.bytes);
}

template<class T> [[nodiscard]] Result<T> deserialize(std::string_view bytes) {
    binary::Reader io{bytes};
    if (auto status = binary::openArchive(io, binary::archiveHeader<T>()); !status)
        return std::unexpected(std::move(status).error());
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
        binary::Reader io{bytes};
        if (auto status = binary::openArchive(io, binary::archiveHeader<T>()); !status)
            return std::unexpected(std::move(status).error());
        return binary::decodeGraph<T>(io, true);
    }
}

}
