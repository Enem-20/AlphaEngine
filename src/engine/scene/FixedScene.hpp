#pragma once

#include <Alpha/Contracts/Transform.hpp>
#include <Alpha/Engine/detail/GameBuffer.hpp>
#include <Alpha/Engine/detail/GameArenas.hpp>
#include <concepts>
#include <new>
#include <type_traits>
#if !ALPHA_PS1
#include <bit>
#endif

namespace Alpha::Engine {

namespace detail {

template<class Policy, class... Components> class TypedScene;
struct FixedPersistence;
template<class Policy, class... T> struct FixedColumns { using Type = void; };

#if ALPHA_MEGADRIVE
template<class T>
concept SceneNameTag = requires(const T& tag) {
    { tag.sceneObjectName() } noexcept -> std::same_as<const char*>;
};
#endif

template<class Cell, unsigned N>
class ArenaColumn {
    struct Block { Cell cells[N]; };
    static_assert(std::is_trivially_destructible_v<Block> && std::is_nothrow_default_constructible_v<Block>);
    static_assert(alignof(Block) <= alignof(std::max_align_t));
    Block* block_{};

public:
    ArenaColumn() = default;
    ArenaColumn(const ArenaColumn&) = delete;
    ArenaColumn& operator=(const ArenaColumn&) = delete;
    ~ArenaColumn() { reset(); }

    void reset() noexcept {
        if (block_) resourceArena().release(block_);
        block_ = nullptr;
    }

    unsigned capacity() const noexcept { return block_ ? N : 0; }
    bool ensure(unsigned required) noexcept {
        if (required > N) return false;
        if (block_) return true;
        auto* memory = resourceArena().allocate(sizeof(Block));
        if (!memory) return false;
        block_ = ::new (memory) Block;
        return true;
    }

    Cell& operator[](unsigned i) noexcept { return block_->cells[i]; }
    const Cell& operator[](unsigned i) const noexcept { return block_->cells[i]; }
};

template<class Policy, class T, class... Rest>
struct FixedColumns<Policy, T, Rest...> {
    static constexpr unsigned N = Policy::page;
    static_assert(std::is_trivially_copyable_v<T> && std::is_nothrow_copy_constructible_v<T>);
    static_assert((!std::is_same_v<T, Rest> && ...), "Duplicate component type");

    using Type = T;
    union Cell {
        unsigned char empty;
        T value;
        constexpr Cell() noexcept : empty{} {}
    };
    static constexpr bool deferred = Policy::template deferred<T>;
    using Deferred = std::conditional_t<Policy::dynamic, GameBuffer<Cell, 0>, ArenaColumn<Cell, N>>;
    std::conditional_t<deferred, Deferred, Cell[N]> cells;
    bool prepare() noexcept {
        if constexpr (deferred) return cells.ensure(N);
        else return true;
    }
    unsigned char active[N]{};
    FixedColumns<Policy, Rest...> rest;
};

template<unsigned Limit, bool Grow, unsigned Stride, class... Deferred>
struct ScenePolicy {
    template<class T>
    static constexpr bool deferred = !std::is_same_v<T, Transform> && (std::is_same_v<T, Deferred> || ...);
    static_assert(Limit && Limit <= Stride);
    static constexpr unsigned stride = Stride;
    static constexpr bool dynamic = Grow;
    static constexpr unsigned capacity = Grow ? Stride : Limit;
    static constexpr unsigned page = Grow ? 64 : Limit;
    static constexpr unsigned pageIndex(unsigned i) noexcept { return Grow ? i / page : 0; }
    static constexpr unsigned offset(unsigned i) noexcept { return Grow ? i % page : i; }
    static constexpr unsigned pagesFor(unsigned n) noexcept { return n ? 1 + pageIndex(n - 1) : 0; }
};

template<class Page, bool Grow>
struct ScenePages {
    Page page{};
    static constexpr unsigned count = 1;
    bool ensure(unsigned count) const noexcept { return count <= 1; }
    Page& operator[](unsigned) noexcept { return page; }
    const Page& operator[](unsigned) const noexcept { return page; }
};

#if !ALPHA_PS1
template<class Page>
struct ScenePages<Page, true> {
    GameBuffer<Page*, 0> pages;
    unsigned count{};
    ~ScenePages() { while (count) delete pages[--count]; }
    bool ensure(unsigned required) noexcept {
        if (!pages.ensure(required)) return false;
        while (count < required) {
            auto* page = new (std::nothrow) Page{};
            if (!page) return false;
            pages[count++] = page;
        }
        return true;
    }
    Page& operator[](unsigned index) noexcept { return *pages[index]; }
    const Page& operator[](unsigned index) const noexcept { return *pages[index]; }
};
#endif

}

template<class Policy, class... Components>
class BasicScene {
    friend struct detail::FixedPersistence;
    static_assert(sizeof...(Components));
    static constexpr unsigned pageSize = Policy::page;

