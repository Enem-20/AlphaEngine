#pragma once

#if ALPHA_PACKED_GAME || ALPHA_PS1
#include <Alpha/Engine/detail/SceneObjects.hpp>

namespace Alpha::Engine {
using gameplay::GameObject;
}
#else

#include <Alpha/Engine/Module.hpp>
#include <Alpha/Engine/detail/ScriptAccess.hpp>
#include <Alpha/Engine/Serialization.hpp>
#if ALPHA_HAS_STATIC_REFLECTION
#  include <Alpha/Engine/detail/NativeReflection.hpp>
#  include <Alpha/Engine/detail/ComponentFields.hpp>
#  if defined(ALPHA_NATIVE_METADATA)
#    include <Alpha/Engine/detail/NativeMetadata.hpp>
#  endif
#endif
#if ALPHA_DOCUMENT_FORMATS
#  include <Alpha/Engine/Document.hpp>
#endif
#include <atomic>
#include <memory>
#include <new>
#include <string>
#include <type_traits>
#include <typeinfo>

namespace Alpha::Json { struct Value; }

namespace Alpha::Engine {
template<bool Reading> class FixedArchive;
struct LuaComponent {};

namespace detail {
#if ALPHA_HAS_STATIC_REFLECTION
template<class T>
concept LuaComponentType = !std::meta::annotations_of_with_type(^^T, ^^LuaComponent).empty();

template<LuaComponentType T> consteval ComponentScript describeLuaComponent() {
    using namespace std::meta;
    std::string path = "components/";
    path += identifier_of(^^T);
    path += ".lua";
    std::string schema;
    for (auto member : nonstatic_data_members_of(^^T, access_context::current())) {
        schema += identifier_of(member);
        schema += ':';
        schema += metadata::valueType(type_of(member));
        schema += ';';
    }
    return {"Lua", std::define_static_string(path), std::define_static_string(schema)};
}
#endif
struct World;
class SceneStore;
class SceneArchive;
class WorldObjects;
class DesktopScene;
struct ObjectState;

struct ComponentCodec {
    const char* type;
    const std::type_info* identity;
    std::size_t size, alignment;
    void* (*copy)(const void*) noexcept;
    void (*destroy)(void*) noexcept;
    Result<std::string> (*encode)(const void*);
    Result<void*> (*decode)(std::string_view);
    Status (*toDocument)(const void*, Json::Value&) = nullptr;
    Result<void*> (*fromDocument)(const Json::Value&) = nullptr;
    const NativeType* native = nullptr;
    void (*swap)(void*, void*) noexcept = nullptr;
    bool trivial = false;
    DescribeAccess accesses{};
    const char* valueType{};
    const ComponentField* fields{};
    std::size_t fieldCount{};
    void* (*create)() noexcept{};
};

template<class T> constexpr ComponentCodec componentCodec() {
    static_assert(std::is_copy_constructible_v<T> && std::is_nothrow_destructible_v<T>);
    ComponentCodec codec{
        componentName<T>(), &typeid(T), sizeof(T), alignof(T),
        [](const void* source) noexcept -> void* {
            return new (std::nothrow) T(*static_cast<const T*>(source));
        },
        [](void* data) noexcept { delete static_cast<T*>(data); },
        [](const void* source) { return serialize(*static_cast<const T*>(source)); },
        [](std::string_view bytes) -> Result<void*> {
            if constexpr (binary::ComponentUpgrade<T>) {
                using Previous = typename T::Previous;
                if (!bytes.starts_with(binary::archiveHeader<T>()) && bytes.starts_with(binary::archiveHeader<Previous>())) {
                    auto old = deserialize<Previous>(bytes);
                    if (!old) return std::unexpected(std::move(old).error());
                    return new (std::nothrow) T(T::upgrade(std::as_const(*old)));
                }
            }
            auto value = deserialize<T>(bytes);
            if (!value) return std::unexpected(std::move(value).error());
            return new (std::nothrow) T(std::move(*value));
        },
#if ALPHA_DOCUMENT_FORMATS
        [](const void* source, Value& out) -> Status {
            auto value = toValue(*static_cast<const T*>(source));
            if (!value) return std::unexpected(std::move(value).error());
            out = std::move(*value);
            return {};
        },
        [](const Value& document) -> Result<void*> {
            auto value = fromValue<T>(document);
            if constexpr (binary::ComponentUpgrade<T>) {
                // Document records require an exact match of all field names.
                // Prefer the current layout whenever both can read the input.
                if (!value)
                    if (auto old = fromValue<typename T::Previous>(document))
                        return new (std::nothrow) T(T::upgrade(std::as_const(*old)));
            }
            if (!value) return std::unexpected(std::move(value).error());
            return new (std::nothrow) T(std::move(*value));
        }
#endif
    };
#if ALPHA_HAS_STATIC_REFLECTION
    if constexpr (std::is_class_v<T> && std::meta::has_identifier(^^T)) {
#if defined(ALPHA_NATIVE_METADATA)
        [[gnu::used]] static constexpr auto metadataRecord =
            metadata::recordType<T, true>(std::meta::identifier_of(^^T));
#endif
        static const auto binding = [] {
            auto result = native::describe<T>(std::define_static_string(std::meta::identifier_of(^^T)));
            if constexpr (LuaComponentType<T>) {
                static constexpr auto script = describeLuaComponent<T>();
                result.script = &script;
            }
            return result;
        }();
        codec.native = &binding;
        static constexpr auto fields = componentFields<T>();
        codec.fields = fields.entries.data();
        codec.fieldCount = fields.used;
    }
#endif
    if constexpr (std::is_default_constructible_v<T>)
        codec.create = []() noexcept -> void* { return new (std::nothrow) T{}; };
    codec.trivial = std::is_trivially_copyable_v<T>;
    if constexpr (std::is_nothrow_swappable_v<T>) {
        codec.swap = [](void* a, void* b) noexcept {
            using std::swap;
            swap(*static_cast<T*>(a), *static_cast<T*>(b));
        };
    }
    codec.accesses = scriptAccess<T>;
    codec.valueType = scriptAccessName<T>();
    return codec;
}

struct
#if !defined(_WIN32)
[[gnu::visibility("hidden")]]
#endif
ComponentFactory {
    const char* type;
    ComponentCodec (*make)();
    const ComponentFactory* next;

    static const ComponentFactory* catalog() noexcept {
        return head.load(std::memory_order_acquire);
    }

    template<class T> static const ComponentFactory instance;

private:
    inline static constinit std::atomic<const ComponentFactory*> head{};

    ComponentFactory(const char* name, ComponentCodec (*build)()) noexcept
        : type(name), make(build), next(catalog()) {
        while (!head.compare_exchange_weak(next, this, std::memory_order_acq_rel)) {}
    }
};

template<class T>
inline const ComponentFactory ComponentFactory::instance{componentName<T>(), componentCodec<T>};
}

class ALPHA_API GameObject final {
    friend class detail::WorldObjects;
    void discardRegionDefaults();
public:
    using Handle = std::uint64_t;
    ~GameObject();
    GameObject(const GameObject&) = delete;
    GameObject& operator=(const GameObject&) = delete;

