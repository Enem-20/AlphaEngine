#pragma once

#include <Alpha/Engine/detail/SceneColumns.hpp>

namespace Alpha::Engine::detail {

struct SceneGeometry {
    static bool present(const auto& scene, bool nativeGeometry = false) noexcept {
        auto anyActive = [&](auto* column, auto predicate) {
            if (!column || !column->count) return false;
            unsigned remaining = column->count;
            for (unsigned i = 0; i < column->extent && remaining; ++i) {
                auto cell = column->cell(i);
                if (!cell) continue;
                --remaining;
                if (scene.at(i).active() && predicate(cell.data)) return true;
            }
            return false;
        };
        if (!nativeGeometry &&
            (anyActive(scene.lookup(scriptToken<MeshRenderer>), [](void*) { return true; }) ||
             anyActive(scene.lookup(scriptToken<Drawable>), [](void* data) { return isGeometry(*static_cast<Drawable*>(data)); })))
            return true;
        for (auto* column = scene.columns_; column; column = column->next)
            if (column->type->draw && column->count) return true;
        return false;
    }
    template<class Paint>
    [[nodiscard]] static Status draw(const auto& scene, GameMeshRenderer& renderer, Paint& paint) {
        for (auto* column = scene.columns_; column; column = column->next) {
            const auto draw = column->type->draw;
            if (!draw || !column->count) continue;
            for (unsigned i = 0; i < scene.extent(); ++i) {
                if (!scene.at(i).active()) continue;
                if (auto cell = column->cell(i)) {
                    auto emit = [&](const Transform* pose = nullptr) {
                        return draw(renderer, pose ? *pose : scene.at(i).transform(), cell.data);
                    };
                    Status status;
                    if constexpr (std::is_same_v<Paint, std::nullptr_t>) status = emit();
                    else status = paint(scene.at(i), emit);
                    if (!status) return status;
                }
            }
        }
        if constexpr (requires { paint(scene.at(0), nullptr); }) {
            for (unsigned i = 0; i < scene.extent(); ++i) {
                if (!scene.at(i).active() || !hasGeometry(scene.at(i))) continue;
                if (auto status = paint(scene.at(i), nullptr); !status) return status;
            }
        }
        return {};
    }
};

}