    template<class T, class Columns> static auto& column(Columns& data) noexcept {
        if constexpr (std::is_same_v<T, typename Columns::Type>) return data;
        else if constexpr (!std::is_void_v<typename Columns::Type>) return column<T>(data.rest);
        else static_assert(!std::is_void_v<typename Columns::Type>, "Type is not part of this scene");
    }

public:
    template<class T> static constexpr bool hasComponentType = (std::is_same_v<T, Components> || ...);
    static constexpr unsigned capacity = Policy::capacity;
    template<class T> static constexpr bool deferred = Policy::template deferred<T>;
    static constexpr unsigned slot(unsigned id) noexcept { return (id - 1) % Policy::stride; }
    template<class F> static constexpr bool anyType(F&& match) { return (match.template operator()<Components>() || ...); }
    template<class F> static constexpr void eachType(F&& visit) { (visit.template operator()<Components>(), ...); }

    class Object {
        friend class BasicScene;
        template<class, class...> friend class detail::TypedScene;
        template<class T> unsigned char& phase() noexcept { return column<T>(scene_->page(index_).columns).active[Policy::offset(index_)]; }
        friend struct detail::FixedPersistence;
        BasicScene* scene_{};
        unsigned index_{};
        unsigned id_{};
        bool enabled_{};
        Object() = default;

        template<class T> T* find() const noexcept {
            if (!scene_) return nullptr;
            auto& data = column<T>(scene_->page(index_).columns);
            return data.active[Policy::offset(index_)] ? &data.cells[Policy::offset(index_)].value : nullptr;
        }

    public:
        unsigned id() const noexcept { return scene_ ? id_ : 0; }

        Transform& transform() noexcept requires hasComponentType<Transform> { return *find<Transform>(); }
        const Transform& transform() const noexcept requires hasComponentType<Transform> { return *find<Transform>(); }

        bool active() const noexcept { return enabled_ && scene_; }
#if ALPHA_MEGADRIVE
        static constexpr bool named = (detail::SceneNameTag<Components> || ...);
        const char* rawName() const noexcept requires named {
            const char* result = "";
            anyType([&]<class T>() {
                if constexpr (detail::SceneNameTag<T>)
                    if (const auto* tag = find<T>()) result = tag->sceneObjectName();
                return detail::SceneNameTag<T>;
            });
            return result;
        }
        const char* name() const noexcept requires named { return rawName(); }
        void setActive(bool value) noexcept {
            if (scene_ && enabled_ != value) ++scene_->membership_;
            enabled_ = value;
        }
#else
        void setActive(bool value) noexcept { enabled_ = value; }
#endif

        Object(const Object&) = delete;
        Object& operator=(const Object&) = delete;

        template<class T> [[nodiscard]] T* addComponent(const T& initial = {}) noexcept {
            if (!scene_) return nullptr;
            auto& data = column<T>(scene_->page(index_).columns);
            if (data.active[Policy::offset(index_)] || !data.prepare()) return nullptr;
            auto* value = ::new (&data.cells[Policy::offset(index_)].value) T(initial);
            data.active[Policy::offset(index_)] = true;
#if ALPHA_MEGADRIVE
            ++scene_->membership_;
#endif
            return value;
        }

