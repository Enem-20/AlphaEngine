#pragma once

#include <Scenes.hpp>
#include <filesystem>

namespace Editor {

struct ComponentSource {
    Gameplay::Layout::Component value;
    std::string path;
    unsigned line{};
};
struct Surface;
struct Box;
struct PlayApi {
    using Runtime = Alpha::Engine::Runtime;
    using Status = Alpha::Engine::Status;
    static constexpr unsigned revision = 8;
    unsigned version;
    using Component = Gameplay::Layout::Component;
    void (*describe)(std::vector<ComponentSource>&);
    Status (*validate)(const Component&);
    double (*current)(Alpha::Engine::GameObject*, const Component&, const Gameplay::Layout::Property&);
    void* (*create)(const Gameplay::Layout::Level*, unsigned, unsigned);
    void (*destroy)(void*);
    Status (*start)(void*, Runtime&);
    Status (*frame)(void*, Runtime&, float);
    const char* (*scene)(void*);
    unsigned (*index)(void*);
    Alpha::Engine::GameObject* (*object)(void*, Runtime&, unsigned);
    void (*view)(void*, Gameplay::Layout::View);
    Status (*paint)(void*, Runtime&);
    bool (*allow)(const Component&,const std::vector<Component>&);
    std::filesystem::path (*source)();
    bool (*preview)(const std::filesystem::path&,const std::string&, Surface&, Box, Runtime*);
    bool compatible() const {
        return version == revision && describe && validate && current && create && destroy && start &&
               frame && scene && index && object && view && paint && allow;
    }
};

using Entry = const PlayApi* (*)();

}
