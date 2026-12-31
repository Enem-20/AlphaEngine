#pragma once

#include <Alpha/Engine/Export.hpp>
#include <Alpha/Engine/detail/ModuleEntry.hpp>
#include <Alpha/Contracts/Transform.hpp>
#include <Alpha/Engine/FixedScript.hpp>
#include <Alpha/Engine/Asset.hpp>
#include <Alpha/Engine/Bindings.hpp>
#include <Alpha/Contracts/Graphics.hpp>
#include <Alpha/Contracts/Window.hpp>
#include <Alpha/Contracts/Result.hpp>
#include <Alpha/Engine/Settings.hpp>
#include <Alpha/Engine/Shared.hpp>
#include <array>
#include <cstddef>
#include <filesystem>
#include <span>
#include <string_view>
#include <Alpha/Contracts/Host.hpp>
#include <Alpha/Contracts/ComponentView.hpp>
#include <type_traits>
#include <cstdint>

namespace Alpha::Engine {

struct Material;

// Keep this literal in sync with binary layout changes. SDKManifest.cmake
// reads it when packaging the SDK. The ABI tag must remain the first field.
inline constexpr std::uint32_t ModuleABI = 38;
#ifdef ALPHA_SDK_MODULE_ABI
static_assert(ModuleABI == ALPHA_SDK_MODULE_ABI, "Mixed AlphaEngine SDK headers. Reconfigure with one SDK.");
#endif

struct Behaviour;

struct Object {
    std::uint64_t id;
    const char* name;
    Transform* transform;
    void* context;
    void* (*getData)(void*, const char* type, std::size_t size, std::size_t alignment) noexcept;
    NativeView native{};
    std::size_t groupIndex{};
    void* (*findBehaviour)(void*, const Behaviour*, const char* argument) noexcept = nullptr;

    ComponentReader components{};
    bool active = true;
    GameInput stepInput{};

    template<class T> T* get() const noexcept {
        return static_cast<T*>(getData(context, detail::componentName<T>(), sizeof(T), alignof(T)));
    }
};

inline Settings Host::settings() const noexcept { return Settings(settingsService); }
inline Shared Host::shared() const noexcept { return Shared(sharedService); }

using WriteBytes = bool (*)(void*, const char*, std::size_t) noexcept;

using AccessVisit = void (*)(void*, const char*, bool write) noexcept;
using DescribeAccess = void (*)(void*, AccessVisit) noexcept;

struct Behaviour {
    const char* type;
    void* (*create)(const Host*, const char* argument) noexcept;
    void (*destroy)(void*) noexcept;
    void (*onEvent)(void*, Object*, Event, float dt) noexcept;
    bool (*save)(void*, WriteBytes, void*) noexcept = nullptr;
    bool (*load)(void*, Object*, const char*, std::size_t) noexcept = nullptr;
    bool (*saveDocument)(void*, WriteBytes, void*) noexcept = nullptr;
    bool (*loadDocument)(void*, Object*, const char*, std::size_t) noexcept = nullptr;
    DescribeAccess accesses = nullptr;
    const char* valueType = nullptr;
};

enum class Phase : std::uint32_t { BeforeUpdate, AfterUpdate, MainThread, Layout };

struct Resources {
    bool (*read)(void*, const char* path, Receive, void*) noexcept;
    void (*invalidate)(void*, const char* path) noexcept;
    bool (*invalidateChecked)(void*, const char* path) noexcept = nullptr;
    using Store = bool (*)(void*, const std::filesystem::path::value_type*) noexcept;
    bool (*writablePath)(void*, const char* path, Store, void*) noexcept = nullptr;
    bool (*readChecked)(void*, const char* path, Receive, void*, char*, std::size_t) noexcept = nullptr;
    bool (*changed)(void*) noexcept = nullptr;
};

struct SettingsSection {
    const char* name;
    void* (*prepare)(const char*, std::size_t, detail::SettingText, void*) noexcept;
    void (*notify)(void* state, const void* candidate) noexcept;
    void (*release)(void* candidate) noexcept;
    const char* luaHints = nullptr;
};

struct WindowProvider {
    static constexpr auto serviceId = "Alpha.Windows.v1";
    bool (*suspend)(void*) noexcept{};
    bool (*resume)(void*) noexcept{};

    bool validService(bool stateful) const noexcept {
        return bool(suspend) == bool(resume) && (!suspend || stateful);
    }
};

struct PresentationFeatures {
    static constexpr auto serviceId = "Alpha.PresentationFeatures.v1";
    bool multipleWindows{};
    bool programmableShaders{};
    bool nativeGeometry{};
};

struct SpriteShaderProvider {
    static constexpr auto serviceId = "Alpha.SpriteShader.v1";
    Status (*validate)(void*, const Material&) noexcept{};

    bool validService(bool stateful) const noexcept { return stateful && validate; }
};

struct ScriptProvider {
    static constexpr auto serviceId = "Alpha.ScriptLanguage.v1";
    std::string_view language;
    void (*dispatch)(void*, Object&, const NativeType&, Event, float) noexcept{};
    bool validService(bool) const noexcept { return !language.empty(); }
};

// A language can stage a source edit for all matching behaviours between
// ticks. The scene owns the native write journal, the provider owns the VMs.
struct ScriptReloadProvider {
    static constexpr auto serviceId = "Alpha.ScriptReload.v1";
    struct Target {
        void* instance;
        Object object;
    };
    void* (*stage)(void*, const char*, std::string_view, std::span<Target>, float) noexcept;
    void (*finish)(void*, bool) noexcept;
    void (*clear)(void*, bool pin) noexcept;
    bool validService(bool stateful) const noexcept { return stateful && stage && finish && clear; }
};

enum class ObjectScheduling : std::uint8_t { Independent, Grouped };

struct Module {
    std::uint32_t abi = ModuleABI;
    const char* name = nullptr;
    void* (*create)(const Host*) noexcept = nullptr;
    void (*destroy)(void*) noexcept = nullptr;
    Phase phase = Phase::BeforeUpdate;
    void (*update)(void*, float dt) noexcept = nullptr;
    const Behaviour* behaviours = nullptr;
    std::size_t behaviourCount = 0;
    const Resources* resources = nullptr;
    void (*process)(void*, Object*, float dt) noexcept = nullptr;
    GraphicsInfo (*graphicsInfo)(void*) noexcept = nullptr;
    const NativeExports* bindings = nullptr;
    const AssetLoader* loaders = nullptr;
    std::size_t loaderCount = 0;
    const NativeApi* engine = nullptr;
    std::span<const ServiceExport> services{};
    ObjectScheduling scheduling = ObjectScheduling::Independent;
    const NativeScript* nativeScripts = nullptr;
    const SettingsSection* settings = nullptr;
    std::size_t settingsCount = settings ? 1 : 0;
    NativeConcurrency engineConcurrency = NativeConcurrency::Automatic;
    std::span<const SettingsSection> sections() const noexcept { return {settings, settingsCount}; }

    template<class T> const T* service() const noexcept {
        for (const auto& entry : services)
            if (entry.key == serviceKey<T>)
                return static_cast<const T*>(entry.table);
        return nullptr;
    }
};

template<std::size_t N>
struct AssetModule {
    std::array<AssetLoader, N> formats;
    Module options{};
};

}