        template<class T> T* getComponent() noexcept { return find<T>(); }
        template<class T> const T* getComponent() const noexcept { return find<T>(); }

        template<class T> [[nodiscard]] bool removeComponent() noexcept {
            if constexpr (std::is_same_v<T, Transform>) return false;
            return erase<T>();
        }
    private:
        template<class T> bool erase() noexcept {
            if (!scene_) return false;
            auto& data = column<T>(scene_->page(index_).columns);
            if (!data.active[Policy::offset(index_)]) return false;
            data.cells[Policy::offset(index_)].empty = 0;
            data.active[Policy::offset(index_)] = false;
#if ALPHA_MEGADRIVE
            ++scene_->membership_;
#endif
            return true;
        }
    };

    BasicScene() = default;
    BasicScene(const BasicScene&) = delete;
    BasicScene& operator=(const BasicScene&) = delete;

    [[nodiscard]] bool reserve(unsigned count) noexcept {
        return count <= capacity && pages_.ensure(Policy::pagesFor(count));
    }

#if ALPHA_MEGADRIVE
    unsigned membershipRevision() const noexcept { return membership_; }
#endif
    unsigned extent() const noexcept { return end_; }
    unsigned size() const noexcept { return size_; }

    [[nodiscard]] Object* createObject() noexcept {
        if (size_ == capacity || (!free_ && !reserve(end_ + 1))) return nullptr;
        const unsigned index = free_ ? free_ - 1 : end_++;
        Object& object = at(index);
        if (free_) free_ = object.index_;
        object.scene_ = this;
        occupy(index);
        object.enabled_ = true;
        object.index_ = index;
        if (!object.id_ || object.id_ > ~0u - Policy::stride) object.id_ = index + 1;
        else object.id_ += Policy::stride;
        if constexpr (hasComponentType<Transform>) (void)object.addComponent(Transform{});
        ++size_;
        return &object;
    }

    Object* objectAt(unsigned index) noexcept {
        if (index >= end_ || !at(index).scene_) return nullptr;
        return &at(index);
    }

    Object* findObject(unsigned id) noexcept {
        if (!id) return nullptr;
        const unsigned index = slot(id);
        if (index >= end_) return nullptr;
        auto& object = at(index);
        return object.id() == id ? &object : nullptr;
    }

    const Object* findObject(unsigned id) const noexcept {
        return const_cast<BasicScene*>(this)->findObject(id);
    }

    template<class F> void eachObject(F&& visit) {
        traverse(*this, visit);
    }

    template<class F> void eachObject(F&& visit) const {
        traverse(*this, visit);
    }

    [[nodiscard]] bool destroyObject(Object& object) noexcept {
        if (object.scene_ != this) return false;
        (static_cast<void>(object.template erase<Components>()), ...);
        object.scene_ = nullptr;
        const auto index = object.index_;
        if constexpr (Policy::dynamic) page(index).live &= ~(1ull << Policy::offset(index));
        object.index_ = free_;
        free_ = index + 1;
        --size_;
        if constexpr (!Policy::dynamic && (deferred<Components> || ...)) {
            if (!size_) eachType([&]<class T>() {
                if constexpr (deferred<T>) column<T>(page(0).columns).cells.reset();
            });
        }
        return true;
    }

    template<class... T, class F> void each(F&& visit) {
        for (unsigned first = 0, end = end_; first < end; first += pageSize) {
            if constexpr (Policy::dynamic) if (!page(first).live) continue;
            eachImpl(visit, end - first, column<T>(page(first).columns)...);
        }
    }

    template<class... T, class F> void each(F&& visit) const {
        for (unsigned first = 0, end = end_; first < end; first += pageSize) {
            if constexpr (Policy::dynamic) if (!page(first).live) continue;
            eachImpl(visit, end - first, column<T>(page(first).columns)...);
        }
    }

private:
    void occupy(unsigned index) noexcept {
        if constexpr (Policy::dynamic) page(index).live |= 1ull << Policy::offset(index);
    }

