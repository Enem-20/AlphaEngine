#pragma once

#include <Alpha/Engine/FixedArchive.hpp>
#include <Alpha/Engine/FixedScene.hpp>
#include <Alpha/Engine/FixedScript.hpp>

namespace Alpha::Engine {
namespace detail {

struct FixedPersistence {
    template<class T> static decltype(auto) checkpoint(T& value) {
        using U = std::remove_cv_t<T>;
        if constexpr (!FixedScript<U>) return (value);
        else return scripts::checkpoint<FixedScriptContext>(value);
    }

    template<class T> using State = std::remove_reference_t<decltype(checkpoint(std::declval<T&>()))>;

    template<class T> static consteval unsigned component() {
        constexpr auto name = fixed_detail::name<T>();
        if constexpr (std::is_void_v<State<T>>) return name;
        else return fixed_detail::mix(name, fixedSchema<State<T>>());
    }

    template<class Policy, class... T, class... Extra>
    static consteval unsigned schema(BasicScene<Policy, T...>*, fixed_detail::Members<Extra...>, unsigned stride = Policy::stride) {
        auto result = fixed_detail::mix(fixed_detail::hash("Alpha.FixedScene.v1"), stride);
        ((result = fixed_detail::mix(result, component<T>())), ...);
        return fixed_detail::mix(result, fixed_detail::Members<Extra...>::digest());
    }

    template<class T, class Object>
    static bool writeComponent(FixedWriter& out, const Object& object) {
        const auto* value = object.template getComponent<T>();
        if (!out.write(value != nullptr)) return false;
        if (!value) return true;
        if constexpr (!requires { T{}; }) return false;
        else if constexpr (std::is_void_v<State<T>>) return true;
        else return out.write(checkpoint(*value)).has_value();
    }

    template<class Policy, class... T>
    static bool write(FixedWriter& out, const BasicScene<Policy, T...>& scene) {
        if (!out.write(scene.end_, scene.size_)) return false;
        for (unsigned link = scene.free_; link; link = scene.at(link - 1).index_)
            if (!out.write(scene.at(link - 1).id_)) return false;
        for (unsigned i = 0; i < scene.end_; ++i) {
            const auto& object = scene.at(i);
            if (!object.scene_) continue;
            if (!out.write(object.id_, object.enabled_) || !(writeComponent<T>(out, object) && ...)) return false;
        }
        return true;
    }

    template<bool Apply, class T, class Scene>
    static bool readComponent(FixedReader& in, Scene& scene, unsigned index) {
        bool present{};
        if (!in.read(present)) return false;
        if (!present) return !std::is_same_v<T, Transform>;
        if constexpr (!requires { T{}; }) return false;
        else if constexpr (Apply) {
            auto& column = Scene::template column<T>(scene.page(index).columns);
            const auto local = index % Scene::pageSize;
            auto* value = ::new (&column.cells[local].value) T{};
            column.active[local] = true;
            if constexpr (!std::is_void_v<State<T>>) return in.read(checkpoint(*value)).has_value();
            return true;
        } else if constexpr (!std::is_void_v<State<T>>) return in.verifyType<State<T>>().has_value();
        else return true;
    }

    template<bool Apply, class Policy, class... T>
    static bool read(FixedReader& in, BasicScene<Policy, T...>& scene, unsigned stride) {
        unsigned end{}, size{};
        if (!in.read(end, size) || end > Policy::capacity || end > stride || size > end || end > in.remaining() / 4)
            return false;
        constexpr unsigned words = Apply ? 1 : Policy::dynamic ? 0 : (Policy::capacity - 1) / 32 + 1;
        GameBuffer<unsigned, words> seen;
        if constexpr (Apply) {
            if (!scene.reserve(end)) return false;
            scene.reset(end, size);
        } else {
            const auto count = (end + 31) / 32;
            if (!seen.ensure(count)) return false;
            for (unsigned i = 0; i < count; ++i) seen[i] = 0;
        }
        unsigned* link = &scene.free_;
        for (unsigned slot = 0; slot < end; ++slot) {
            unsigned id{};
            if (!in.read(id) || !id) return false;
            const auto index = (id - 1) % stride;
            const auto generation = (id - 1) / stride;
            if (generation > (~0u - index - 1) / Policy::stride) return false;
            if constexpr (!Apply) {
                const auto bit = 1u << (index % 32);
                if (index >= end || (seen[index / 32] & bit)) return false;
                seen[index / 32] |= bit;
            }
            const bool free = slot < end - size;
            if constexpr (Apply) {
                auto& object = scene.at(index);
                object.id_ = generation * Policy::stride + index + 1;
                if (free) {
                    *link = index + 1;
                    link = &object.index_;
                } else {
                    object.index_ = index;
                    object.scene_ = &scene;
                }
            }
            if (!free) {
                bool enabled{};
                if (!in.read(enabled)) return false;
                if constexpr (Apply) scene.at(index).enabled_ = enabled;
            }
            if (!free && !(readComponent<Apply, T>(in, scene, index) && ...)) return false;
        }
        return true;
    }

