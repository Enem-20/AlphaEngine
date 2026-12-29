#pragma once

#include <Alpha/Engine/detail/SceneCodec.hpp>
#include <Alpha/Engine/detail/SceneTraversal.hpp>
#include <Alpha/Engine/detail/SceneGeometry.hpp>
#include <Alpha/Engine/GameJobs.hpp>
#include <Alpha/Engine/detail/RuntimeAccess.hpp>
#if __has_include(<string>)
#include <string>
#endif

namespace Alpha::Engine::detail { class SceneObjects; class WorldObjects; }

namespace Alpha::Engine::gameplay {

class GameObject final {
    friend class detail::SceneObjects;
    friend class detail::WorldObjects;
    void discardRegionDefaults();
    static Status captureBinding(GameWriter&, const detail::SceneCell&, unsigned schema);
    Status restoreBinding(GameReader&, detail::SceneColumn&, const detail::SceneCell&);
    friend class detail::SceneCodec;
    friend Alpha::Engine::FixedScriptContext;
    detail::SceneObjects* owner_{};
    unsigned id_{};
#if ALPHA_PS1
    union {
        unsigned next_{};
        detail::SceneColumn* firstScript_;
    };
#else
    unsigned next_{};
#endif
    bool enabled_{};
    Transform transform_{};
    detail::GameBuffer<char, GameLimits::dynamic ? 0 : GameLimits::objectNameBytes> name_;

    GameObject() = default;
    const char* rawName() const noexcept { return owner_ ? &name_[0] : ""; }
    unsigned index() const noexcept { return (id_ - 1) % detail::ObjectStorage::stride; }
    void* component(const detail::ScriptToken& token) const noexcept;
    bool editable() const noexcept;
public:
    using Handle = unsigned;
    [[nodiscard]] Result<const Material*> material() const;
    bool hasComponent(const char* name) const noexcept;
#if !ALPHA_PS1
    ComponentReader components() const noexcept;
#endif
    GameObject(const GameObject&) = delete;
    GameObject& operator=(const GameObject&) = delete;
    unsigned slot() const noexcept { return index(); }
    unsigned id() const noexcept { return owner_ ? id_ : 0; }
    detail::ScriptText name() const noexcept { return rawName(); }
    bool active() const noexcept { return owner_ && enabled_; }
    [[nodiscard]] Status captureRegion(GameWriter& out) const;
    [[nodiscard]] Status restoreRegion(GameReader& in);
    void setActive(bool enabled) noexcept { if (editable()) enabled_ = enabled; }
    Transform& transform() noexcept { return transform_; }
    const Transform& transform() const noexcept { return transform_; }

    template<class T> [[nodiscard]] Result<T*> addComponent(const T& value = {});
    template<class T> [[nodiscard]] Status removeComponent();
    template<class T> T* getComponent() noexcept {
        using Component = std::remove_cv_t<T>;
        if constexpr (std::is_same_v<Component, Transform>) return owner_ ? &transform_ : nullptr;
#if ALPHA_PS1
        else {
            auto* column = static_cast<detail::SceneColumn*>(detail::scriptToken<Component>.fixed);
            if (!owner_ || !column || column->owner != owner_ || index() >= column->extent) return nullptr;
            auto cell = detail::ScenePool<Component>::at(*column, index());
            return cell ? static_cast<T*>(cell.data) : nullptr;
        }
#else
        else return static_cast<T*>(component(detail::scriptToken<Component>));
#endif
    }
    template<class T> const T* getComponent() const noexcept {
        return const_cast<GameObject*>(this)->getComponent<T>();
    }
    [[nodiscard]] Result<Handle> addBehaviour(const char* type, const char* argument = "");
#if __has_include(<string>)
    [[nodiscard]] Result<Handle> addBehaviour(const std::string& type, const std::string& argument = {}) {
        if (std::strlen(type.c_str()) != type.size() || std::strlen(argument.c_str()) != argument.size())
            return fail("Invalid behaviour name or argument");
        return addBehaviour(type.c_str(), argument.c_str());
    }
#endif
    [[nodiscard]] Status setEnabled(Handle handle, bool enabled);
    [[nodiscard]] Status removeBehaviour(Handle handle);
    bool field(const char* component, const char* member, double& value, bool write, bool* boolean = nullptr,
               const char** text = nullptr, std::size_t* length = nullptr);
};

}

