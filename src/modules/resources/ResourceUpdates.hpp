#pragma once

#include <Alpha/Contracts/Host.hpp>

namespace Alpha::Engine::detail {

struct ResourceUpdates {
    void* context;
    decltype(Host::nextResourceVersion) nextResourceVersion;
    decltype(Host::autoReloadResource) autoReloadResource;
    decltype(Host::log) log;
};

}