    static void traverse(auto& self, auto& visit) {
        const unsigned end = self.end_;
#if !ALPHA_PS1
        if constexpr (Policy::dynamic) {
            static_assert(pageSize == 64);
            for (unsigned base = 0; base < end; base += pageSize) {
                auto& block = self.page(base);
                auto bits = block.live;
                while (bits) {
                    const unsigned offset = std::countr_zero(bits);
                    if (base + offset >= end) return;
                    visit(block.objects[offset]);
                    bits = block.live & (~1ull << offset);
                }
            }
            return;
        }
#endif
        for (unsigned i = 0; i < end; ++i)
            if (self.at(i).scene_) visit(self.at(i));
    }

    template<class F, class... Columns> static void eachImpl(F& visit, unsigned count, Columns&... data) {
        static_assert(sizeof...(Columns) > 0);
        if (count > pageSize) count = pageSize;
        for (unsigned i = 0; i < count; ++i)
            if ((data.active[i] && ...)) visit(data.cells[i].value...);
    }

    struct Empty {};
    struct Page {
        Page() = default;
        [[no_unique_address]] std::conditional_t<Policy::dynamic, unsigned long long, Empty> live{};
        Object objects[pageSize];
        detail::FixedColumns<Policy, Components...> columns;
    };

    Page& page(unsigned index) noexcept { return pages_[Policy::pageIndex(index)]; }
    const Page& page(unsigned index) const noexcept { return pages_[Policy::pageIndex(index)]; }
    Object& at(unsigned index) noexcept { return page(index).objects[Policy::offset(index)]; }
    const Object& at(unsigned index) const noexcept { return page(index).objects[Policy::offset(index)]; }

    template<class T>
    bool prepareComponent(unsigned index) noexcept {
        if constexpr (deferred<T>)
            return reserve(index + 1) && column<T>(page(index).columns).prepare();
        return true;
    }

    template<class T>
    T& restoreComponent(unsigned index) {
        auto& data = column<T>(page(index).columns);
        const auto local = Policy::offset(index);
        auto* value = ::new (&data.cells[local].value) T{};
        data.active[local] = true;
        return *value;
    }

    bool anyStorage(auto&& matches) const {
        if (matches(*this, sizeof(*this))) return true;
        if constexpr (Policy::dynamic || (deferred<Components> || ...)) {
            for (unsigned i = 0; i < pages_.count; ++i) {
                const auto& block = pages_[i];
                if constexpr (Policy::dynamic) {
                    if (matches(block, sizeof(block))) return true;
                }
                auto allocated = [&]<class T>() {
                    if constexpr (deferred<T>) {
                        const auto& cells = column<T>(block.columns).cells;
                        return cells.capacity() && matches(cells[0], cells.capacity() * sizeof(cells[0]));
                    }
                    return false;
                };
                if ((allocated.template operator()<Components>() || ...)) return true;
            }
        }
        return false;
    }

    void reset(unsigned end, unsigned size) noexcept {
        if constexpr (Policy::dynamic)
            for (unsigned first = 0; first < end_; first += pageSize) page(first).live = 0;
        for (unsigned i = 0; i < end_; ++i) {
            auto& object = at(i);
            if (object.scene_) (static_cast<void>(object.template erase<Components>()), ...);
            object.scene_ = nullptr;
            object.id_ = 0;
            object.enabled_ = false;
            object.index_ = 0;
        }
        size_ = size;
        end_ = end;
        free_ = 0;
    }

    detail::ScenePages<Page, Policy::dynamic> pages_;
    unsigned size_{}, end_{}, free_{};
#if ALPHA_MEGADRIVE
    unsigned membership_{};
#endif
};

template<unsigned Capacity, class... Components>
using FixedScene = BasicScene<detail::ScenePolicy<Capacity, false, Capacity>, Components...>;

}
