#pragma once

#include <Alpha/Engine/detail/GameArenas.hpp>
#include <Alpha/Engine/GameLimits.hpp>
#include <string_view>
#include <utility>
#include <span>
#if ALPHA_PS1
#include <Alpha/Engine/GameList.hpp>
#include <cstddef>
#include <type_traits>
#include <new>
#else
#include <deque>
#include <vector>
#endif

namespace Alpha::Engine::Levels {
template<unsigned N>
struct ComponentName {
    char value[N]{};
    consteval ComponentName(const char (&name)[N]) {
        for (unsigned i = 0; i < N; ++i) value[i] = name[i];
    }
};

#if ALPHA_PS1
template<auto Capacity>
struct SceneStorage {
    static consteval unsigned capacity(std::string_view component) {
        return Capacity(component);
    }
    template<class T, ComponentName Name>
    using List = GameList<T, capacity(Name.value)>;
    template<class T, ComponentName Name>
    using Stable = List<T, Name>;
#else
struct SceneStorage {
    static consteval unsigned capacity(std::string_view) { return GameLimits::objects; }
    template<class T, ComponentName Name>
    using List = std::vector<T>;
    template<class T, ComponentName Name>
    using Stable = std::deque<T>;
#endif

    template<ComponentName Name>
    static constexpr bool accepts(unsigned count) {
        return GameLimits::dynamic || count <= capacity(Name.value);
    }

    template<class T>
    class Objects {
#if ALPHA_PS1
        static_assert(std::is_trivially_destructible_v<T> && std::is_nothrow_copy_constructible_v<T>);
        static_assert(alignof(T) <= alignof(std::max_align_t));
        static_assert(GameLimits::objects <= std::size_t(-1) / sizeof(T));
        T* items_{};
        unsigned count_{}, capacity_{};
#else
        std::vector<T> items_;
#endif
      public:
        Objects() = default;
        Objects(const Objects&) = delete;
        Objects& operator=(const Objects&) = delete;
#if ALPHA_PS1
        ~Objects() { detail::sceneArena().release(items_); }
        std::span<T> view() { return {items_, count_}; }
        std::span<const T> view() const { return {items_, count_}; }
#else
        std::span<T> view() { return items_; }
        std::span<const T> view() const { return items_; }
#endif
        bool append(const T& item, unsigned limit) {
#if ALPHA_PS1
            if (!items_) {
                if (!limit) return false;
                capacity_ = limit < GameLimits::objects ? limit : GameLimits::objects;
                items_ = static_cast<T*>(detail::sceneArena().allocate(capacity_ * sizeof(T)));
                if (!items_) return false;
            }
            if (count_ >= capacity_ || count_ >= limit) return false;
            ::new (items_ + count_++) T(item);
#else
            if (items_.size() >= limit) return false;
            items_.push_back(item);
#endif
            return true;
        }
    };

    template<class T, ComponentName Name>
    class Indexed {
        Stable<T, Name> items_;
#if !ALPHA_PS1
        std::vector<T*> index_;
#endif
      public:
        Indexed() = default;
        Indexed(const Indexed&) = delete;
        Indexed& operator=(const Indexed&) = delete;
        auto begin() { return items_.begin(); }
        auto end() { return items_.end(); }
        auto begin() const { return items_.begin(); }
        auto end() const { return items_.end(); }
        auto size() const { return items_.size(); }
        bool full() const { return items_.size() == items_.max_size(); }
        T& back() { return items_.back(); }
        void eraseIf(auto&& remove) {
            unsigned keep = 0;
            for (unsigned i = 0; i < items_.size(); ++i) {
                if (remove(items_[i])) {
#if !ALPHA_PS1
                    index_[items_[i].index] = nullptr;
#endif
                    continue;
                }
                if (keep != i) {
                    items_[keep] = std::move(items_[i]);
#if !ALPHA_PS1
                    index_[items_[keep].index] = &items_[keep];
#endif
                }
                ++keep;
            }
            if (keep != items_.size()) items_.resize(keep);
        }
        const T* find(unsigned i) const { return const_cast<Indexed*>(this)->find(i); }
        T* find(unsigned i) {
#if ALPHA_PS1
            for (auto& item : items_)
                if (item.index == i) return &item;
            return nullptr;
#else
            return i < index_.size() ? index_[i] : nullptr;
#endif
        }
        bool append(const T& item) {
            if (full() || item.index == ~0u || find(item.index)) return false;
#if ALPHA_PS1
            return items_.try_push_back(item);
#else
            items_.push_back(item);
            if (item.index >= index_.size()) index_.resize(std::size_t(item.index) + 1);
            index_[item.index] = &items_.back();
            return true;
#endif
        }
    };
};
}
