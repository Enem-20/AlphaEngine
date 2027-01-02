#pragma once

#include "GraphicsPlan.hpp"
#include <Alpha/Engine/Camera3D.hpp>

namespace Alpha::Engine::Render {

class SceneViews {
public:
    struct Camera {
        std::uint64_t id;
        Camera3D settings;
        Transform transform;
        CameraView view;

        bool preferred(const Camera& other) const noexcept {
            if (settings.priority != other.settings.priority) return settings.priority > other.settings.priority;
            return id < other.id;
        }
    };

private:
    struct alignas(64) Bin {
        std::vector<Camera> cameras;
    };
    std::vector<Bin> bins_;
    std::vector<unsigned> masks_;
    bool filtered_{};

    const Camera* best(std::optional<unsigned> channel) const noexcept {
        const Camera* result{};
        for (const auto& bin : bins_)
            for (const auto& camera : bin.cameras)
                if ((!channel || camera.view.channel == *channel) && (!result || camera.preferred(*result)))
                    result = &camera;
        return result;
    }

public:
    explicit SceneViews(std::size_t workers) : bins_(workers) {}
    void submit(std::size_t worker, Camera camera) {
        // A split view can explicitly select a lower-priority camera on
        // the same channel. Resolve channel winners after all jobs join.
        bins_[worker].cameras.push_back(camera);
    }
    const Camera* find(std::uint64_t id) const noexcept {
        for (const auto& bin : bins_)
            for (const auto& camera : bin.cameras)
                if (camera.id == id) return &camera;
        return nullptr;
    }
    const Camera* primary() const noexcept {
        if (auto* main = best(0u)) return main;
        return best(std::nullopt);
    }
    void resolve(std::span<const ScenePass> passes, const Camera* main, auto project) {
        filtered_ = false;
        masks_.clear();
        for (std::size_t i = 0; i < passes.size(); ++i) {
            const auto& pass = passes[i];
            const auto* selected = pass.channel ? best(pass.channel) : main;
            const unsigned mask = pass.mask & (pass.camera ? ~0u : selected ? selected->view.mask : pass.channel ? 0u : ~0u);
            if (mask != ~0u) {
                if (!filtered_) masks_.resize(passes.size(), ~0u);
                filtered_ = true;
                masks_[i] = mask;
            }
            if (pass.camera) project(i, *pass.camera);
            else if (selected && selected != main)
                project(i, GraphCamera{selected->transform.position, selected->transform.rotation, selected->settings.verticalFov});
        }
        for (auto& bin : bins_) bin.cameras.clear();
    }
    unsigned mask(unsigned slot) const {
        return filtered_ && slot<masks_.size() ? masks_[slot] : ~0u;
    }
    void filter(Snapshot& scene) const {
        if (!filtered_) return;
        for (auto& shard : scene.shards) {
            std::erase_if(shard.quads, [&](const Quad& item) {
                return item.pass < masks_.size() && !(masks_[item.pass] & item.visibility);
            });
        }
    }
};

}
