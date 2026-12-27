#pragma once

#include <Alpha/Contracts/ComponentView.hpp>
#include <array>
#include <cmath>
#include <cstring>

namespace Alpha::Engine::detail {
template<std::size_t Rows> class PackedFloat4Block {
    std::array<float, Rows * 4> values_{};

  public:
    bool set(std::size_t row, float x, float y, float z, float w) noexcept {
        if (row >= Rows || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z) || !std::isfinite(w))
            return false;
        auto* target = values_.data() + row * 4;
        target[0] = x;
        target[1] = y;
        target[2] = z;
        target[3] = w;
        return true;
    }
    bool writeUniformBlock(FieldBlock& block) const noexcept {
        static_assert(sizeof(float) == sizeof(*block.words));
        if (!block.words || block.rows != Rows || block.columns != 4 || block.scalar != FieldKind::Float)
            return false;
        std::memcpy(block.words, values_.data(), values_.size() * sizeof(float));
        return true;
    }
};
}
