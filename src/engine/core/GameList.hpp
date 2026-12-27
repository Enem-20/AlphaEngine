#pragma once

#include <initializer_list>
#include <type_traits>

namespace Alpha::Engine::packed {
template <class T, unsigned N> class PoolStorage;

template <class T, unsigned N> struct InlineStorage {
    T values[N]{};
    unsigned count{};
    unsigned size() const noexcept { return count; }
    T* data() noexcept { return values; }
    const T* data() const noexcept { return values; }
    bool resize(unsigned n) {
        while (count < n)
            values[count++] = {};
        while (count > n)
            values[--count] = {};
        return true;
    }
};

template <class T, unsigned N, bool pooled = false> class List {
    std::conditional_t<pooled, PoolStorage<T, N>, InlineStorage<T, N>> storage_;
    bool overflow_{};

  public:
    using value_type = T;
    static constexpr unsigned fixed_capacity = N;

    constexpr List() = default;
    List(std::initializer_list<T> items) { assign(items.begin(), items.end()); }
    bool valid() const noexcept {
        if constexpr (pooled)
            if (!storage_.valid()) return false;
        return !overflow_;
    }
    unsigned size() const noexcept { return storage_.size(); }
    unsigned max_size() const noexcept { return N; }
    bool empty() const noexcept { return !size(); }
    T* data() noexcept { return storage_.data(); }
    const T* data() const noexcept { return storage_.data(); }
    T* begin() noexcept { return data(); }
    T* end() noexcept { return data() + size(); }
    const T* begin() const noexcept { return data(); }
    const T* end() const noexcept { return data() + size(); }
    T& operator[](unsigned i) noexcept { return data()[i]; }
    const T& operator[](unsigned i) const noexcept { return data()[i]; }
    T& front() noexcept { return data()[0]; }
    const T& front() const noexcept { return data()[0]; }
    T& back() noexcept { return data()[size() - 1]; }
    const T& back() const noexcept { return data()[size() - 1]; }
    void clear() noexcept {
        storage_.resize(0);
        overflow_ = false;
    }
    bool resize(unsigned n) {
        if (n > N || !storage_.resize(n)) return false;
        overflow_ = false;
        return true;
    }
    unsigned capacity() const noexcept {
        if constexpr (pooled)
            return storage_.allocated();
        else
            return N;
    }
    void reserve(unsigned n) {
        if (n > N)
            overflow_ = true;
        else if constexpr (pooled)
            if (!storage_.reserve(n)) overflow_ = true;
    }
    T* insert(const T* position, std::initializer_list<T> items) {
        const unsigned before = size(), offset = before ? unsigned(position - data()) : 0;
        if (!items.size()) return data() + offset;
        if (offset > before || items.size() > N - before || !storage_.resize(before + items.size())) {
            overflow_ = true;
            return end();
        }
        for (auto i = before; i > offset; --i)
            data()[i - 1 + items.size()] = static_cast<T&&>(data()[i - 1]);
        auto* out = data() + offset;
        for (const auto& value : items)
            *out++ = value;
        return data() + offset;
    }
    [[nodiscard]] bool try_push_back(T value) {
        if (size() == N || !storage_.resize(size() + 1)) return false;
        back() = static_cast<T&&>(value);
        return true;
    }
    void push_back(const T& value) {
        if (!try_push_back(value)) overflow_ = true;
    }
    template <class... Args> void emplace_back(Args&&... args) { push_back(T{static_cast<Args&&>(args)...}); }
    template <class It> void assign(It first, It last) {
        clear();
        for (; first != last; ++first)
            push_back(*first);
    }
    bool operator==(const List& other) const noexcept {
        if (size() != other.size()) return false;
        for (unsigned i = 0; i < size(); ++i)
            if ((*this)[i] != other[i]) return false;
        return true;
    }
};

}

namespace Alpha::Engine {
template <class T, unsigned Capacity> using GameList = packed::List<T, Capacity>;
}
