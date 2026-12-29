#pragma once

#include <Alpha/Engine/FixedScript.hpp>
#include <Alpha/Engine/GameArchive.hpp>
#include <Alpha/Engine/GameMemory.hpp>
#include <Alpha/Engine/GameMesh.hpp>
#include <Alpha/Engine/detail/ScriptFields.hpp>
#include <Alpha/Engine/GameScene.hpp>
#include <cstring>
#if ALPHA_PS1
#include <Alpha/Engine/detail/ComponentArena.hpp>
#include <bit>
#endif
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

using SceneCellVisitor = Status (*)(void*, unsigned, SceneCell);

struct SceneType {
    inline static constinit SceneType* catalog{};
    inline static constinit unsigned count{};

    SceneType* next;
    ScriptToken& token;
    unsigned key;
    unsigned schema;
#if ALPHA_PS1
    SceneColumn* fixed;
    void** pages;
    SceneColumn* create() const noexcept;
    void release(SceneColumn*) const noexcept;
#else
    SceneColumn* (*create)();
    void (*release)(SceneColumn*);
#endif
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
#else
    unsigned pageShift{}, pageBytes{}, phaseOffset{};
#endif

    static const SceneType* find(unsigned key) {
        for (auto* type = catalog; type; type = type->next)
            if (type->key == key) return type;
        return nullptr;
    }
};

// Registered only by pools that explicitly accept a previous layout.
// One lookup per mismatched column keeps the common component codec unchanged.
struct SceneMigration {
    inline static constinit SceneMigration* head{};
    SceneMigration* next;
    unsigned key, schema;
    const SceneType* target;
    Status (*restore)(GameReader&, void*);

    static const SceneMigration* find(unsigned key, unsigned schema, const SceneType* registered) {
        const SceneMigration* found{};
        for (auto* entry = head; entry; entry = entry->next) {
            if (entry->key != key) continue;
            if (found || entry->schema != schema || (registered && registered != entry->target)) return nullptr;
            found = entry;
        }
        return found;
    }
};

struct SceneColumn {
    const SceneType* type{};
#if ALPHA_PS1
    void** pages{};
#else
    void* storage{};
#endif
    SceneColumn* next{};
    const void* owner{};
    unsigned count{}, extent{};
#if ALPHA_PS1
    ComponentArena* arena{};

    const unsigned char* pagePhases(unsigned index) const noexcept {
        auto* page = static_cast<const unsigned char*>(pages[index]);
        return page ? page + type->phaseOffset : nullptr;
    }
    void reclaim() noexcept {
        const auto width = 1u << type->pageShift;
        for (unsigned base = 0; base < extent; base += width) {
            const auto slot = base >> type->pageShift;
            auto* phases = pagePhases(slot);
            if (!phases) continue;
            unsigned i = 0;
            while (i < width && !phases[i]) ++i;
            if (i < width) continue;
            arena->release(pages[slot], type->pageBytes);
            pages[slot] = nullptr;
        }
    }
#endif

