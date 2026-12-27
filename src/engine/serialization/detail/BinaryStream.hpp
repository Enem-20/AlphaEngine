#pragma once
#include <Alpha/Contracts/Result.hpp>
#include <Alpha/Engine/detail/Graph.hpp>
#include <algorithm>
#include <array>
#include <bit>
#include <climits>
#include <string>
#include <string_view>
#include <utility>

namespace Alpha::Engine::binary {
static_assert(CHAR_BIT == 8);
static_assert(std::endian::native == std::endian::little ||
              std::endian::native == std::endian::big);

inline constexpr std::size_t maxBytes = 128u << 20;
inline constexpr std::size_t maxElements = 1'000'000;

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

inline Status openArchive(Reader& io, std::string_view header) {
    if (io.bytes.size() > maxBytes) return fail("Archive too large");
    if (!io.bytes.starts_with(header)) return fail("Wrong archive type or version");
    io.bytes.remove_prefix(header.size());
    return {};
}

inline Status readGraphTable(Reader& io, GraphReader& table) {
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
    return {};
}

inline Status writeGraphTable(Writer& io, const graph::Output<std::string>& table) {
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
    return {};
}
}