namespace Alpha::Engine::detail {

using SceneObject = gameplay::GameObject;

struct BehaviourHost {
    void* context{};
    Result<unsigned> (*add)(void*, SceneObject&, const char*, const char*){};
    Status (*enable)(void*, unsigned, unsigned, bool){};
    Status (*remove)(void*, unsigned, unsigned){};
    Status (*destroy)(void*, unsigned){};
#if !ALPHA_PS1 || ALPHA_SCENE_WORLD || ALPHA_GAME_WORLDS
    unsigned (*count)(void*, unsigned){};
    Status (*capture)(void*, unsigned, GameWriter&){};
    Status (*restore)(void*, SceneObject&, unsigned, GameReader&){};
#endif
};

class SceneObjects {
    friend SceneObject;
    friend class SceneCodec;
    friend struct SceneGeometry;
    static constexpr unsigned width = ObjectStorage::page;
    enum Phase : unsigned char { Fresh = 1, Awake, Enabled, Running, Paused };
    struct Page { SceneObject objects[width]; Page() = default; };
    ScenePages<Page, ObjectStorage::dynamic> pages_;
    SceneTraversal traversal_;
    unsigned end_{}, free_{}, size_{}, lastScript_{}, membershipRevision_{};
    const RuntimeAccess* access_{};
    void (*onCleanupError_)(const Status&) noexcept{};
    bool running_{};
    BehaviourHost host_{};
    ScriptHost viewport_{};
    SceneColumn* columns_{};
#if ALPHA_PS1
    alignas(16) unsigned char componentData_[GameLimits::componentBytes];
    ComponentArena componentArena_{componentData_, sizeof(componentData_)};
#else
    GameBuffer<SceneColumn*, 0> table_;
    unsigned slots_{};
#endif

    struct Guard {
        bool& lock;
        explicit Guard(bool& flag) : lock(flag) { lock = true; }
        ~Guard() { lock = false; }
    };

    SceneObject& at(unsigned i) noexcept { return pages_[ObjectStorage::pageIndex(i)].objects[ObjectStorage::offset(i)]; }
    const SceneObject& at(unsigned i) const noexcept { return pages_[ObjectStorage::pageIndex(i)].objects[ObjectStorage::offset(i)]; }
    bool reserve(unsigned n) { return n <= ObjectStorage::capacity && pages_.ensure(ObjectStorage::pagesFor(n)); }

    SceneColumn* lookup(const ScriptToken& token) const noexcept {
#if !ALPHA_PS1
        if constexpr (GameLimits::dynamic) {
            if (!token.slot || token.slot > slots_) return nullptr;
            return const_cast<SceneObjects*>(this)->table_[token.slot - 1];
        }
#endif
        auto* column = static_cast<SceneColumn*>(token.fixed);
        return column && column->owner == this ? column : nullptr;
    }

#if ALPHA_PS1
    void reclaimComponents() noexcept {
        for (auto* column = columns_; column; column = column->next)
            column->reclaim();
    }
#endif

    bool bindPage(SceneColumn& column, unsigned length) {
        if (column.reserve(length)) return true;
#if ALPHA_PS1
        reclaimComponents();
        return column.reserve(length);
#else
        return false;
#endif
    }

