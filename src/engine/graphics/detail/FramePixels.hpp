#pragma once

#include <Alpha/Engine/GameFrame.hpp>
#include <memory>
#include <vector>

namespace Alpha::Engine::detail {
class FramePixels {
    using Bytes = std::vector<std::uint8_t>;
    std::shared_ptr<Bytes> bytes_;

  public:
    bool shared() const { return bytes_.use_count() > 1; }
    Bytes& edit(bool preserve = true) {
        if (bytes_.use_count() != 1)
            bytes_ = preserve && bytes_ ? std::make_shared<Bytes>(*bytes_) : std::make_shared<Bytes>();
        return *bytes_;
    }
    TexturePage page(unsigned width, unsigned height, unsigned revision) const {
        return {nullptr, width, height, revision, bytes_ ? bytes_->data() : nullptr};
    }
    auto bind(GameFrame& frame, unsigned width, unsigned height, unsigned revision) const {
        auto result = frame.bind(page(width, height, revision));
        if (result) frame.retain(bytes_);
        return result;
    }
};
}
