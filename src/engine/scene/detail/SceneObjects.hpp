#pragma once

#include <Alpha/Engine/detail/SceneColumns.hpp>
#include <Alpha/Engine/GameJobs.hpp>
#if __has_include(<string>)
#include <string>
#endif

namespace Alpha::Engine::detail { class SceneObjects; class SceneAtlas; }

namespace Alpha::Engine::gameplay {

class GameObject final {
    friend class detail::SceneObjects;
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
#if ALPHA_PS1
    friend class detail::SceneAtlas;
    mutable const Rectangle* plainRectangle_{};
#endif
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
    unsigned id() const noexcept { return owner_ ? id_ : 0; }
    detail::ScriptText name() const noexcept { return rawName(); }
    bool active() const noexcept { return owner_ && enabled_; }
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

struct SceneOwners {
    mutable GameBuffer<unsigned, ObjectStorage::dynamic ? 0 : ObjectStorage::capacity> ids;
    unsigned end{};
    bool contains(unsigned id) const noexcept {
        if (!id) return false;
        const unsigned index = (id - 1) % ObjectStorage::stride;
        return index < end && ids[index] == id;
    }
};

struct BehaviourHost {
    void* context{};
    Result<unsigned> (*add)(void*, SceneObject&, const char*, const char*){};
    Status (*enable)(void*, unsigned, unsigned, bool){};
    Status (*remove)(void*, unsigned, unsigned){};
    Status (*destroy)(void*, unsigned){};
};

class SceneObjects {
    friend SceneObject;
    static constexpr unsigned width = ObjectStorage::page;
    enum Phase : unsigned char { Fresh = 1, Awake, Enabled, Running, Paused };
    struct Page { SceneObject objects[width]; Page() = default; };
    ScenePages<Page, ObjectStorage::dynamic> pages_;
    unsigned end_{}, free_{}, size_{}, lastScript_{};
    bool running_{};
    BehaviourHost host_{};
    ScriptHost viewport_{};
    SceneColumn* columns_{};
#if ALPHA_PS1
    alignas(16) unsigned char componentData_[GameLimits::componentBytes];
    GameArena componentArena_{componentData_, sizeof(componentData_)};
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

