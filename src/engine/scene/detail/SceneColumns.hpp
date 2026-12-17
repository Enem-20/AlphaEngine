#pragma once

#include <Alpha/Engine/FixedScript.hpp>
#include <Alpha/Engine/GameArchive.hpp>
#include <Alpha/Engine/GameMemory.hpp>
#include <Alpha/Engine/GameMesh.hpp>
#include <Alpha/Engine/GameScene.hpp>
#include <cstring>
#include <Alpha/Engine/detail/MaterialClass.hpp>
#if ALPHA_HAS_STATIC_REFLECTION && !ALPHA_PS1
#include <Alpha/Engine/detail/ComponentFields.hpp>
#endif
#if ALPHA_HAS_STATIC_REFLECTION
#include <limits>
#endif

namespace Alpha::Engine::detail {

using ObjectStorage = GameScenePolicy<GameLimits::objects>;
struct SceneColumn;

inline constexpr unsigned nativeHandleBit = 1u << 31;

struct SceneScript {
#if ALPHA_PS1
    SceneColumn* nextScript{};
#endif
    unsigned handle{};
    bool disabled{};
    GameBuffer<char, GameLimits::dynamic ? 0 : GameLimits::scriptArgumentBytes> argument;
};

struct SceneCell {
    void* data{};
    unsigned char* phase{};
    SceneScript* script{};
    explicit operator bool() const noexcept { return phase && *phase; }
};

struct SceneType {
    inline static constinit SceneType* catalog{};
    inline static constinit unsigned count{};

    SceneType* next;
    ScriptToken& token;
    unsigned key;
    unsigned schema;
    SceneColumn* (*create)();
    void (*release)(SceneColumn*);
    bool (*reserve)(SceneColumn&, unsigned);
    SceneCell (*at)(const SceneColumn&, unsigned);
    void (*destroy)(void*);
    Status (*save)(GameWriter&, const void*);
    Status (*restore)(GameReader&, void*);
    Status (*event)(Event, void*, FixedScriptContext&, float){};
    Status (*draw)(GameMeshRenderer&, const Transform&, const void*){};
    bool (*field)(void*, const char*, const char*, double&, bool, bool*, const char**, std::size_t*){};

    const Material& (*material)(){};
    const char* name{};
    const char* alias{};
#if !ALPHA_PS1
    ComponentView attributes{};
#endif

    static const SceneType* find(unsigned key) {
        for (auto* type = catalog; type; type = type->next)
            if (type->key == key) return type;
        return nullptr;
    }
};

struct SceneColumn {
    const SceneType* type{};
    void* storage{};
    SceneColumn* next{};
    const void* owner{};
    unsigned count{}, extent{};
#if ALPHA_PS1
    GameArena* arena{};
#endif