    std::uint64_t id() const noexcept;
    const std::string& name() const noexcept;
    Transform& transform() noexcept;
    const Transform& transform() const noexcept;
    ComponentReader components() const noexcept;
    bool active() const noexcept;
    [[nodiscard]] Status captureRegion(FixedArchive<false>& out) const;
    [[nodiscard]] Status restoreRegion(FixedArchive<true>& in);
    void setActive(bool active) noexcept;

    template<class T> [[nodiscard]] Result<T*> addComponent(const T& initial = {}) {
        if constexpr (std::is_same_v<std::remove_cv_t<T>, Transform>) {
            return fail("Object already has a transform");
        } else {
            auto data = addData(detail::ComponentFactory::instance<T>.make(), &initial);
            if (!data) return std::unexpected(std::move(data).error());
            return static_cast<T*>(*data);
        }
    }
    template<class T> T* getComponent() noexcept {
        using Component = std::remove_cv_t<T>;
        if constexpr (std::is_same_v<Component, Transform>) return &transform();
        else return static_cast<T*>(getData(detail::componentName<Component>(), sizeof(T), alignof(T)));
    }
    template<class T> const T* getComponent() const noexcept {
        return const_cast<GameObject*>(this)->getComponent<T>();
    }
    template<class T> [[nodiscard]] Status removeComponent() {
        using Component = std::remove_cv_t<T>;
        if constexpr (std::is_same_v<Component, Transform>) return fail("Cannot remove transform");
        else return removeData(detail::componentName<Component>());
    }

    [[nodiscard]] Result<Handle> addBehaviour(std::string type, std::string argument = {});
    [[nodiscard]] Status setEnabled(Handle handle, bool enabled);
    [[nodiscard]] Status removeBehaviour(Handle handle);

private:
    friend struct detail::World;
    friend class detail::SceneStore;
    friend class detail::DesktopScene;
    friend class detail::SceneArchive;
    GameObject(detail::World&, std::uint64_t id, std::string name, std::size_t group);
    Result<void*> addData(detail::ComponentCodec, const void*);
    void* getData(const char*, std::size_t, std::size_t) noexcept;
    [[nodiscard]] Status removeData(const char*);
    std::unique_ptr<detail::ObjectState> state_;
};

}
#endif
