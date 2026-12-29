#pragma once

#include <Alpha/Engine/detail/SceneColumns.hpp>

namespace Alpha::Engine::detail {

struct SceneOwners {
    mutable GameBuffer<unsigned, ObjectStorage::dynamic ? 0 : ObjectStorage::capacity> ids;
    unsigned end{};
    bool contains(unsigned id) const noexcept {
        if (!id) return false;
        const unsigned index = (id - 1) % ObjectStorage::stride;
        return index < end && ids[index] == id;
    }
};

class SceneReservePlan {
#if ALPHA_PS1
    friend class SceneCodec;
    friend class SceneObjects;

    static constexpr unsigned capacity = 32;
    static constexpr unsigned pageBits = 32;
    struct Column {
        const SceneType* type;
        unsigned pages, end;
    };

    Column columns_[capacity];
    unsigned size_{}, end_{};
    bool complete_{};
#endif
};

class SceneCodec {
    enum class Load { Verify, Prepare, Apply, Construct };
    template<Load Stage, class Storage>
    static Status scan(Storage& scene, GameReader& reader, SceneOwners* owners = nullptr,
                       [[maybe_unused]] SceneReservePlan* plan = nullptr) {
        constexpr bool reserve = Stage == Load::Prepare || Stage == Load::Construct;
        constexpr bool apply = Stage == Load::Apply || Stage == Load::Construct;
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
        if constexpr (reserve) {
            if (!scene.reserve(end)) return fail("Scene allocation failed");
        }
        if constexpr (apply) {
            scene.end_ = end;
            scene.lastScript_ = last;
        } else {
            auto count = (end + 31) / 32;
            if (!live.ensure(count)) return fail("Scene validation allocation failed");
            for (unsigned i = 0; i < count; ++i) live[i] = 0;
        }
        for (unsigned i = 0; i < end; ++i) {
            unsigned id{};
            bool present{};
            if (!reader.read(id, present) || !id || (id - 1) % ObjectStorage::stride != i)
                return fail("Invalid scene object");
            if constexpr (apply) {
                auto& object = scene.at(i);
                object.id_ = id;
                if (!present) {
                    object.owner_ = nullptr;
                    object.next_ = scene.free_;
                    scene.free_ = i + 1;
                }
            }
            if constexpr (Stage == Load::Verify)
                if (owners) owners->ids[i] = present ? id : 0;
            if (!present) continue;
            if constexpr (!apply) live[i / 32] |= 1u << (i % 32);
            bool enabled{};
            unsigned length{};
            Transform transform{};
            if (!reader.read(enabled, transform, length) || length == ~0u ||
                (!GameLimits::dynamic && length >= GameLimits::objectNameBytes))
                return fail("Invalid scene object data");
            auto bytes = reader.readBytes(length);
            if (!bytes) return fail(bytes.error());
            for (unsigned j = 0; j < length; ++j) if (!(*bytes)[j]) return fail("Invalid object name");
            if constexpr (reserve) {
                if (!scene.at(i).name_.ensure(length + 1)) return fail("Object name allocation failed");
            }
            if constexpr (apply) {
                auto& object = scene.at(i);
                object.owner_ = &scene;
#if ALPHA_PS1
                object.firstScript_ = nullptr;
#endif
                object.enabled_ = enabled;
                object.transform_ = transform;
                std::memcpy(object.name_.data(), *bytes, length);
                object.name_[length] = 0;
                ++scene.size_;
            }
        }
        unsigned columns{}, previous{};
        if (!reader.read(columns) || columns > SceneType::count) return fail("Invalid scene components");
#if ALPHA_PS1
        if constexpr (Stage == Load::Verify) {
            if (plan && columns <= plan->capacity) {
                plan->size_ = columns;
                plan->end_ = end;
            } else plan = nullptr;
        }
#endif
        for (unsigned c = 0; c < columns; ++c) {
            unsigned key{}, schema{}, count{};
            if (!reader.read(key, schema, count) || (c && key <= previous) || !count || count > end)
                return fail("Invalid component header");
            previous = key;
            const auto* type = SceneType::find(key);
            decltype(type->restore) restore;
            if (type && type->schema == schema) restore = type->restore;
            else {
                auto* migration = SceneMigration::find(key, schema, type);
                if (!migration) return fail("Unknown component or incompatible schema");
                type = migration->target;
                restore = migration->restore;
            }
            SceneColumn* column{};
            if constexpr (reserve) {
                column = scene.bind(*type, 0);
                if (!column) return fail("Component storage unavailable");
            } else if constexpr (apply) column = scene.lookup(type->token);
            if constexpr (apply)
                if (column->count) return fail("Duplicate component column");
            unsigned next{};
#if ALPHA_PS1
            unsigned pages{};
#endif
            for (unsigned i = 0; i < count; ++i) {
                unsigned index{};
                if (!reader.read(index)) return fail("Invalid component index");
                const bool named = index & nativeHandleBit;
                index &= ~nativeHandleBit;
                if (index < next || index >= end) return fail("Invalid component index");
                if constexpr (Stage == Load::Construct)
                    if (!scene.at(index).owner_) return fail("Component has no owner");
                next = index + 1;
#if ALPHA_PS1
                if constexpr (Stage == Load::Verify) {
                    if (plan) {
                        const auto page = index >> type->pageShift;
                        if (page < plan->pageBits) pages |= 1u << page;
                        else plan = nullptr;
                    }
                }
#endif
                if constexpr (reserve) {
                    if (!column->reserve(next)) return fail("Component storage exhausted");
                }
                unsigned char phase = Storage::Fresh;
                if (named) {
                    unsigned handle{}, length{};
                    bool enabled{};
                    if (!type->event || !reader.read(handle, enabled, phase, length) ||
                        handle <= nativeHandleBit || handle - nativeHandleBit > last ||
                        phase < Storage::Fresh || phase > Storage::Paused || length == ~0u ||
                        (!GameLimits::dynamic && length >= GameLimits::scriptArgumentBytes))
                        return fail("Invalid scene script");
                    auto bytes = reader.readBytes(length);
                    if (!bytes) return fail(bytes.error());
                    for (unsigned j = 0; j < length; ++j)
                        if (!(*bytes)[j]) return fail("Invalid script argument");
                    if constexpr (reserve) {
                        if (!column->cell(index).script->argument.ensure(length + 1))
                            return fail("Script argument allocation failed");
                    }
                    if constexpr (apply) {
                        auto* script = column->cell(index).script;
                        script->handle = handle;
                        script->disabled = !enabled;
                        std::memcpy(script->argument.data(), *bytes, length);
                        script->argument[length] = 0;
                    }
                }
                if constexpr (apply) {
                    auto cell = column->cell(index);
                    if (auto status = restore(reader, cell.data); !status) return status;
                    *cell.phase = phase;
#if ALPHA_PS1
                    if (cell.script) scene.linkScript(scene.at(index), *column, *cell.script);
#endif
                    ++column->count;
                } else {
                    if (!(live[index / 32] & (1u << (index % 32)))) return fail("Component has no owner");
                    if (auto status = restore(reader, nullptr); !status) return status;
                }
            }
#if ALPHA_PS1
            if constexpr (Stage == Load::Verify)
                if (plan) plan->columns_[c] = {type, pages, next};
#endif
        }
        if constexpr (Stage == Load::Verify) {
            if (owners) owners->end = end;
#if ALPHA_PS1
            if (plan) plan->complete_ = true;
#endif
        }
        return {};
    }