    SceneCell cell(unsigned index) const noexcept {
        return index < extent ? type->at(*this, index) : SceneCell{};
    }
    bool reserve(unsigned length) {
#if !ALPHA_PS1
        if (extent >= length) return true;
#endif
        if (!type->reserve(*this, length)) return false;
        if (extent < length) extent = length;
        return true;
    }
    void erase(SceneCell cell) {
        type->destroy(cell.data);
        if (cell.script) {
            cell.script->handle = 0;
            cell.script->disabled = false;
        }
        *cell.phase = 0;
        --count;
    }
};

#if ALPHA_HAS_STATIC_REFLECTION
template<class T>
bool sceneField(T& field, double& value, bool write, bool* boolean) {
    using U = std::remove_cv_t<T>;
    constexpr bool isBool = std::is_same_v<U, bool>;
    if (!write) {
        if (boolean) *boolean = isBool;
        value = static_cast<double>(field);
        return true;
    }
    if constexpr (!std::is_const_v<T>) {
        if (boolean && *boolean != isBool) return false;
        if (!(value >= -__DBL_MAX__ && value <= __DBL_MAX__)) return false;
        if constexpr (isBool) {
            if (value != 0 && value != 1) return false;
        } else if constexpr (std::is_integral_v<T>) {
            constexpr double upper = static_cast<double>(1ull << (std::numeric_limits<T>::digits - 1)) * 2;
            constexpr double lower = std::is_signed_v<T> ? -upper : 0;
            if (value < lower || value >= upper || static_cast<double>(static_cast<T>(value)) != value) return false;
        } else if (value < -std::numeric_limits<T>::max() || value > std::numeric_limits<T>::max()) return false;
        field = static_cast<T>(value);
        return true;
    }
    return false;
}

template<class T> bool sceneFields(void* pointer, const char* component, const char* member,
                                  double& value, bool write, bool* boolean, const char** text, std::size_t* length) {
    using namespace std::meta;
    if (identifier_of(^^T) != component) return false;
    if (!member) return true;
    static constexpr auto fields = std::define_static_array(
        nonstatic_data_members_of(^^T, access_context::unprivileged()));
    template for (constexpr auto field : fields) {
        if constexpr (has_identifier(field) && !is_bit_field(field) && !binary::runtimeField(field)) {
            using U = binary::FieldType<field>;
            if constexpr (std::is_arithmetic_v<U>) {
                if (identifier_of(field) == member)
                    return !text && sceneField(static_cast<T*>(pointer)->[:field:], value, write, boolean);
            } else if constexpr (std::is_same_v<U, std::string> ||
                                 requires(const U& s) { U::fixed_capacity; s.c_str(); s.max_size(); }) {
                if (text && length && identifier_of(field) == member) {
                    auto& data = static_cast<T*>(pointer)->[:field:];
                    if (!write) {
                        *text = data.c_str();
                        *length = data.size();
                    } else if constexpr (std::is_const_v<std::remove_reference_t<decltype(data)>>) return false;
                    else {
                        if (!*text || *length > data.max_size() || std::strlen(*text) != *length) return false;
                        data = *text;
                    }
                    return true;
                }
            }
        }
    }
    return false;
}
#endif

template<class T>
struct ScenePool {
    static_assert(std::is_object_v<T> && !std::is_const_v<T> && !std::is_volatile_v<T> &&
                  !std::is_pointer_v<T> && !std::is_member_pointer_v<T> && !std::is_union_v<T> &&
                  std::is_copy_constructible_v<T> && std::is_nothrow_destructible_v<T>,
                  "Components must be writable, copy-constructible values with a non-throwing destructor");
#if ALPHA_PS1
    static constexpr unsigned width = sizeof(T) > 128 ? 4 : 16;
#else
    static constexpr unsigned width = ObjectStorage::page;
#endif
    struct Page {
        alignas(T) unsigned char cells[width][sizeof(T)];
        unsigned char phases[width]{};
        struct Empty {};
        [[no_unique_address]] std::conditional_t<FixedScript<T>, SceneScript[width], Empty> scripts{};
    };
#if ALPHA_PS1
    Page* pages[(GameLimits::objects + width - 1) / width]{};
#else
    ScenePages<Page, ObjectStorage::dynamic> pages;
#endif
    SceneColumn column{};

    static decltype(auto) checkpoint(auto& data) {
        if constexpr (FixedScript<T>) return scripts::checkpoint<FixedScriptContext>(data);
        else return (data);
    }
    using State = std::remove_reference_t<decltype(checkpoint(std::declval<T&>()))>;
    static_assert(!std::is_const_v<State> && !std::is_volatile_v<State>,
                  "Saved component state must be writable; use a mutable state field or set saveState = false");
    static constexpr unsigned schema = [] {
        if constexpr (std::is_void_v<State>) return 0u;
        else return fixedSchema<State>();
    }();

    static SceneColumn* create() {
        ScenePool* pool;
#if !ALPHA_PS1
        if constexpr (ObjectStorage::dynamic) {
            pool = new (std::nothrow) ScenePool{};
            if (!pool) return nullptr;
        } else
#endif
        {
            static ScenePool fixed{};
            if (fixed.column.type) return nullptr;
            pool = &fixed;
        }
        pool->column = {&descriptor, pool};
        return &pool->column;
    }

    static void release(SceneColumn* column) {
#if !ALPHA_PS1
        if constexpr (ObjectStorage::dynamic) {
            delete static_cast<ScenePool*>(column->storage);
            return;
        }
#endif
#if ALPHA_PS1
        for (auto& page : static_cast<ScenePool*>(column->storage)->pages) page = nullptr;
#endif
        *column = {};
    }

    static bool reserve(SceneColumn& column, unsigned length) {
        auto& pages = static_cast<ScenePool*>(column.storage)->pages;
#if ALPHA_PS1
        if (!length) return true;
        if (length > GameLimits::objects) return false;
        auto& page = pages[(length - 1) / width];
        if (page) return true;
        auto storage = column.arena->allocate(sizeof(Page), alignof(Page));
        if (!storage) return false;
        page = ::new (*storage) Page{};
        return true;
#else
        return pages.ensure(length / width + (length % width != 0));
#endif
    }

