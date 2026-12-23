#pragma once

#include <Alpha/Contracts/Result.hpp>
#include <Alpha/Engine/detail/GameBuffer.hpp>
#include <bit>
#include <type_traits>

namespace Alpha::Engine {
enum class ComponentMatch { All, Any };

template<unsigned Capacity, ComponentMatch Match, class... Components>
class SceneSelection {
    static_assert(sizeof...(Components) > 0);
    static constexpr unsigned bits = 32;
    static constexpr unsigned wordCount(unsigned size) { return size / bits + (size % bits != 0); }

    detail::GameBuffer<unsigned, wordCount(Capacity)> words_;
    const void* scene_{};
    const void* runtime_{};
    unsigned long long membership_{};
    unsigned revision_{}, size_{};
    bool visiting_{};

    struct Traversal {
        bool& visiting;
        explicit Traversal(bool& flag) : visiting(flag) { visiting = true; }
        ~Traversal() { visiting = false; }
    };

    static bool matches(auto& object) {
        if constexpr (Match == ComponentMatch::All)
            return (... && (object.template getComponent<Components>() != nullptr));
        else
            return (... || (object.template getComponent<Components>() != nullptr));
    }

public:
    [[nodiscard]] Status each(const auto& scene, auto& runtime, auto&& visit) {
        const auto size = scene.objectCount();
        if constexpr (Capacity != 0)
            if (size > Capacity) return fail("Scene selection capacity exceeded");

        if (visiting_) {
            SceneSelection nested;
            return nested.each(scene, runtime, static_cast<decltype(visit)&&>(visit));
        }
        const auto revision = scene.revision();
        const auto current = runtime.membershipRevision();
        if (!current) return fail(current.error());
        const auto membership = *current;
        const auto count = wordCount(size);
        if (scene_ != &scene || runtime_ != &runtime || revision_ != revision ||
            membership_ != membership || size_ != size) {
            if (!words_.ensure(count)) return fail("Scene selection capacity exceeded");
            for (unsigned i = 0; i < count; ++i) words_[i] = 0;
            for (unsigned i = 0; i < size; ++i) {
                auto* object = scene.object(runtime, i);
                if (object && matches(*object)) words_[i / bits] |= 1u << (i % bits);
            }
            scene_ = &scene;
            runtime_ = &runtime;
            revision_ = revision;
            membership_ = membership;
            size_ = size;
        }

        Traversal traversal(visiting_);
        bool recheck = false;
        for (unsigned word = 0; word < count; ++word) {
            for (unsigned mask = words_[word]; mask; mask &= mask - 1) {
                const unsigned index = word * bits + std::countr_zero(mask);
                auto* object = scene.object(runtime, index);
                if (!object || !object->active() || (recheck && !matches(*object))) continue;
                if constexpr (std::is_void_v<decltype(visit(index, *object))>) {
                    visit(index, *object);
                } else {
                    if (auto status = visit(index, *object); !status) return status;
                }
                if (scene.revision() != revision) return {};
                const auto current = runtime.membershipRevision();
                if (!current) return fail(current.error());
                recheck |= *current != membership;
            }
        }
        return {};
    }
};
}
