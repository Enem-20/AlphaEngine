#pragma once
#include <Alpha/Engine/Game.hpp>

namespace Alpha::Engine::MegaDrive {
// Each scene supplies an initializer in ROM. During activation both sets must
// fit in the same fixed pool. Only persist explicitly game-owned objects.
template<class Host = Runtime>
class Scenes {
public:
    using Entry = Status (*)(Host&);
private:
    using Scope = typename Host::CreationScope;
    using Journal = typename Scope::Storage;
    Journal objects_[2]{};
    unsigned current_{}, revision_{};
    bool loading_{};
public:
    unsigned revision() const { return revision_; }
    bool loaded() const { return revision_ != 0; }
    auto own(Host& host) { return host.ownObjects(objects_[current_], 0); }
    Status load(Host& host, Entry initialize) {
        if (!initialize || loading_) return fail("Invalid scene transition");
        if (auto s = host.beginGameScope(); !s) return s;
        struct Guard {
            bool& flag;
            ~Guard() { flag = false; }
        } guard{loading_};
        loading_ = true;
        auto& previous = objects_[current_];
        auto& next = objects_[current_ ^ 1];
        if (auto s = next.clear(host); !s) return s;
        Scope scope{&next, &previous, [](const void* data, unsigned id) {
            return static_cast<const Journal*>(data)->contains(id);
        }};
        auto status = host.withObjectRollback([&] { return initialize(host); }, scope);
        if (!status) return status;
        current_ ^= 1;
        ++revision_;
        return previous.clear(host);
    }
};

template<class Host, class... Systems>
class SceneApplication {
    Game::SystemPipeline<Systems...> pipeline_;
public:
    Scenes<Host> scenes;
    Status start(Host& host) { return pipeline_.start(host); }
    Status frame(Host& host, float dt) {
        auto scope = scenes.own(host);
        return host.tick(dt, true, [&] { return pipeline_.update(host, dt); });
    }
    auto& systems() { return pipeline_; }
};
}
