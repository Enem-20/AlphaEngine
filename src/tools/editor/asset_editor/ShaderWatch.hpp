#pragma once
#include <Alpha/Engine/Authoring/ShaderReflection.hpp>
#include <Alpha/Engine/SaveFile.hpp>
#include "ShaderSources.hpp"
#include <future>
#include <set>

namespace Editor {
class ShaderWatch {
    using Files = ShaderSources::Files;
    using Clock = std::chrono::steady_clock;
    Clock::time_point next_{};
    ShaderSources sources_;
    std::future<Files> scan_;
    std::set<std::string> changed_, retry_;
    bool requested_{};
    void track(const std::string& path) {
        changed_.insert(path.ends_with(".mat") ? path : Alpha::Engine::Authoring::ShaderReflection::packet(path));
    }
  public:
    const auto& sources() const { return sources_.materials(); }
    void request() { requested_ = true; }
    void invalidateAssets(std::set<std::string>& assets) {
        changed_.merge(assets);
        assets.clear();
    }
    bool poll(const std::filesystem::path& root) {
        auto now = Clock::now();
        if (scan_.valid() && scan_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            sources_.update(scan_.get(), [this](const auto& path) { track(path); });
        }
        if (requested_ && scan_.valid()) return false;
        if (!scan_.valid() && (now >= next_ || requested_)) {
            next_ = now + std::chrono::milliseconds(700);
            scan_ = std::async(std::launch::async, ShaderSources::scan, root);
        }
        if (std::exchange(requested_, false)) {
            sources_.each([this](const auto& path) { track(path); });
            return true;
        }
        return !changed_.empty();
    }
    Status publish(Runtime& runtime, Status result) {
        auto keys = std::exchange(changed_, {});
        if (!result) {
            retry_.merge(keys);
            return result;
        }
        keys.merge(retry_);
        retry_.clear();
        while (!keys.empty()) {
            if (auto status = runtime.invalidateResource(*keys.begin()); !status) {
                retry_ = std::move(keys);
                return status;
            }
            keys.erase(keys.begin());
        }
        return {};
    }
};
}