    SceneColumn* bind(const SceneType& type, unsigned length) {
        if (auto* column = lookup(type.token)) return column->reserve(length) ? column : nullptr;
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
        if (!column->reserve(length)) {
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
        if (!active || destroy) {
            if (phase == Enabled || phase == Running)
                if (auto status = step(Event::OnDisable, phase == Running ? Paused : Awake); !status) return status;
            if (destroy && phase != Fresh) return step(Event::OnDestroy, Fresh);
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

    Status erase(SceneObject& object, SceneColumn* column) {
        if (!column) return fail("Unknown component");
        auto cell = column->cell(object.index());
        if (!cell) return fail("Unknown component");
        Guard guard(running_);
        if (column->type->event)
            if (auto status = dispatch(*column->type, cell, object, {}, 0, true); !status) return status;
#if ALPHA_PS1
        if (cell.script) scriptLink(object, *column) = cell.script->nextScript;
        object.plainRectangle_ = nullptr;
#endif
        column->erase(cell);
        return {};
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
        for (auto* column = columns_; column; column = column->next)
            for (unsigned i = 0; i < column->extent && column->count; ++i)
                if (auto cell = column->cell(i)) column->erase(cell);
        for (unsigned i = 0; i < end_; ++i) at(i).owner_ = nullptr;
        end_ = free_ = size_ = 0;
    }

    enum class Load { Verify, Prepare, Apply };
    template<Load Stage>
    Status scan(GameReader& reader, SceneOwners* owners = nullptr) {
        unsigned end{}, last{};
        if (!reader.read(end)) return fail("Invalid scene size");
        if (end & nativeHandleBit) {
            end &= ~nativeHandleBit;
            if (!reader.read(last) || !last || last >= nativeHandleBit) return fail("Invalid script handle counter");
        }
        if (end > ObjectStorage::capacity || end > reader.remaining() / 5)
            return fail("Invalid scene size");
        if constexpr (Stage == Load::Verify)
            if (owners && !owners->ids.ensure(end)) return fail("Scene owner allocation failed");
        constexpr unsigned words = ObjectStorage::dynamic ? 0 : (ObjectStorage::capacity + 31) / 32;
        GameBuffer<unsigned, words> live;
        if constexpr (Stage == Load::Prepare) {
            if (!reserve(end)) return fail("Scene allocation failed");
        }
        if constexpr (Stage == Load::Apply) {
            end_ = end;
            lastScript_ = last;
        }
        else {
            auto count = (end + 31) / 32;
            if (!live.ensure(count)) return fail("Scene validation allocation failed");
            for (unsigned i = 0; i < count; ++i) live[i] = 0;
        }
        for (unsigned i = 0; i < end; ++i) {
            unsigned id{};
            bool present{};
            if (!reader.read(id, present) || !id || (id - 1) % ObjectStorage::stride != i)
                return fail("Invalid scene object");
            if constexpr (Stage == Load::Apply) {
                auto& object = at(i);
                object.id_ = id;
                if (!present) {
                    object.owner_ = nullptr;
                    object.next_ = free_;
                    free_ = i + 1;
                }
            }
            if constexpr (Stage == Load::Verify)
                if (owners) owners->ids[i] = present ? id : 0;
            if (!present) continue;
            if constexpr (Stage != Load::Apply) live[i / 32] |= 1u << (i % 32);
            bool enabled{};
            unsigned length{};
            Transform transform{};
            if (!reader.read(enabled, transform, length) || length == ~0u ||
                (!GameLimits::dynamic && length >= GameLimits::objectNameBytes))
                return fail("Invalid scene object data");
            auto bytes = reader.readBytes(length);
            if (!bytes) return fail(bytes.error());
            for (unsigned j = 0; j < length; ++j) if (!(*bytes)[j]) return fail("Invalid object name");
            if constexpr (Stage == Load::Prepare) {
                if (!at(i).name_.ensure(length + 1)) return fail("Object name allocation failed");
            }
            if constexpr (Stage == Load::Apply) {
                auto& object = at(i);
                object.owner_ = this;
#if ALPHA_PS1
                object.firstScript_ = nullptr;
                object.plainRectangle_ = nullptr;
#endif
                object.enabled_ = enabled;
                object.transform_ = transform;
                std::memcpy(object.name_.data(), *bytes, length);
                object.name_[length] = 0;
                ++size_;
            }
        }
        unsigned columns{}, previous{};
        if (!reader.read(columns) || columns > SceneType::count) return fail("Invalid scene components");
        for (unsigned c = 0; c < columns; ++c) {
            unsigned key{}, schema{}, count{};
            if (!reader.read(key, schema, count) || (c && key <= previous) || !count || count > end)
                return fail("Invalid component header");
            previous = key;
            const auto* type = SceneType::find(key);
            if (!type || type->schema != schema) return fail("Unknown component or incompatible schema");
            SceneColumn* column{};
            if constexpr (Stage == Load::Prepare) {
                column = bind(*type, GameLimits::dynamic ? end : 0);
                if (!column) return fail("Component storage unavailable");
            }
            if constexpr (Stage == Load::Apply) column = lookup(type->token);
            unsigned next{};
            for (unsigned i = 0; i < count; ++i) {
                unsigned index{};
                if (!reader.read(index)) return fail("Invalid component index");
                const bool named = index & nativeHandleBit;
                index &= ~nativeHandleBit;
                if (index < next || index >= end) return fail("Invalid component index");
                next = index + 1;
                if constexpr (Stage == Load::Prepare && !GameLimits::dynamic) {
                    if (!column->reserve(next)) return fail("Component storage exhausted");
                }
                unsigned char phase = Fresh;
                if (named) {
                    unsigned handle{}, length{};
                    bool enabled{};
                    if (!type->event || !reader.read(handle, enabled, phase, length) ||
                        handle <= nativeHandleBit || handle - nativeHandleBit > last ||
                        phase < Fresh || phase > Paused || length == ~0u ||
                        (!GameLimits::dynamic && length >= GameLimits::scriptArgumentBytes))
                        return fail("Invalid scene script");
                    auto bytes = reader.readBytes(length);
                    if (!bytes) return fail(bytes.error());
                    for (unsigned j = 0; j < length; ++j)
                        if (!(*bytes)[j]) return fail("Invalid script argument");
                    if constexpr (Stage == Load::Prepare) {
                        if (!column->cell(index).script->argument.ensure(length + 1))
                            return fail("Script argument allocation failed");
                    }
                    if constexpr (Stage == Load::Apply) {
                        auto* script = column->cell(index).script;
                        script->handle = handle;
                        script->disabled = !enabled;
                        std::memcpy(script->argument.data(), *bytes, length);
                        script->argument[length] = 0;
                    }
                }
                if constexpr (Stage == Load::Apply) {
                    auto cell = column->cell(index);
                    if (auto status = type->restore(reader, cell.data); !status) return status;
                    *cell.phase = phase;
#if ALPHA_PS1
                    if (cell.script) linkScript(at(index), *column, *cell.script);
#endif
                    ++column->count;
                } else {
                    if (!(live[index / 32] & (1u << (index % 32)))) return fail("Component has no owner");
                    if (auto status = type->restore(reader, nullptr); !status) return status;
                }
            }
        }
        if constexpr (Stage == Load::Verify)
            if (owners) owners->end = end;
        return {};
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
    void setHost(ScriptHost host) noexcept { viewport_ = host; }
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
        std::memmove(object.name_.data(), name, length + 1);
        if (free_) free_ = object.next_;
        else ++end_;
        object.owner_ = this;
#if ALPHA_PS1
        object.firstScript_ = nullptr;
        object.plainRectangle_ = nullptr;
#endif
        object.enabled_ = true;
        object.transform_ = {};
        if (!object.id_ || object.id_ > ~0u - ObjectStorage::stride) object.id_ = index + 1;
        else object.id_ += ObjectStorage::stride;
        ++size_;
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
        if (host_.destroy)
            if (auto status = host_.destroy(host_.context, id); !status) return status;
        const unsigned index = object->index();
        for (auto* column = columns_; column; column = column->next)
            if (auto cell = column->cell(index)) column->erase(cell);
        object->owner_ = nullptr;
        object->next_ = free_;
        free_ = index + 1;
        --size_;
        return {};
    }

    template<class F> void eachObject(F&& visit) {
        for (unsigned i = 0, end = end_; i < end; ++i) if (at(i).owner_) visit(at(i));
    }
    template<class F> void eachObject(F&& visit) const {
        for (unsigned i = 0, end = end_; i < end; ++i) if (at(i).owner_) visit(at(i));
    }
    template<class... T, class F> void each(F&& visit) {
        eachObject([&](SceneObject& object) {
            if ((object.getComponent<T>() && ...)) visit(*object.getComponent<T>()...);
        });
    }
    template<class... T, class F> void each(F&& visit) const {
        eachObject([&](const SceneObject& object) {
            if ((object.getComponent<T>() && ...)) visit(*object.getComponent<T>()...);
        });
    }

    [[nodiscard]] Status tick(float dt, GameInput input, GameJobs& jobs) {
        if (running_) return fail("Scene is updating");
        if (!(dt >= 0 && dt <= 3.4e38f)) return fail("Invalid delta time");
        Guard guard(running_);
        return jobs.parallelFor(end_, [&](std::size_t index) -> Status {
            auto& object = at(static_cast<unsigned>(index));
            if (!object.owner_) return {};
            return visit(object, input, dt, false);
        });
    }
    [[nodiscard]] Status shutdown() {
        if (running_) return fail("Scene is updating");
        Guard guard(running_);
        Status result;
        eachObject([&](SceneObject& object) { if (result) result = visit(object, {}, 0, true); });
        return result;
    }
    template<class T> bool has() const noexcept {
        const auto* column = lookup(scriptToken<T>);
        return column && column->count;
    }

    bool hasMeshes() const noexcept {
        auto anyActive = [&](auto* column, auto predicate) {
            if (!column || !column->count) return false;
            unsigned remaining = column->count;
            for (unsigned i = 0; i < column->extent && remaining; ++i) {
                auto cell = column->cell(i);
                if (!cell) continue;
                --remaining;
                if (at(i).active() && predicate(cell.data)) return true;
            }
            return false;
        };
        if (anyActive(lookup(scriptToken<MeshRenderer>), [](void*) { return true; }) ||
            anyActive(lookup(scriptToken<Drawable>), [](void* data) { return isGeometry(*static_cast<Drawable*>(data)); }))
            return true;
        for (auto* column = columns_; column; column = column->next)
            if (column->type->draw && column->count) return true;
        return false;
    }
    template<class Paint = std::nullptr_t>
    [[nodiscard]] Status drawMeshes(GameMeshRenderer& renderer, Paint paint = nullptr) const {
        for (auto* column = columns_; column; column = column->next) {
            const auto draw = column->type->draw;
            if (!draw || !column->count) continue;
            for (unsigned i = 0; i < end_; ++i) {
                if (!at(i).active()) continue;
                if (auto cell = column->cell(i)) {
                    auto emit = [&] { return draw(renderer, at(i).transform(), cell.data); };
                    Status status;
                    if constexpr (std::is_same_v<Paint, std::nullptr_t>) status = emit();
                    else status = paint(at(i), emit);
                    if (!status) return status;
                }
            }
        }
        if constexpr (!std::is_same_v<Paint, std::nullptr_t>) {
            for (unsigned i = 0; i < end_; ++i) {
                if (!at(i).active() || !hasGeometry(at(i))) continue;
                if (auto status = paint(at(i), nullptr); !status) return status;
            }
        }
        return {};
    }

    [[nodiscard]] Status write(GameWriter& writer) const {
        if (running_) return fail("Scene is updating");
        if (!writer.write(lastScript_ ? end_ | nativeHandleBit : end_) ||
            (lastScript_ && !writer.write(lastScript_))) return fail("Cannot save scene");
        for (unsigned i = 0; i < end_; ++i) {
            const auto& object = at(i);
            if (!writer.write(object.id_, bool(object.owner_))) return fail("Cannot save object");
            if (!object.owner_) continue;
            const auto length = static_cast<unsigned>(std::strlen(object.rawName()));
            if (!writer.write(object.enabled_, object.transform_, length) || !writer.writeBytes(object.rawName(), length))
                return fail("Cannot save object data");
        }
        unsigned total{};
        for (auto* column = columns_; column; column = column->next) total += column->count != 0;
        if (!writer.write(total)) return fail("Cannot save components");
        for (auto* column = columns_; column; column = column->next) {
            if (!column->count) continue;
            const auto* type = column->type;
            if (!writer.write(type->key, type->schema, column->count)) return fail("Cannot save component header");
            for (unsigned i = 0; i < end_; ++i)
                if (auto cell = column->cell(i)) {
                    if (auto* script = cell.script; script && script->handle) {
                        const auto length = static_cast<unsigned>(std::strlen(script->argument.data()));
                        if (!writer.write(i | nativeHandleBit, script->handle, !script->disabled, *cell.phase, length) ||
                            !writer.writeBytes(script->argument.data(), length)) return fail("Cannot save script");
                    } else if (!writer.write(i)) return fail("Cannot save component index");
                    if (auto status = type->save(writer, cell.data); !status) return status;
                }
        }
        return {};
    }
    [[nodiscard]] Status verify(GameReader& reader, SceneOwners* owners = nullptr) const {
        if (owners) owners->end = 0;
        return const_cast<SceneObjects*>(this)->scan<Load::Verify>(reader, owners);
    }
    [[nodiscard]] Status read(GameReader& reader) {
        if (running_) return fail("Scene is updating");
        auto check = reader;
        if (auto status = scan<Load::Prepare>(check); !status) return status;
        if (auto status = shutdown(); !status) return status;
        clear();
        return scan<Load::Apply>(reader);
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

inline bool GameObject::editable() const noexcept { return owner_ && !owner_->running_; }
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
    *cell.phase = detail::SceneObjects::Fresh;
#if ALPHA_PS1
    plainRectangle_ = nullptr;
    if (cell.script) owner_->linkScript(*this, *column, *cell.script);
#endif
    ++column->count;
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
    *cell.phase = detail::SceneObjects::Fresh;
#if ALPHA_PS1
    plainRectangle_ = nullptr;
    if (cell.script) owner_->linkScript(*this, *column, *cell.script);
#endif
    ++column->count;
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
