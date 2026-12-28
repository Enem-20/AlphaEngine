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

        unsigned reserve(auto& scene, unsigned offset) {
            const bool full = Limit && (offset >= Limit || count >= Limit - offset);
            if (full || count == ids.capacity())
                for (unsigned i = 0; i < count; ++i)
                    if (!scene.findObject(ids[i])) return i;
            return !full && count < ~0u && ids.ensure(count + 1) ? count : ~0u;
        }
    };
    struct Scope {
        using Storage = Journal;
        Storage* owned{};
        const void* previous{};
        bool (*contains)(const void*, Id){};
        unsigned offset{};
        bool transaction{true};
    };

    class Owner {
        Scope*& slot_;
        Scope* previous_;
        Scope scope_;
    public:
        Owner(Scope*& slot, Journal& journal, unsigned offset)
            : slot_(slot), previous_(slot), scope_{&journal, nullptr, nullptr, offset, false} {
            if (!slot || !slot->transaction) slot_ = &scope_;
        }
        Owner(const Owner&) = delete;
        Owner& operator=(const Owner&) = delete;
        ~Owner() { slot_ = previous_; }
    };
private:
    Scope* active_{};

public:
    [[nodiscard]] Owner own(Journal& journal, unsigned offset) { return {active_, journal, offset}; }
    bool active() const { return active_ && active_->transaction; }

    bool hidden(Id id) const {
        return active_ && active_->previous && active_->contains && active_->contains(active_->previous, id);
    }

    Status run(auto& scene, auto&& action, Scope scope = {}) {
        if (active()) return fail("Object transaction already in progress");
        Journal local;
        if (!scope.owned) scope.owned = &local;
        struct Reset {
            Scope*& active;
            Scope* previous;
            ~Reset() { active = previous; }
        } reset{active_, active_};
        scope.transaction = true;
        active_ = &scope;
        auto result = action();
        if (!result) (void)scope.owned->clear(scene);
        return result;
    }

    auto create(auto& scene, auto&& spawn) {
        if (!active_) return spawn();
        using ResultType = decltype(spawn());
        auto& journal = *active_->owned;
        const unsigned index = journal.reserve(scene, active_->offset);
        if (index == ~0u) {
            if constexpr (std::is_pointer_v<ResultType>) return ResultType{};
            else return ResultType(fail("Object transaction storage exhausted"));
        }
        auto result = spawn();
        if (result) {
            if constexpr (std::is_pointer_v<ResultType>) journal.ids[index] = result->id();
            else journal.ids[index] = (*result)->id();
            if (index == journal.count) ++journal.count;
        }
        return result;
    }
};
}
