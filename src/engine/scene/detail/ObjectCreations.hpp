#pragma once

#include <type_traits>
#include <Alpha/Contracts/Result.hpp>
#include <Alpha/Engine/detail/GameBuffer.hpp>

namespace Alpha::Engine::detail {
template<class Id, unsigned Limit = 0>
class ObjectCreations {
public:
    struct Journal {
        GameBuffer<Id, Limit> ids;
        unsigned count{};

        bool contains(Id id) const {
            for (unsigned i = 0; i < count; ++i)
                if (ids[i] == id) return true;
            return false;
        }

        Status clear(auto& scene) {
            while (count) {
                const Id id = ids[count - 1];
                if (scene.findObject(id))
                    if (auto result = scene.destroyObject(id); !result) return result;
                --count;
            }
            return {};
        }

        bool reserve(auto& scene) {
            if constexpr (Limit) {
                if (count == Limit) {
                    unsigned keep{};
                    for (unsigned i = 0; i < count; ++i)
                        if (scene.findObject(ids[i])) ids[keep++] = ids[i];
                    count = keep;
                }
            }
            return ids.ensure(count + 1);
        }
    };
    struct Scope {
        using Storage = Journal;
        Storage* owned{};
        const void* previous{};
        bool (*contains)(const void*, Id){};
    };

private:
    Scope* active_{};

public:
    bool active() const { return active_ != nullptr; }

    bool hidden(Id id) const {
        return active_ && active_->previous && active_->contains && active_->contains(active_->previous, id);
    }

    Status run(auto& scene, auto&& action, Scope scope = {}) {
        if (active_) return fail("Object transaction already in progress");
        Journal local;
        if (!scope.owned) scope.owned = &local;
        active_ = &scope;
        struct Reset {
            Scope*& active;
            ~Reset() { active = nullptr; }
        } reset{active_};
        auto result = action();
        if (!result) (void)scope.owned->clear(scene);
        return result;
    }

    auto create(auto& scene, auto&& spawn) {
        if (!active_) return spawn();
        using ResultType = decltype(spawn());
        if (!active_->owned->reserve(scene)) {
            if constexpr (std::is_pointer_v<ResultType>) return ResultType{};
            else return ResultType(fail("Object transaction storage exhausted"));
        }
        auto result = spawn();
        if (result) {
            auto& journal = *active_->owned;
            if constexpr (std::is_pointer_v<ResultType>) journal.ids[journal.count++] = result->id();
            else journal.ids[journal.count++] = (*result)->id();
        }
        return result;
    }
};
}