    struct ComponentWriter {
        GameWriter& writer;
        const SceneType& type;

        static Status write(void* context, unsigned index, SceneCell cell) {
            auto& output = *static_cast<ComponentWriter*>(context);
            auto& writer = output.writer;
            if (auto* script = cell.script; script && script->handle) {
                const auto length = static_cast<unsigned>(std::strlen(script->argument.data()));
                if (!writer.write(index | nativeHandleBit, script->handle, !script->disabled, *cell.phase, length) ||
                    !writer.writeBytes(script->argument.data(), length)) return fail("Cannot save script");
            } else if (!writer.write(index)) return fail("Cannot save component index");
            return output.type.save(writer, cell.data);
        }
    };

public:
    [[nodiscard]] static Status write(const auto& scene, GameWriter& writer) {
        if (scene.running_) return fail("Scene is updating");
        if (!writer.write(scene.lastScript_ ? scene.end_ | nativeHandleBit : scene.end_) ||
            (scene.lastScript_ && !writer.write(scene.lastScript_))) return fail("Cannot save scene");
        for (unsigned i = 0; i < scene.end_; ++i) {
            const auto& object = scene.at(i);
            if (!writer.write(object.id_, bool(object.owner_))) return fail("Cannot save object");
            if (!object.owner_) continue;
            const auto length = static_cast<unsigned>(std::strlen(object.rawName()));
            if (!writer.write(object.enabled_, object.transform_, length) || !writer.writeBytes(object.rawName(), length))
                return fail("Cannot save object data");
        }
        unsigned total{};
        for (auto* column = scene.columns_; column; column = column->next) total += column->count != 0;
        if (!writer.write(total)) return fail("Cannot save components");
        for (auto* column = scene.columns_; column; column = column->next) {
            if (!column->count) continue;
            const auto* type = column->type;
            if (!writer.write(type->key, type->schema, column->count)) return fail("Cannot save component header");
            ComponentWriter output{writer, *type};
            if (auto status = column->visitCells(scene.end_, &output, ComponentWriter::write); !status) return status;
        }
        return {};
    }
    [[nodiscard]] static Status verify(const auto& scene, GameReader& reader, SceneOwners* owners,
                                       SceneReservePlan* plan = nullptr) {
        if (owners) owners->end = 0;
#if ALPHA_PS1
        if (plan) plan->complete_ = false;
#endif
        return scan<Load::Verify>(scene, reader, owners, plan);
    }
    [[nodiscard]] static Status construct(auto& scene, GameReader& reader) {
        if (scene.running_ || scene.end_ || scene.columns_) return fail("Expected a new scene");
        return scan<Load::Construct>(scene, reader);
    }
    template<class Close>
    [[nodiscard]] static Status replace(auto& scene, GameReader& reader, Close&& close,
                                        [[maybe_unused]] const SceneReservePlan* plan = nullptr) {
        if (scene.running_) return fail("Scene is updating");
#if ALPHA_PS1
        scene.reclaimComponents();
        if (plan && plan->complete_) {
            if (auto status = scene.reserve(*plan); !status) return status;
        } else
#endif
        {
            auto check = reader;
            if (auto status = scan<Load::Prepare>(scene, check); !status) return status;
        }
        close();
        scene.reportCleanup(scene.shutdown());
        scene.clear();
        return scan<Load::Apply>(scene, reader);
    }
};

}
