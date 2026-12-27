#pragma once

#include <Alpha/Engine/Visibility2D.hpp>
#include <Alpha/Engine/GameFrame.hpp>
#if ALPHA_HAS_STATIC_REFLECTION
#include <Alpha/Engine/detail/ComponentFields.hpp>
#endif

namespace Alpha::Engine::detail {
class ShadowBlock2D {
    std::shared_ptr<light::Rays> snapshot_;
    std::uint64_t revision_{};

  public:
    static bool validate(Material& material, const auto& runtime) {
#if ALPHA_HAS_STATIC_REFLECTION
        static constexpr auto fields = componentFields<light::Rays>();
        static_assert(fields.used == 1 && fields.entries[0].kind == FieldKind::Block);
        const auto name = fields.entries[0].name;
        if (!material.setRow(name, 1, 0, 0, 0, 0)) return false;
        auto block = std::ranges::find(material.parameters, std::string_view(name), &MaterialParameter::name);
        block->rows.resize(light::rayCount * 4);
        if (!runtime.validateSpriteShader(material)) return false;
        material.parameters.erase(block);
        material.components.emplace_back(componentType<light::Rays>);
        return true;
#else
        return false;
#endif
    }

    bool update(const Visibility2D& visibility) {
        if (snapshot_ && revision_ == visibility.revision()) return true;
        if (snapshot_.use_count() != 1) snapshot_ = std::make_shared<light::Rays>();
        unsigned index{};
        bool valid = true;
        visibility.forEachRay([&](float limit, float clear, Point2D contact) {
            valid = valid && snapshot_->shadowRays.set(index++, limit, clear, contact.x, contact.y);
        });
        if (!valid || index != light::rayCount) {
            snapshot_.reset();
            return false;
        }
        revision_ = visibility.revision();
        return true;
    }

    ComponentReader bind(GameFrame& frame) const {
#if ALPHA_HAS_STATIC_REFLECTION
        frame.retain(snapshot_);
        return reflectedReader(*snapshot_);
#else
        return {};
#endif
    }
};
}