    SceneCell cell(unsigned index) const noexcept {
        return index < extent ? type->at(*this, index) : SceneCell{};
    }
    Status visitCells(unsigned limit, void* context, SceneCellVisitor visit) const {
        if (limit > extent) limit = extent;
#if ALPHA_PS1
        const auto width = 1u << type->pageShift;
        for (unsigned base = 0; base < limit; base += width) {
            const auto* phases = pagePhases(base >> type->pageShift);
            if (!phases) continue;
            const auto count = limit - base < width ? limit - base : width;
            for (unsigned offset = 0; offset < count; ++offset) {
                if (!phases[offset]) continue;
                const auto index = base + offset;
                if (auto status = visit(context, index, type->at(*this, index)); !status) return status;
            }
        }
#else
        for (unsigned i = 0; i < limit; ++i)
            if (auto entry = cell(i))
                if (auto status = visit(context, i, entry); !status) return status;
#endif
        return {};
    }
    bool reserve(unsigned length) {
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

#if ALPHA_PS1
inline SceneColumn* SceneType::create() const noexcept {
    if (fixed->type) return nullptr;
    fixed->type = this;
    fixed->pages = pages;
    return fixed;
}

inline void SceneType::release(SceneColumn* column) const noexcept {
    const unsigned width = 1u << pageShift;
    for (unsigned i = 0; i < GameLimits::objects; i += width)
        pages[i >> pageShift] = nullptr;
    *column = {};
}
#else
template<class Page>
class SparseComponentPages {
    GameBuffer<Page*, 0> pages_;
    unsigned extent_{};
public:
    ~SparseComponentPages() {
        while (extent_) delete pages_[--extent_];
    }
    bool ensure(unsigned count) {
        if (!count) return true;
        if (count > extent_) {
            if (!pages_.ensure(count)) return false;
            while (extent_ < count) pages_[extent_++] = nullptr;
        }
        auto*& slot = pages_[count - 1];
        if (!slot) slot = new (std::nothrow) Page{};
        return slot != nullptr;
    }
    Page* operator[](unsigned index) const noexcept { return pages_[index]; }
};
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
    static constexpr unsigned width = ObjectStorage::dynamic ? (sizeof(T) > 128 ? 4 : 16) : ObjectStorage::page;
#endif
    struct Page {
        alignas(T) unsigned char cells[width][sizeof(T)];
        unsigned char phases[width]{};
        struct Empty {};
        [[no_unique_address]] std::conditional_t<FixedScript<T>, SceneScript[width], Empty> scripts{};
    };
#if ALPHA_PS1
    static_assert(std::is_trivially_destructible_v<Page> && std::is_standard_layout_v<Page>);
    static constexpr unsigned pageCount = (GameLimits::objects + width - 1) / width;
    inline static constinit void* pages[pageCount]{};
    inline static constinit SceneColumn column{};
#else
    std::conditional_t<ObjectStorage::dynamic, SparseComponentPages<Page>, ScenePages<Page, false>> pages;
    SceneColumn column{};
#endif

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

#if !ALPHA_PS1
    static SceneColumn* create() {
        ScenePool* pool;
        if constexpr (ObjectStorage::dynamic) {
            pool = new (std::nothrow) ScenePool{};
            if (!pool) return nullptr;
        } else {
            static ScenePool fixed{};
            if (fixed.column.type) return nullptr;
            pool = &fixed;
        }
        pool->column = {&descriptor, pool};
        return &pool->column;
    }

    static void release(SceneColumn* column) {
        if constexpr (ObjectStorage::dynamic) {
            delete static_cast<ScenePool*>(column->storage);
            return;
        }
        *column = {};
    }
#endif

    static bool reserve(SceneColumn& column, unsigned length) {
#if ALPHA_PS1
        if (!length) return true;
        if (length > GameLimits::objects) return false;
        auto& page = column.pages[(length - 1) / width];
        if (page) return true;
        auto storage = column.arena->allocate(sizeof(Page), alignof(Page));
        if (!storage) return false;
        page = ::new (storage) Page{};
        return true;
#else
        auto& pages = static_cast<ScenePool*>(column.storage)->pages;
        return pages.ensure(length / width + (length % width != 0));
#endif
    }

    static Page* address(Page* slot) noexcept { return slot; }
    static Page* address(Page& slot) noexcept { return &slot; }

    static SceneCell at(const SceneColumn& column, unsigned index) {
#if ALPHA_PS1
        auto* selected = static_cast<Page*>(column.pages[index / width]);
#else
        auto* selected = address(static_cast<ScenePool*>(column.storage)->pages[index / width]);
#endif
        if (!selected) return {};
        auto& page = *selected;
        const auto offset = index % width;
        SceneCell cell{page.cells[offset], &page.phases[offset]};
        if constexpr (FixedScript<T>) cell.script = &page.scripts[offset];
        return cell;
    }

#if !ALPHA_PS1
    [[gnu::cold]]
#endif
    static Status save(GameWriter& writer, const void* pointer) {
        if constexpr (!requires { T{}; }) return fail("Component has no default constructor");
        else if constexpr (std::is_void_v<State>) return {};
        else if constexpr (!schema) return fail("Unsupported component schema");
        else return writer.write(checkpoint(*static_cast<const T*>(pointer)));
    }

#if !ALPHA_PS1
    [[gnu::cold]]
#endif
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
#if ALPHA_PS1
                   &column, pages,
#else
                   create, release,
#endif
                   reserve, at, [](void* p) { static_cast<T*>(p)->~T(); }, save, restore} {
            type.token.slot = ++SceneType::count;
            SceneType::catalog = &type;
            if constexpr (std::is_same_v<State, T> && binary::ComponentUpgrade<T>) {
                using Previous = typename T::Previous;
                static_assert(fixedSchema<Previous>() && schema, "Migration requires serializable layouts");
                static constinit SceneMigration entry{};
                entry = {SceneMigration::head, fixed_detail::name<Previous>(), fixedSchema<Previous>(), &type,
                    [](GameReader& reader, void* pointer) -> Status {
                        if (!pointer) return reader.verifyType<Previous>();
                        Previous old{};
                        if (auto result = reader.read(old); !result) return result;
                        ::new (pointer) T(T::upgrade(static_cast<const Previous&>(old)));
                        return {};
                    }};
                SceneMigration::head = &entry;
            }
#if ALPHA_PS1
            type.pageShift = std::countr_zero(width);
            type.pageBytes = sizeof(Page);
            type.phaseOffset = offsetof(Page, phases);
#endif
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
