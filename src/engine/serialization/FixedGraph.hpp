#pragma once

#include <Alpha/Engine/FixedArchive.hpp>
#include <Alpha/Engine/GameMemory.hpp>
#include <Alpha/Engine/detail/GameBuffer.hpp>

namespace Alpha::Engine {

namespace fixed_detail {

template<class T, class... Seen> consteval bool hasPointers() {
    using U = std::remove_cv_t<T>;
    if constexpr (std::is_pointer_v<U>) return true;
    else if constexpr (std::is_arithmetic_v<U> || std::is_enum_v<U> || (std::is_same_v<U, Seen> || ...))
        return false;
    else if constexpr (std::is_bounded_array_v<U>) return hasPointers<std::remove_extent_t<U>, Seen...>();
    else if constexpr (optional<U> || Sequence<U>::tag || arrayExtent<U> != ~std::size_t{})
        return hasPointers<typename U::value_type, Seen..., U>();
    else if constexpr (std::is_same_v<Layout<U>, Unsupported>) return false;
    else return []<class... F>(Members<F...>) {
        return (hasPointers<F, Seen..., U>() || ...);
    }(Layout<U>{});
}

template<unsigned Bytes> struct GraphStorage {
    static_assert(Bytes);
    alignas(16) unsigned char bytes[Bytes];
    GameArena arena{bytes, Bytes};
};

}

template<unsigned MaxNodes, unsigned Bytes, class Storage = fixed_detail::GraphStorage<Bytes>>
class FixedGraph {
    template<bool> friend class FixedArchive;
    template<class T> static inline const unsigned char type{};
    struct Node {
        const void* address;
        const void* token;
        std::size_t bytes;
        bool (*write)(FixedGraph&, FixedWriter&, const void*);
        bool (*read)(FixedGraph&, FixedReader&, void*);
    };

    Storage storage_;
    detail::GameBuffer<Node, MaxNodes> nodes_;
    unsigned count_{};

    template<class T> static constexpr unsigned schema() {
        return fixed_detail::mix(fixed_detail::hash("Alpha.Graph.1"), fixedSchema<T>());
    }

    template<class T> void add(const T* value) {
        nodes_[count_++] = {value, &type<T>, sizeof(T),
            [](FixedGraph& graph, FixedWriter& writer, const void* p) {
                return bool(writer.write(schema<T>())) && writer.transfer<true>(*static_cast<const T*>(p), &graph);
            },
            [](FixedGraph& graph, FixedReader& reader, void* p) {
                unsigned tag{};
                return reader.read(tag) && tag == schema<T>() && reader.transfer<true>(*static_cast<T*>(p), &graph);
            }};
    }

    template<class T> T* create() {
        if (!nodes_.ensure(count_ + 1)) return nullptr;
        auto object = storage_.arena.template emplace<T>();
        if (!object) return nullptr;
        add(*object);
        return *object;
    }

    template<class T> bool reference(FixedWriter& writer, const T* pointer) {
        if (!pointer) return bool(writer.write(0u));
        if constexpr (std::is_same_v<T, char>) return false;
        const auto address = reinterpret_cast<std::size_t>(pointer);
        for (unsigned i = 0; i < count_; ++i) {
            const auto& node = nodes_[i];
            if (node.address == pointer && node.token == &type<T>) return bool(writer.write(i + 1));
            const auto start = reinterpret_cast<std::size_t>(node.address);
            if (address >= start ? address - start < node.bytes : start - address < sizeof(T)) return false;
        }
        if (!nodes_.ensure(count_ + 1)) return false;
        add(pointer);
        return bool(writer.write(count_));
    }

    template<class T> bool reference(FixedReader& reader, T*& pointer) {
        using U = std::remove_const_t<T>;
        unsigned id{};
        if (!reader.read(id) || id > count_ + 1) return false;
        if constexpr (std::is_same_v<U, char>) if (id) return false;
        if (!id) pointer = nullptr;
        else if (id == count_ + 1) {
            pointer = create<U>();
            if (!pointer) return false;
        } else {
            const auto& node = nodes_[id - 1];
            if (node.token != &type<U>) return false;
            pointer = static_cast<U*>(const_cast<void*>(node.address));
        }
        return true;
    }

public:
    FixedGraph() = default;
    explicit FixedGraph(Storage storage) requires (Bytes == 0) : storage_(storage) {}
    void reset() noexcept { count_ = 0; storage_.arena.reset(); }
    unsigned used() const noexcept { return storage_.arena.used(); }

    template<class T> [[nodiscard]] Result<unsigned> save(void* buffer, unsigned capacity, const T& root) {
        FixedWriter writer(buffer, capacity, schema<T>());
        count_ = 0;
        if (!nodes_.ensure(1)) return fail("Insufficient graph storage");
        add(&root);
        for (unsigned i = 0; i < count_; ++i)
            if (!nodes_[i].write(*this, writer, nodes_[i].address)) return fail("Cannot encode graph");
        return writer.finish();
    }

    template<class T> [[nodiscard]] Result<T*> restore(const void* buffer, unsigned size, unsigned maxDynamicBytes = ~0u) {
        FixedReader reader(buffer, size, schema<T>(), maxDynamicBytes);
        if (!reader.valid()) return fail("Invalid graph archive");
        const auto mark = storage_.arena.used();
        count_ = 0;
        auto* root = create<T>();
        if (!root) return fail("Insufficient graph storage");
        for (unsigned i = 0; i < count_; ++i) {
            if (!nodes_[i].read(*this, reader, const_cast<void*>(nodes_[i].address))) {
                (void)storage_.arena.rewind(mark);
                return fail("Invalid graph or insufficient storage");
            }
        }
        if (!reader.finish()) {
            (void)storage_.arena.rewind(mark);
            return fail("Trailing graph data");
        }
        return root;
    }
};

}
