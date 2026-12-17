#pragma once

#include <Alpha/Contracts/Transform.hpp>
#include <Alpha/Engine/detail/GameBuffer.hpp>
#include <new>
#include <type_traits>

namespace Alpha::Engine {

namespace detail {

template<class Policy, class... Components> class TypedScene;
struct FixedPersistence;
template<unsigned N, class... T> struct FixedColumns { using Type = void; };

template<unsigned N, class T, class... Rest>
struct FixedColumns<N, T, Rest...> {
    static_assert(std::is_trivially_copyable_v<T> && std::is_nothrow_copy_constructible_v<T>);
    static_assert((!std::is_same_v<T, Rest> && ...), "Duplicate component type");

    using Type = T;
    union Cell {
        unsigned char empty;
        T value;
        constexpr Cell() noexcept : empty{} {}
    };
    Cell cells[N];
    unsigned char active[N]{};
    FixedColumns<N, Rest...> rest;
};

template<unsigned Limit, bool Grow, unsigned Stride>
struct ScenePolicy {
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
    template<class F> static void eachType(F&& visit) { (visit.template operator()<Components>(), ...); }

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
        void setActive(bool value) noexcept { enabled_ = value; }

        Object(const Object&) = delete;
        Object& operator=(const Object&) = delete;

        template<class T> [[nodiscard]] T* addComponent(const T& initial = {}) noexcept {
            if (!scene_) return nullptr;
            auto& data = column<T>(scene_->page(index_).columns);
            if (data.active[Policy::offset(index_)]) return nullptr;
            auto* value = ::new (&data.cells[Policy::offset(index_)].value) T(initial);
            data.active[Policy::offset(index_)] = true;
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
            return true;
        }
    };

    BasicScene() = default;
    BasicScene(const BasicScene&) = delete;
    BasicScene& operator=(const BasicScene&) = delete;

    [[nodiscard]] bool reserve(unsigned count) noexcept {
        return count <= capacity && pages_.ensure(Policy::pagesFor(count));
    }

    unsigned extent() const noexcept { return end_; }
    unsigned size() const noexcept { return size_; }

    [[nodiscard]] Object* createObject() noexcept {
        if (size_ == capacity || (!free_ && !reserve(end_ + 1))) return nullptr;
        const unsigned index = free_ ? free_ - 1 : end_++;
        Object& object = at(index);
        if (free_) free_ = object.index_;
        object.scene_ = this;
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
        const unsigned index = (id - 1) % Policy::stride;
        if (index >= end_) return nullptr;
        auto& object = at(index);
        return object.id() == id ? &object : nullptr;
    }

    const Object* findObject(unsigned id) const noexcept {
        return const_cast<BasicScene*>(this)->findObject(id);
    }

    template<class F> void eachObject(F&& visit) {
        for (unsigned i = 0, end = end_; i < end; ++i)
            if (at(i).scene_) visit(at(i));
    }

    template<class F> void eachObject(F&& visit) const {
        for (unsigned i = 0, end = end_; i < end; ++i)
            if (at(i).scene_) visit(at(i));
    }

    [[nodiscard]] bool destroyObject(Object& object) noexcept {
        if (object.scene_ != this) return false;
        (static_cast<void>(object.template erase<Components>()), ...);
        object.scene_ = nullptr;
        const auto index = object.index_;
        object.index_ = free_;
        free_ = index + 1;
        --size_;
        return true;
    }

    template<class... T, class F> void each(F&& visit) {
        for (unsigned first = 0, end = end_; first < end; first += pageSize)
            eachImpl(visit, end - first, column<T>(page(first).columns)...);
    }

    template<class... T, class F> void each(F&& visit) const {
        for (unsigned first = 0, end = end_; first < end; first += pageSize)
            eachImpl(visit, end - first, column<T>(page(first).columns)...);
    }

private:
    template<class F, class... Columns> static void eachImpl(F& visit, unsigned count, Columns&... data) {
        static_assert(sizeof...(Columns) > 0);
        if (count > pageSize) count = pageSize;
        for (unsigned i = 0; i < count; ++i)
            if ((data.active[i] && ...)) visit(data.cells[i].value...);
    }

    struct Page {
        Page() = default;
        Object objects[pageSize];
        detail::FixedColumns<pageSize, Components...> columns;
    };

    Page& page(unsigned index) noexcept { return pages_[Policy::pageIndex(index)]; }
    const Page& page(unsigned index) const noexcept { return pages_[Policy::pageIndex(index)]; }
    Object& at(unsigned index) noexcept { return page(index).objects[Policy::offset(index)]; }
    const Object& at(unsigned index) const noexcept { return page(index).objects[Policy::offset(index)]; }

    void reset(unsigned end, unsigned size) noexcept {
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
};

template<unsigned Capacity, class... Components>
using FixedScene = BasicScene<detail::ScenePolicy<Capacity, false, Capacity>, Components...>;

}