    SceneColumn* bind(const SceneType& type, unsigned length) {
        if (auto* column = lookup(type.token)) return bindPage(*column, length) ? column : nullptr;
        auto** link = &columns_;
        while (*link && (*link)->type->key < type.key) link = &(*link)->next;
        if (*link && (*link)->type->key == type.key) return nullptr;
#if !ALPHA_PS1
        if constexpr (GameLimits::dynamic) {
            if (!table_.ensure(type.token.slot)) return nullptr;
            while (slots_ < type.token.slot) table_[slots_++] = nullptr;
        }
#endif
        auto* column = type.create();
        if (!column) return nullptr;
#if ALPHA_PS1
        column->arena = &componentArena_;
#endif
        if (!bindPage(*column, length)) {
            type.release(column);
            return nullptr;
        }
        column->owner = this;
        column->next = *link;
        *link = column;
#if !ALPHA_PS1
        if constexpr (GameLimits::dynamic) table_[type.token.slot - 1] = column;
        else
#endif
        type.token.fixed = column;
        return column;
    }

#if ALPHA_PS1
    Status reserve(const SceneReservePlan& plan) {
        if (!reserve(plan.end_)) return fail("Scene allocation failed");
        for (unsigned i = 0; i < plan.size_; ++i) {
            const auto& entry = plan.columns_[i];
            auto* column = bind(*entry.type, 0);
            if (!column) return fail("Component storage unavailable");
            for (auto pages = entry.pages; pages; pages &= pages - 1) {
                const auto end = (std::countr_zero(pages) + 1u) << entry.type->pageShift;
                if (!column->reserve(end < entry.end ? end : entry.end))
                    return fail("Component storage exhausted");
            }
        }
        return {};
    }

    static SceneColumn*& scriptLink(SceneObject& object, const SceneColumn& column) {
        auto** link = &object.firstScript_;
        while (*link && (*link)->type->key < column.type->key)
            link = &(*link)->cell(object.index()).script->nextScript;
        return *link;
    }

    static void linkScript(SceneObject& object, SceneColumn& column, SceneScript& script) {
        auto& link = scriptLink(object, column);
        script.nextScript = link;
        link = &column;
    }
#endif

    SceneColumn* behaviour(unsigned index, unsigned handle) const noexcept {
        for (auto* column = columns_; column; column = column->next) {
            if (!column->type->event) continue;
            if (auto cell = column->cell(index); cell && cell.script->handle == handle) return column;
        }
        return nullptr;
    }

    FixedScriptContext scriptContext(SceneObject& object, GameInput input, SceneScript& script) const {
        auto host = viewport_;
        if (script.handle) host.argument = script.argument.data();
        return FixedScriptContext{object, input, host};
    }

    Status dispatch(const SceneType& type, SceneCell cell, SceneObject& object,
                    GameInput input, float dt, bool destroy) {
        auto context = scriptContext(object, input, *cell.script);
        const bool active = object.active() && !cell.script->disabled;
        auto& phase = *cell.phase;
        auto step = [&](Event event, Phase next) {
            auto status = type.event(event, cell.data, context, dt);
            if (status) phase = next;
            return status;
        };
        if (destroy) {
            if (phase == Enabled || phase == Running)
                reportCleanup(step(Event::OnDisable, phase == Running ? Paused : Awake));
            if (phase != Fresh) reportCleanup(step(Event::OnDestroy, Fresh));
            return {};
        }
        if (!active) {
            if (phase == Enabled || phase == Running)
                if (auto status = step(Event::OnDisable, phase == Running ? Paused : Awake); !status) return status;
            return {};
        }
        if (phase == Fresh)
            if (auto status = step(Event::Awake, Awake); !status) return status;
        if (phase == Awake || phase == Paused)
            if (auto status = step(Event::OnEnable, phase == Paused ? Running : Enabled); !status) return status;
        if (phase == Enabled)
            if (auto status = step(Event::Start, Running); !status) return status;
        return step(Event::Update, Running);
    }

    void activate([[maybe_unused]] SceneObject& object, SceneColumn& column, SceneCell cell) {
        *cell.phase = Fresh;
#if ALPHA_PS1
        if (cell.script) linkScript(object, column, *cell.script);
#endif
        ++column.count;
        ++membershipRevision_;
    }

    Status erase(SceneObject& object, SceneColumn* column) {
        if (!column) return fail("Unknown component");
        auto cell = column->cell(object.index());
        if (!cell) return fail("Unknown component");
        Guard guard(running_);
        if (column->type->event)
            if (auto status = dispatch(*column->type, cell, object, {}, 0, true); !status) return status;
#if ALPHA_PS1
        if (cell.script) scriptLink(object, *column) = cell.script->nextScript;
#endif
        column->erase(cell);
        ++membershipRevision_;
        return {};
    }

