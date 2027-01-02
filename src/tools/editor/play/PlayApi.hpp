#pragma once

#include <Alpha/Engine/Authoring/LevelFormat.hpp>
#include <Alpha/Engine/Authoring/EditorExtensions.hpp>
#include <Alpha/Engine/Authoring/EcsDebug.hpp>
#include <Alpha/Engine/Authoring/DebugDraw.hpp>
#include <Alpha/Engine/Authoring/SimulationInfo.hpp>
#include <Alpha/Engine/BehaviorTrace.hpp>
#include <filesystem>
#include <functional>
#include <span>
#include <vector>

namespace Editor {

struct ComponentChoice {
    std::string field, label;
    double value{};
};

struct ComponentNumber {
    std::string field;
    double minimum{}, maximum{};
    bool integral{};
};

struct ComponentReference {
    std::string field, type;
};

struct ComponentSource {
    Alpha::Engine::Levels::Component value;
    std::string path;
    unsigned line{};
    std::vector<ComponentChoice> choices;
    std::vector<ComponentNumber> numbers;
    std::vector<std::string> replicable; // Qualified paths, built once per module load.
    std::string editorGroup; // Owned by the catalogue across module reloads.
    std::vector<std::string> objectReferences;
    std::vector<ComponentReference> componentReferences;

    static constexpr bool networkSettings(std::string_view type) {
        return type == "NetworkIdentity" || type == "NetworkTransform" ||
               type == "NetworkAnimator" || type == "NetworkSession" ||
               type == "NetworkPrefab" || type == "NetworkPrediction";
    }
    // The network plan is compiled once when the scene starts.
    static constexpr bool liveEditable(std::string_view type) {
        return type != "Primitive3D" && !type.starts_with("Lua/") && !type.starts_with("UI/") && !networkSettings(type);
    }
};
struct Surface;
struct Box;
struct PreviewRegion {
    std::string name;
    int x, y, width, height;
    float scale;
    unsigned parent{};
};
struct PreviewContext {
    std::vector<PreviewRegion> regions;
    struct Span { unsigned region, first, end; };
    std::vector<Span> spans;
    void paint(unsigned id, unsigned first, unsigned end) {
        if (id && id <= regions.size() && !focus.empty()) spans.push_back({id - 1, first, end});
    }
    struct Description {
        std::string name, type, state;
    };
    std::vector<Description> descriptions;
    std::vector<std::string> states;
    std::string requested, active, focus;
    bool autoSelect{};
    bool interactive{};
    float dt{};
    unsigned operator()(std::string_view name, const auto& box, float scale, unsigned parent = 0) {
        regions.push_back({std::string(name), box.x, box.y, box.w, box.h, scale, parent});
        return unsigned(regions.size());
    }
};
struct PlayApi {
    using Runtime = Alpha::Engine::Runtime;
    using Status = Alpha::Engine::Status;
    static constexpr unsigned revision = 36;
    unsigned version;
    using Component = Alpha::Engine::Levels::Component;
    void (*describe)(std::vector<ComponentSource>&);
    Status (*validate)(const Component&);
    double (*current)(Alpha::Engine::GameObject*, const Component&, const Alpha::Engine::Levels::Property&);
    bool (*assign)(Alpha::Engine::GameObject*, const Component&, const Alpha::Engine::Levels::Property&);
    void* (*create)(const Alpha::Engine::Levels::Level*, unsigned, unsigned);
    void (*destroy)(void*);
    Status (*start)(void*, Runtime&);
    Status (*frame)(void*, Runtime&, float);
    const char* (*scene)(void*);
    unsigned (*index)(void*);
    Alpha::Engine::GameObject* (*object)(void*, Runtime&, unsigned);
    void (*view)(void*, Alpha::Engine::Levels::View);
    Status (*paint)(void*, Runtime&);
    bool (*allow)(const Component&,const std::vector<Component>&);
    std::filesystem::path (*source)();
    bool (*preview)(const std::filesystem::path&,const std::string&, Surface&, Box, Runtime*, PreviewContext*);
    std::string (*currentText)(Alpha::Engine::GameObject*, const Component&, const Alpha::Engine::Levels::Property&){};
    const Alpha::Engine::Authoring::EditorExtensions* extensions{};
    std::string_view reloadKey{};
    std::size_t instanceSize{}, instanceAlignment{};
    void (*rebind)(void*) noexcept{};
    void (*systems)(void*, std::vector<Alpha::Engine::Authoring::SystemInfo>&){};
    bool (*enableSystem)(void*, unsigned, bool){};
    Status (*debugFrame)(void*, Runtime&, float, bool, Alpha::Engine::Authoring::DebugDraw&, const std::function<void()>&){};
    bool customDraw{};
    Alpha::Engine::BehaviorTrace::Recorder& (*graphTrace)() noexcept{};
    Alpha::Engine::Result<unsigned> (*reloadUI)(void*, Runtime&, std::string_view, std::string_view, float){};
    Alpha::Engine::Result<unsigned> (*reloadPanels)(void*, std::span<const std::pair<std::string, std::string>>){};
    Alpha::Engine::Authoring::SimulationApi simulation{};
    using Route = std::function<void(std::uint64_t, std::span<const Alpha::Engine::Vec3>)>;
    void (*routes)(void*, const Route&){};
    // Cloning player branches only needs the paths containing scene IDs.
    void (*describeReferences)(std::vector<ComponentSource>&){};
    Status canReplaceWith(const PlayApi& next) const {
        if (reloadKey.empty() || next.reloadKey.empty() || !next.rebind)
            return Alpha::Engine::fail("C++ hot reload is disabled for this module");
        if (reloadKey != next.reloadKey || !instanceSize || instanceSize != next.instanceSize ||
            instanceAlignment != next.instanceAlignment)
            return Alpha::Engine::fail("Game headers or build settings changed. Stop and Play to load the new module");
        return {};
    }
    bool compatible() const {
        return version == revision && describe && validate && current && assign && create && destroy && start &&
               frame && scene && index && object && view && paint && allow &&
               (!extensions || extensions->valid());
    }
};

using Entry = const PlayApi* (*)();

}