    template<class Policy, class... T>
    static bool overlaps(const void* buffer, unsigned size, const BasicScene<Policy, T...>& scene) {
        if (intersects(buffer, size, scene)) return true;
        if constexpr (Policy::dynamic) {
            for (unsigned i = 0; i < scene.pages_.count; ++i)
                if (intersects(buffer, size, scene.pages_[i])) return true;
        }
        return false;
    }

    template<unsigned Legacy, class Policy, class... T>
    static bool compatible(const BasicScene<Policy, T...>& scene) {
        if (scene.end_ > Legacy) return false;
        for (unsigned i = 0; i < scene.end_; ++i)
            if (scene.at(i).id_ > Legacy) return false;
        return true;
    }

    template<class T> static bool intersects(const void* buffer, unsigned size, T& target) {
        auto start = reinterpret_cast<std::size_t>(buffer);
        auto dest = reinterpret_cast<std::size_t>(&target);
        return start <= dest ? dest - start < size : start - dest < sizeof(T);
    }
};

}

template<unsigned Legacy = 0, class Policy, class... T, class... Extra>
[[nodiscard]] Result<unsigned> saveFixedScene(const BasicScene<Policy, T...>& scene, void* buffer,
                                              unsigned capacity, const Extra&... extras) {
    using Persistence = detail::FixedPersistence;
    using Scene = BasicScene<Policy, T...>;
    constexpr unsigned schema = Persistence::schema(static_cast<Scene*>(nullptr), fixed_detail::Members<Extra...>{});
    if (Persistence::overlaps(buffer, capacity, scene) || (Persistence::intersects(buffer, capacity, extras) || ...))
        return fail("Scene overlaps output buffer");
    unsigned version = schema;
    if constexpr (Legacy) {
        if (Persistence::compatible<Legacy>(scene))
            version = Persistence::schema(static_cast<Scene*>(nullptr), fixed_detail::Members<Extra...>{}, Legacy);
    }
    FixedWriter out{buffer, capacity, version};
    if (!Persistence::write(out, scene) || !out.write(extras...)) return fail("Cannot encode scene");
    return out.finish();
}

template<unsigned Legacy = 0, class Policy, class... T, class... Extra>
[[nodiscard]] Status loadFixedScene(BasicScene<Policy, T...>& scene, const void* buffer,
                                    unsigned size, Extra&... extras) {
    using Persistence = detail::FixedPersistence;
    using Scene = BasicScene<Policy, T...>;
    constexpr unsigned schema = Persistence::schema(static_cast<Scene*>(nullptr), fixed_detail::Members<Extra...>{});
    if (Persistence::overlaps(buffer, size, scene) || (Persistence::intersects(buffer, size, extras) || ...) ||
        (Persistence::overlaps(&extras, sizeof(extras), scene) || ...))
        return fail("Overlapping scene storage");
    FixedReader in{buffer, size, schema};
    auto stride = Policy::stride;
    if constexpr (Legacy != 0) {
        if (!in.valid()) {
            constexpr unsigned old = Persistence::schema(static_cast<Scene*>(nullptr), fixed_detail::Members<Extra...>{}, Legacy);
            in = FixedReader(buffer, size, old);
            stride = Legacy;
        }
    }
    auto check = in;
    if (!Persistence::read<false>(check, scene, stride) || !check.verify(extras...) || !check.finish())
        return fail("Invalid scene archive");
    if (!Persistence::read<true>(in, scene, stride) || !in.read(extras...)) return fail("Cannot restore scene");
    return in.finish();
}

}
