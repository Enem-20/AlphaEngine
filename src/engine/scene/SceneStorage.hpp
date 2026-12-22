#pragma once

#if ALPHA_PS1
#include <Alpha/Engine/GameList.hpp>
#include <string_view>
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
template<auto& Levels>
struct SceneStorage {
    static consteval unsigned capacity(std::string_view component) {
        unsigned maximum = 1;
        for (const auto& level : Levels) {
            unsigned count = 0;
            for (unsigned i = 0; i < level.count; ++i) {
                const auto& obj = level.objects[i];
                for (unsigned j = 0; j < obj.componentCount; ++j)
                    if (obj.components[j].type == component) ++count;
            }
            if (count > maximum) maximum = count;
        }
        return maximum;
    }
    template<class T, ComponentName Name>
    using List = GameList<T, capacity(Name.value)>;
    template<class T, ComponentName Name>
    using Stable = List<T, Name>;
#else
struct SceneStorage {
    template<class T, ComponentName Name>
    using List = std::vector<T>;
    template<class T, ComponentName Name>
    using Stable = std::deque<T>;
#endif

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
#if ALPHA_PS1
            return items_.try_push_back(item);
#else
            if (full()) return false;
            items_.push_back(item);
            if (item.index >= index_.size()) index_.resize(std::size_t(item.index) + 1);
            index_[item.index] = &items_.back();
            return true;
#endif
        }
    };
};
}