    bool hasScripts() const noexcept {
        for (auto* column = columns_; column; column = column->next)
            if (column->type->event && column->count) return true;
        return false;
    }

    Status visit(SceneObject& object, GameInput input, float dt, bool destroy) {
#if ALPHA_PS1
        for (auto* column = object.firstScript_; column;) {
            auto cell = column->cell(object.index());
            auto* next = cell.script->nextScript;
            if (!destroy && *cell.phase == Running && object.active() && !cell.script->disabled) {
                auto context = scriptContext(object, input, *cell.script);
                if (auto status = column->type->event(Event::Update, cell.data, context, dt); !status) return status;
                column = next;
                continue;
            }
#else
        for (auto* column = columns_; column; column = column->next) {
            if (!column->type->event) continue;
            auto cell = column->cell(object.index());
            if (!cell) continue;
#endif
            auto status = dispatch(*column->type, cell, object, input, dt, destroy);
            if (!status) return status;
#if ALPHA_PS1
            column = next;
#endif
        }
        return {};
    }

    void clear() {
        ++membershipRevision_;
        traversal_.cancel();
        for (auto* column = columns_; column; column = column->next)
            for (unsigned i = 0; i < column->extent && column->count; ++i)
                if (auto cell = column->cell(i)) column->erase(cell);
        for (unsigned i = 0; i < end_; ++i) at(i).owner_ = nullptr;
        end_ = free_ = size_ = 0;
    }

public:
    using Object = SceneObject;
    template<class> static constexpr bool hasComponentType = true;

    SceneObjects() = default;
    SceneObjects(const SceneObjects&) = delete;
    SceneObjects& operator=(const SceneObjects&) = delete;
    ~SceneObjects() {
        (void)shutdown();
        clear();
        while (columns_) {
            auto* column = columns_;
            columns_ = column->next;
            auto* type = column->type;
            if constexpr (!GameLimits::dynamic) type->token.fixed = nullptr;
            type->release(column);
        }
    }

    void attach(BehaviourHost host) noexcept { host_ = host; }
    void setViewport(unsigned width, unsigned height) noexcept { viewport_ = {width, height}; }
    void setAccess(const RuntimeAccess& access, void (*report)(const Status&) noexcept) noexcept {
        access_ = &access;
        onCleanupError_ = report;
    }
    void reportCleanup(const Status& status) const noexcept {
        if (!status && onCleanupError_) onCleanupError_(status);
    }
    void setHost(ScriptHost host) noexcept { viewport_ = host; }
    unsigned membershipRevision() const noexcept { return membershipRevision_; }
    unsigned size() const noexcept { return size_; }
    unsigned extent() const noexcept { return end_; }

    [[nodiscard]] Result<SceneObject*> createObject(const char* name) {
        if (running_) return fail("Scene is updating");
        if (!name) return fail("Invalid object name");
        const auto length = std::strlen(name);
        if (length >= ~0u || (!GameLimits::dynamic && length >= GameLimits::objectNameBytes))
            return fail("Object name too long");
        if (!free_ && (end_ == ObjectStorage::capacity || !reserve(end_ + 1))) return fail("Scene capacity exceeded");
        unsigned index = free_ ? free_ - 1 : end_;
        auto& object = at(index);
        if (!object.name_.ensure(unsigned(length) + 1)) return fail("Object name allocation failed");
        if (free_ && !traversal_.reuse(index)) return fail("Scene iteration allocation failed");
        std::memmove(object.name_.data(), name, length + 1);
        if (free_) free_ = object.next_;
        else ++end_;
        object.owner_ = this;
#if ALPHA_PS1
        object.firstScript_ = nullptr;
#endif
        object.enabled_ = true;
        object.transform_ = {};
        if (!object.id_ || object.id_ > ~0u - ObjectStorage::stride) object.id_ = index + 1;
        else object.id_ += ObjectStorage::stride;
        ++size_;
        ++membershipRevision_;
        return &object;
    }

    SceneObject* findObject(unsigned id) noexcept {
        if (!id) return nullptr;
        const unsigned index = (id - 1) % ObjectStorage::stride;
        if (index >= end_ || at(index).id() != id) return nullptr;
        return &at(index);
    }
    const SceneObject* findObject(unsigned id) const noexcept {
        return const_cast<SceneObjects*>(this)->findObject(id);
    }

    [[nodiscard]] Status destroyObject(unsigned id) {
        if (running_) return fail("Scene is updating");
        auto* object = findObject(id);
        if (!object) return fail("Unknown object");
        Guard guard(running_);
        if (auto status = visit(*object, {}, 0, true); !status) return status;
        // Teardown unlinks all Lua entries, even when a callback fails.
        // Complete the removal and report the diagnostic separately.
        auto cleaned = host_.destroy ? host_.destroy(host_.context, id) : Status{};
        const unsigned index = object->index();
        for (auto* column = columns_; column; column = column->next)
            if (auto cell = column->cell(index)) column->erase(cell);
        object->owner_ = nullptr;
        object->next_ = free_;
        free_ = index + 1;
        --size_;
        ++membershipRevision_;
        reportCleanup(cleaned);
        return {};
    }

    template<class F> void eachObject(F&& visit) {
        traversal_.each(end_, [&](unsigned i) {
            auto& object = at(i);
            if (object.owner_) visit(object);
        });
    }
    template<class F> void eachObject(F&& visit) const {
        for (unsigned i = 0, end = end_; i < end; ++i) if (at(i).owner_) visit(at(i));
    }
    template<class... T, class F> void each(F&& visit) {
        eachVisible<T...>([](unsigned) { return true; }, static_cast<F&&>(visit));
    }
    template<class... T, class Predicate, class F> void eachVisible(Predicate visible, F&& visit) {
        auto match = [&](T*... components) {
            if ((components && ...)) visit(*components...);
        };
        eachObject([&](SceneObject& object) {
            if (!visible(object.id())) return;
            if constexpr (sizeof...(T) == 1 && (std::is_same_v<std::remove_cv_t<T>, SceneObject> && ...))
                match(&object);
            else match(object.getComponent<T>()...);
        });
    }
    template<class... T, class F> void each(F&& visit) const {
        eachObject([&](const SceneObject& object) {
            if constexpr (sizeof...(T) == 1 && (std::is_same_v<std::remove_cv_t<T>, SceneObject> && ...))
                visit(object);
            else if ((object.getComponent<T>() && ...)) visit(*object.getComponent<T>()...);
        });
    }

    [[nodiscard]] Status tick(float dt, GameInput input, GameJobs& jobs) {
        if (running_) return fail("Scene is updating");
        if (!(dt >= 0 && dt <= 3.4e38f)) return fail("Invalid delta time");
        if (!hasScripts()) return {};
        Guard guard(running_);
        return jobs.parallelFor(end_, [&](std::size_t index) -> Status {
            auto& object = at(static_cast<unsigned>(index));
            if (!object.owner_) return {};
            return visit(object, input, dt, false);
        });
    }
    [[nodiscard]] Status shutdown() {
        if (running_) return fail("Scene is updating");
        traversal_.cancel();
        if (!hasScripts()) return {};
        Guard guard(running_);
        for (unsigned i = 0; i < end_; ++i) {
            auto& object = at(i);
            if (!object.owner_) continue;
            if (auto status = visit(object, {}, 0, true); !status) return status;
        }
        return {};
    }
    template<class T> bool has() const noexcept {
        const auto* column = lookup(scriptToken<T>);
        return column && column->count;
    }

    bool hasMeshes() const noexcept { return SceneGeometry::present(*this); }
    template<class Paint = std::nullptr_t>
    [[nodiscard]] Status drawMeshes(GameMeshRenderer& renderer, Paint paint = nullptr) const {
        return SceneGeometry::draw(*this, renderer, paint);
    }

    [[nodiscard]] Status write(GameWriter& writer) const { return SceneCodec::write(*this, writer); }
    [[nodiscard]] Status verify(GameReader& reader, SceneOwners* owners = nullptr,
                                SceneReservePlan* plan = nullptr) const {
        return SceneCodec::verify(*this, reader, owners, plan);
    }
    template<class Close> [[nodiscard]] Status replace(GameReader& reader, Close&& close,
                                                       const SceneReservePlan* plan = nullptr) {
        return SceneCodec::replace(*this, reader, static_cast<Close&&>(close), plan);
    }
    [[nodiscard]] Status read(GameReader& reader) { return replace(reader, [] {}); }
    void discard() {
        reportCleanup(shutdown());
        clear();
    }
};

}

namespace Alpha::Engine::gameplay {

inline bool GameObject::hasComponent(const char* name) const noexcept {
    if (!owner_ || !name) return false;
    for (auto* column = owner_->columns_; column; column = column->next) {
        const auto& type = *column->type;
        if (type.name && (!std::strcmp(type.name, name) || !std::strcmp(type.alias, name)) && column->cell(index()))
            return true;
    }
    return false;
}

inline Result<const Material*> GameObject::material() const {
    if (auto* explicitMaterial = getComponent<Material>()) return explicitMaterial;
    const Material* selected{};
    if (owner_) for (auto* column = owner_->columns_; column; column = column->next) {
        if (!column->type->material || !column->cell(index())) continue;
        if (selected) return fail("Multiple material classes require an explicit Material");
        selected = &column->type->material();
    }
    return selected;
}

#if !ALPHA_PS1
inline ComponentReader GameObject::components() const noexcept {
    return {this, [](const void* context, const char* name) noexcept -> ComponentView {
        const auto& object = *static_cast<const GameObject*>(context);
        if (!object.owner_ || !name) return {};
        for (auto* column = object.owner_->columns_; column; column = column->next) {
            const auto& type = *column->type;
            if (!type.name || (std::strcmp(type.name, name) && std::strcmp(type.alias, name))) continue;
            if (auto cell = column->cell(object.index())) {
                auto view = type.attributes;
                view.instance = cell.data;
                return view;
            }
        }
        return {};
    }, detail::SceneType::count, [](const void* context, std::size_t index, const char** alias) noexcept -> const char* {
        const auto& object = *static_cast<const GameObject*>(context);
        if (!object.owner_) return nullptr;
        auto* column = object.owner_->columns_;
        while (column && index) { column = column->next; --index; }
        if (!column || !column->cell(object.index())) return nullptr;
        if (alias) *alias = column->type->alias;
        return column->type->name;
    }};
}
#endif

inline bool GameObject::editable() const noexcept {
    return owner_ && (!owner_->access_ || owner_->access_->requireOwner()) && !owner_->running_;
}
// A handle identifies one lifetime only. Save the binding and lifecycle,
// including anonymous C++ components without a handle.
inline Status GameObject::captureBinding(GameWriter& out, const detail::SceneCell& cell, unsigned schema) {
    auto& script = *cell.script;
    const bool named = script.handle != 0;
    if (auto s = out.write(schema, *cell.phase, named); !s) return s;
    if (!named) return {};
    auto length = unsigned(std::strlen(script.argument.data()));
    if (auto s = out.write(script.disabled, length); !s) return s;
    return out.writeBytes(script.argument.data(), length);
}

inline Status GameObject::captureRegion(GameWriter& out) const {
    if (!editable()) return fail("Cannot stream a busy object");
    unsigned count{};
#if !ALPHA_PS1 || ALPHA_SCENE_WORLD || ALPHA_GAME_WORLDS
    const auto& host = owner_->host_;
    const auto lua = host.count ? host.count(host.context, id_) : 0;
    if (lua) count = detail::nativeHandleBit;
#endif
    const auto slot = index();
    for (auto* c = owner_->columns_; c; c = c->next) {
#if ALPHA_PS1
        // Counting only needs the occupancy byte, not the data or the
        // script pointer supplied by the type-specific cell accessor.
        if (slot >= c->extent) continue;
        const auto shift = c->type->pageShift;
        const auto* phases = c->pagePhases(slot >> shift);
        if (phases && phases[slot & ((1u << shift) - 1)]) ++count;
#else
        if (c->cell(slot)) ++count;
#endif
    }
    if (!out.tryWrite(enabled_, transform_, count)) return fail("World object too large");
    for (auto* c = owner_->columns_; c; c = c->next) {
        auto cell = c->cell(slot);
        if (!cell) continue;
        if (!out.tryWrite(c->type->key)) return fail("World component too large");
        if (cell.script)
            if (auto s = captureBinding(out, cell, c->type->schema); !s) return s;
        if (auto s = c->type->save(out, cell.data); !s) return s;
    }
#if !ALPHA_PS1 || ALPHA_SCENE_WORLD || ALPHA_GAME_WORLDS
    if (lua) {
        if (!host.capture || !out.tryWrite(lua)) return fail("Cannot save world Lua");
        return host.capture(host.context, id_, out);
    }
#endif
    return {};
}

inline void GameObject::discardRegionDefaults() {
    // No events have run on the freshly admitted defaults.
#if !ALPHA_PS1 || ALPHA_SCENE_WORLD || ALPHA_GAME_WORLDS
    const auto& host = owner_->host_;
    if (host.destroy) owner_->reportCleanup(host.destroy(host.context, id_));
#endif
#if ALPHA_PS1
    firstScript_ = nullptr;
#endif
    for (auto* column = owner_->columns_; column; column = column->next)
        if (auto cell = column->cell(index())) {
            column->erase(cell);
            ++owner_->membershipRevision_;
        }
}

inline Status GameObject::restoreBinding(GameReader& in, detail::SceneColumn& column, const detail::SceneCell& cell) {
    const auto* type = column.type;
    auto& script = *cell.script;
    unsigned schema{};
    unsigned char phase{};
    bool named{}, disabled{};
    if (!in.tryRead(schema, phase, named) || schema != type->schema ||
        phase < detail::SceneObjects::Fresh || phase > detail::SceneObjects::Paused)
        return fail("Invalid world script");
    if (named) {
        unsigned length{};
        if (!in.tryRead(disabled, length) || length == ~0u ||
            (!GameLimits::dynamic && length >= GameLimits::scriptArgumentBytes) ||
            owner_->lastScript_ == detail::nativeHandleBit - 1)
            return fail("Invalid world script argument");
        auto bytes = in.readBytes(length);
        if (!bytes || !script.argument.ensure(length + 1)) return fail("World script argument unavailable");
        for (unsigned j = 0; j < length; ++j)
            if (!(*bytes)[j]) return fail("Invalid world script argument");
        std::memcpy(script.argument.data(), *bytes, length);
        script.argument[length] = 0;
    }
    if (phase == detail::SceneObjects::Running) phase = detail::SceneObjects::Paused;
    if (phase == detail::SceneObjects::Enabled) phase = detail::SceneObjects::Awake;
    if (auto s = type->restore(in, cell.data); !s) return s;
    owner_->activate(*this, column, cell);
    *cell.phase = phase;
    if (named) {
        script.handle = detail::nativeHandleBit | ++owner_->lastScript_;
        script.disabled = disabled;
    }
    return {};
}

inline Status GameObject::restoreRegion(GameReader& in) {
    unsigned count{};
    if (!editable() || !in.tryRead(enabled_, transform_, count))
        return fail("Invalid world object record");
    const bool lua = count & detail::nativeHandleBit;
    count &= ~detail::nativeHandleBit;
    if (count > detail::SceneType::count) return fail("Invalid world component count");
    for (unsigned i = 0; i < count; ++i) {
        unsigned key{};
        if (!in.tryRead(key)) return fail("Missing world component");
        auto* type = detail::SceneType::find(key);
        if (!type) return fail("Unsupported world component");
        auto* column = owner_->bind(*type, index() + 1);
        if (!column) return fail("World component storage exhausted");
        auto cell = column->cell(index());
        if (cell) return fail("World restore needs a new object");
        if (cell.script) {
            if (auto s = restoreBinding(in, *column, cell); !s) return s;
        } else {
            if (auto s = type->restore(in, cell.data); !s) return s;
            owner_->activate(*this, *column, cell);
        }
    }
    if (lua) {
#if !ALPHA_PS1 || ALPHA_SCENE_WORLD || ALPHA_GAME_WORLDS
        const auto& host = owner_->host_;
        unsigned total{};
        if (host.restore && in.tryRead(total) && total && (GameLimits::dynamic || total <= GameLimits::luaInstances))
            return host.restore(host.context, *this, total, in);
#endif
        return fail("Invalid or unavailable world Lua");
    }
    return {};
}
inline void* GameObject::component(const detail::ScriptToken& token) const noexcept {
    if (!owner_) return nullptr;
    auto* column = owner_->lookup(token);
    if (!column) return nullptr;
    auto cell = column->cell(index());
    return cell ? cell.data : nullptr;
}

template<class T> Result<T*> GameObject::addComponent(const T& value) {
    if (!editable()) return fail("Object unavailable or scene updating");
    if constexpr (std::is_same_v<T, Transform>) return fail("Object already has a transform");
    auto* column = owner_->bind(detail::ScenePool<T>::descriptor, index() + 1);
    if (!column) return fail("Component storage unavailable");
    auto cell = column->cell(index());
    if (cell) return fail("Duplicate component");
    auto* result = ::new (cell.data) T(value);
    owner_->activate(*this, *column, cell);
    return result;
}
template<class T> Status GameObject::removeComponent() {
    if (!editable()) return fail("Object unavailable or scene updating");
    if constexpr (std::is_same_v<T, Transform>) return fail("Cannot remove transform");
    return owner_->erase(*this, owner_->lookup(detail::scriptToken<T>));
}
inline Result<GameObject::Handle> GameObject::addBehaviour(const char* type, const char* argument) {
    if (!editable() || !type || !argument) return fail("Behaviour unavailable");
    if (!std::strcmp(type, "Lua")) {
        if (!owner_->host_.add) return fail("Lua unavailable");
        return owner_->host_.add(owner_->host_.context, *this, type, argument);
    }
    const auto* entry = detail::scripts::SceneScriptCatalog::find(type);
    if (!entry) return fail("Unknown or ambiguous behaviour");
    if (owner_->lastScript_ == detail::nativeHandleBit - 1) return fail("Behaviour handles exhausted");
    const auto length = std::strlen(argument);
    if (length >= ~0u || (!GameLimits::dynamic && length >= GameLimits::scriptArgumentBytes))
        return fail("Script argument too long");
    auto* column = owner_->bind(*entry->type, index() + 1);
    if (!column) return fail("Component storage unavailable");
    auto cell = column->cell(index());
    if (cell) return fail("Duplicate component");
    auto* script = cell.script;
    if (!script->argument.ensure(unsigned(length) + 1)) return fail("Script argument allocation failed");
    std::memmove(script->argument.data(), argument, length + 1);
    entry->construct(cell.data);
    owner_->activate(*this, *column, cell);
    script->handle = detail::nativeHandleBit | ++owner_->lastScript_;
    return script->handle;
}
inline Status GameObject::setEnabled(Handle handle, bool enabled) {
    if (!editable()) return fail("Behaviour unavailable");
    if (handle & detail::nativeHandleBit) {
        auto* column = owner_->behaviour(index(), handle);
        if (!column) return fail("Unknown behaviour");
        column->cell(index()).script->disabled = !enabled;
        return {};
    }
    if (!owner_->host_.enable) return fail("Behaviour unavailable");
    return owner_->host_.enable(owner_->host_.context, id_, handle, enabled);
}
inline Status GameObject::removeBehaviour(Handle handle) {
    if (!editable()) return fail("Behaviour unavailable");
    if (handle & detail::nativeHandleBit) return owner_->erase(*this, owner_->behaviour(index(), handle));
    if (!owner_->host_.remove) return fail("Behaviour unavailable");
    return owner_->host_.remove(owner_->host_.context, id_, handle);
}
inline bool GameObject::field(const char* component, const char* member, double& value, bool write, bool* boolean,
                              const char** text, std::size_t* length) {
    if (!owner_ || !component) return false;
    for (auto* column = owner_->columns_; column; column = column->next) {
        if (!column->type->field) continue;
        if (auto cell = column->cell(index()))
            if (column->type->field(cell.data, component, member, value, write, boolean, text, length)) return true;
    }
    return false;
}

}
