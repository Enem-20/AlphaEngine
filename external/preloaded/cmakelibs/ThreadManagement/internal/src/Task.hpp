#pragma once

#include <functional>

#if defined(__cpp_lib_move_only_function)
namespace Alpha::Threading {
using Task = std::move_only_function<void()>;
}
#else
#include <concepts>
#include <cstddef>
#include <memory>
#include <new>
#include <type_traits>
#include <utility>

namespace Alpha::Threading {

// Some C++23 libraries, including the Android NDK's libc++, lack
// move_only_function. Only the scheduler's owning void() callback is needed.
class Task {
    struct Operations {
        void (*invoke)(void*);
        void (*transfer)(void*, void*) noexcept;
    };
    const Operations* ops_{};
    alignas(void*) std::byte data_[3 * sizeof(void*)];

    template<class F>
    static constexpr Operations operations{
        [](void* data) { std::invoke(*static_cast<F*>(data)); },
        [](void* from, void* to) noexcept {
            auto* fn = static_cast<F*>(from);
            if (to) std::construct_at(static_cast<F*>(to), std::move(*fn));
            std::destroy_at(fn);
        }
    };

    void take(Task& other) noexcept {
        ops_ = std::exchange(other.ops_, nullptr);
        if (ops_) ops_->transfer(other.data_, data_);
    }

public:
    Task() noexcept = default;
    Task(std::nullptr_t) noexcept {}

    template<class F> requires (!std::same_as<std::remove_cvref_t<F>, Task> &&
                                std::invocable<std::decay_t<F>&> &&
                                std::constructible_from<std::decay_t<F>, F>)
    Task(F&& fn) {
        using T = std::decay_t<F>;
        if constexpr (std::is_pointer_v<T>) if (!fn) return;
        if constexpr (sizeof(T) <= sizeof(data_) && alignof(T) <= alignof(void*) &&
                      std::is_nothrow_move_constructible_v<T>) {
            std::construct_at(reinterpret_cast<T*>(data_), std::forward<F>(fn));
            ops_ = &operations<T>;
        } else {
            takeOwned(std::make_unique<T>(std::forward<F>(fn)));
        }
    }

    Task(Task&& other) noexcept { take(other); }
    Task& operator=(Task&& other) noexcept {
        if (this != &other) {
            if (ops_) ops_->transfer(data_, nullptr);
            take(other);
        }
        return *this;
    }
    ~Task() { if (ops_) ops_->transfer(data_, nullptr); }

    explicit operator bool() const noexcept { return ops_; }
    void operator()() { ops_->invoke(data_); }
    void swap(Task& other) noexcept {
        if (!ops_) take(other);
        else if (!other.ops_) other.take(*this);
        else std::swap(*this, other);
    }

private:
    template<class T>
    void takeOwned(std::unique_ptr<T> owned) {
        auto call = [fn = std::move(owned)] { std::invoke(*fn); };
        static_assert(sizeof(call) <= sizeof(data_));
        std::construct_at(reinterpret_cast<decltype(call)*>(data_), std::move(call));
        ops_ = &operations<decltype(call)>;
    }
};
}
#endif
