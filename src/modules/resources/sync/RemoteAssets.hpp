#pragma once

#include "../ResourceUpdates.hpp"
#include <memory>

namespace Alpha::Engine::detail {

class RemoteAssets {
public:
    explicit RemoteAssets(ResourceUpdates);
    ~RemoteAssets();
    bool changed() noexcept;
    bool read(const char* name, Receive receive, void* context, bool cachedOnly = false) const noexcept;
    void invalidate(const char* name) noexcept;

private:
    struct State;
    std::unique_ptr<State> state_;
};

}
