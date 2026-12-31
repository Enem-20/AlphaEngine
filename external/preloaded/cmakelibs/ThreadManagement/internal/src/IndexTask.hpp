#pragma once

#include "Result.hpp"
#include <cstddef>
#include <functional>
#include <memory>
#include <type_traits>

namespace Alpha::Threading {

class IndexTask {
    using Function = Status (*)(std::size_t);
    union Target {
        void* object{};
        Function function;
    } target_;
    Status (*call_)(Target, std::size_t){};

public:
    IndexTask() = default;
    IndexTask(Function fn) noexcept : target_{.function = fn} {
        if (fn) call_ = [](Target target, std::size_t i) { return target.function(i); };
    }

    template<class F> requires (!std::is_same_v<std::remove_cvref_t<F>, IndexTask> &&
                                !std::is_function_v<std::remove_reference_t<F>> &&
                                !std::is_pointer_v<std::remove_cvref_t<F>> &&
                                std::is_invocable_r_v<Status, F&, std::size_t>)
    IndexTask(F&& fn) noexcept {
        using T = std::remove_reference_t<F>;
        if constexpr (std::is_same_v<std::remove_cv_t<T>, std::function<Status(std::size_t)>>
#if defined(__cpp_lib_move_only_function)
                      || std::is_same_v<std::remove_cv_t<T>, std::move_only_function<Status(std::size_t)>>
#endif
                      )
            if (!fn) return;
        target_.object = const_cast<void*>(static_cast<const void*>(std::addressof(fn)));
        call_ = [](Target target, std::size_t i) -> Status {
            return std::invoke(*static_cast<T*>(target.object), i);
        };
    }

    explicit operator bool() const noexcept { return call_ != nullptr; }
    Status operator()(std::size_t i) const { return call_(target_, i); }
};

}
