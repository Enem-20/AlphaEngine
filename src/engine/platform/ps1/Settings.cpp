#include <Alpha/Engine/Settings.hpp>
#include <Alpha/Engine/GameArchive.hpp>
#include <Alpha/Engine/GameSlot.hpp>

namespace Alpha::Engine::detail {
namespace {
constexpr unsigned refreshRate = 60;
constexpr unsigned schema = fixed_detail::hash("Alpha.Settings.v1");

Status decode(const void* buffer, unsigned size, std::uint32_t& fps) {
    GameReader reader(buffer, size, schema);
    if (!reader.read(fps) || !reader.finish()) return fail("Invalid PlayStation settings");
    return {};
}
}

ConsoleSettings::ConsoleSettings() noexcept
    : service{this,
        [](void* ctx) noexcept { return static_cast<ConsoleSettings*>(ctx)->fps_; },
        [](void*) noexcept { return false; },
        [](void* ctx, SettingsOp op, std::uint32_t fps) noexcept -> const char* {
            auto status = static_cast<ConsoleSettings*>(ctx)->request(op, fps);
            if (status) return nullptr;
#if __has_include(<string>)
            auto& error = static_cast<ConsoleSettings*>(ctx)->lastError_;
            error = std::move(status).error();
            return error.c_str();
#else
            return status.error();
#endif
        }} {}

Status ConsoleSettings::configure(const char* title, std::uint32_t fps) noexcept {
    if (auto status = setLimit(fps); !status) return status;
    auto key = fixed_detail::hash(title ? title : "");
    for (unsigned i = 0; i < 8; ++i) {
        slot_[10 - i] = "0123456789ABCDEF"[key & 15];
        key >>= 4;
    }
    return {};
}

Status ConsoleSettings::setLimit(std::uint32_t fps) noexcept {
    if (fps && refreshRate % fps) return fail("PlayStation FPS limit must be zero or a divisor of 60");
    fps_ = fps;
    interval_ = fps ? refreshRate / fps : 0;
    return {};
}

Status ConsoleSettings::request(SettingsOp op, std::uint32_t fps) noexcept {
    if (closed_) return fail("Runtime is shut down");
    if (op == SettingsOp::Limit) return setLimit(fps);
    if (op == SettingsOp::Save) {
        return GameSlot::encode(slot_, [&](void* buffer, unsigned size) -> Result<unsigned> {
            GameWriter writer(buffer, size, schema);
            if (auto status = writer.write(fps_); !status) return fail(status.error());
            return writer.finish();
        }, [](const void* buffer, unsigned size) -> Status {
            std::uint32_t previous{};
            return decode(buffer, size, previous);
        });
    }
    return GameSlot::decode(slot_, [&](const void* buffer, unsigned size) -> Status {
        if (auto status = decode(buffer, size, fps); !status) return status;
        return setLimit(fps);
    });
}
}