    static SceneCell at(const SceneColumn& column, unsigned index) {
        auto& slot = static_cast<ScenePool*>(column.storage)->pages[index / width];
#if ALPHA_PS1
        if (!slot) return {};
        auto& page = *slot;
#else
        auto& page = slot;
#endif
        SceneCell cell{page.cells[index % width], &page.phases[index % width]};
        if constexpr (FixedScript<T>) cell.script = &page.scripts[index % width];
        return cell;
    }

    static Status save(GameWriter& writer, const void* pointer) {
        if constexpr (!requires { T{}; }) return fail("Component has no default constructor");
        else if constexpr (std::is_void_v<State>) return {};
        else if constexpr (!schema) return fail("Unsupported component schema");
        else return writer.write(checkpoint(*static_cast<const T*>(pointer)));
    }

    static Status restore(GameReader& reader, void* pointer) {
        if constexpr (!requires { T{}; }) return fail("Component has no default constructor");
        else if constexpr (!std::is_void_v<State> && !schema) return fail("Unsupported component schema");
        else {
            if (!pointer) {
                if constexpr (std::is_void_v<State>) return {};
                else return reader.verifyType<State>();
            }
            auto* data = ::new (pointer) T{};
            if constexpr (!std::is_void_v<State>) {
                auto status = reader.read(checkpoint(*data));
                if (!status) data->~T();
                return status;
            }
            return {};
        }
    }

    struct Registration {
        SceneType type;
        Registration() noexcept
            : type{SceneType::catalog, scriptToken<T>, fixed_detail::name<T>(), schema,
                   create, release, reserve, at, [](void* p) { static_cast<T*>(p)->~T(); }, save, restore} {
            type.token.slot = ++SceneType::count;
            SceneType::catalog = &type;
            if constexpr (MaterialClass<T>) type.material = &classMaterial<T>;
#if ALPHA_HAS_STATIC_REFLECTION
            if constexpr (binary::userRecord<T>() && std::meta::has_identifier(^^T)) {
                type.name = componentName<T>();
                type.alias = std::define_static_string(std::meta::identifier_of(^^T));
#if !ALPHA_PS1
                static constexpr auto table = componentFields<T>();
                type.attributes = {nullptr, table.entries.data(), table.used, &type};
#endif
            }
#else
            type.name = type.alias = componentType<T>;
#endif
            if constexpr (FixedScript<T>)
                type.event = [](Event event, void* p, FixedScriptContext& context, float dt) {
                    return fixedEvent(event, *static_cast<T*>(p), context, dt);
                };
            if constexpr (requires(GameMeshRenderer& r, const Transform& t, const T& mesh) { r.draw(t, mesh); })
                type.draw = [](GameMeshRenderer& r, const Transform& t, const void* p) {
                    return r.draw(t, *static_cast<const T*>(p));
                };
#if ALPHA_HAS_STATIC_REFLECTION
            if constexpr (binary::userRecord<T>() && std::meta::has_identifier(^^T))
                type.field = sceneFields<T>;
#endif
        }
    };
    inline static Registration registration;
    inline static const SceneType& descriptor = registration.type;
};

namespace scripts {
struct SceneScriptCatalog {
    inline static constinit SceneScriptCatalog* head{};
    SceneScriptCatalog* next;
    const char* name;
    const SceneType* type;
    void (*construct)(void*);

    static const SceneScriptCatalog* find(const char* name) {
        const SceneScriptCatalog* found{};
        for (auto* entry = head; entry; entry = entry->next) {
            if (std::strcmp(entry->name, name)) continue;
            if (found && found->type != entry->type) return nullptr;
            found = entry;
        }
        return found;
    }
};

template<class T>
void append(SceneScriptCatalog*& entries, const char* name) {
    if constexpr (FixedScript<T> && requires { T{}; } &&
                  std::is_copy_constructible_v<T> && std::is_nothrow_destructible_v<T>) {
        static SceneScriptCatalog entry{};
        if (!entry.type) {
            entry = {entries, name, &ScenePool<T>::registration.type, [](void* p) { ::new (p) T{}; }};
            entries = &entry;
        }
    }
}

#if ALPHA_HAS_STATIC_REFLECTION
template<std::meta::info symbol> void publish(SceneScriptCatalog*& out) {
    if constexpr (std::meta::is_type(symbol) && std::meta::is_class_type(symbol)) {
        using T = [:symbol:];
        append<T>(out, std::define_static_string(std::meta::identifier_of(symbol)));
    }
}
#endif
}

}
