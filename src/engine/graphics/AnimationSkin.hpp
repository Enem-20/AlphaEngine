#pragma once

#include <Alpha/Contracts/ModelVertex.hpp>
#include <Alpha/Engine/AnimationMotion.hpp>
#include <cstdint>

namespace Alpha::Engine::Animation {
// Joints address a compact palette. One joint may have a different bind in another mesh.
struct Joint {
    unsigned bone{};
    Matrix inverse{};
};
struct Weights {
    std::uint8_t joints[4]{};
    float values[4]{};
};

struct Skin {
    std::span<const Joint> joints;
    std::span<const Weights> weights;
    std::span<const ModelVertex> vertices;
    std::span<const std::uint32_t> indices;

    bool valid(unsigned bones) const {
        if (vertices.empty() || vertices.size() != weights.size() || joints.empty() || joints.size() > 256 ||
            indices.empty() || indices.size() % 3) return false;
        for (auto& j : joints) if (j.bone >= bones) return false;
        for (auto index : indices) if (index >= vertices.size()) return false;
        for (const auto& w : weights) {
            float sum{};
            for (unsigned i = 0; i < 4; ++i) {
                if (w.joints[i] >= joints.size() || !(w.values[i] >= 0)) return false;
                sum += w.values[i];
            }
            if (!(std::abs(sum-1) < .0001f)) return false;
        }
        return true;
    }
    bool palette(std::span<const Pose> pose, std::span<Matrix> output) const {
        if (output.size() < joints.size()) return false;
        for (unsigned i = 0; i < joints.size(); ++i) {
            if (joints[i].bone >= pose.size()) return false;
            output[i] = pose[joints[i].bone].world.child(joints[i].inverse);
        }
        return true;
    }
    bool deform(std::span<const Matrix> matrices, std::span<ModelVertex> output) const {
        using namespace motion;
        if (weights.size() != vertices.size() || output.size() < vertices.size()) return false;
        for (unsigned i = 0; i < vertices.size(); ++i) {
            auto v = vertices[i];
            const auto& w = weights[i];
            Vec3 position{}, normal{};
            for (unsigned k = 0; k < 4; ++k) {
                float influence = w.values[k];
                if (!influence) continue;
                if (w.joints[k] >= matrices.size()) return false;
                const auto& m = matrices[w.joints[k]];
                const auto p = m.point({v.x,v.y,v.z});
                const auto n = m.direction({v.nx,v.ny,v.nz});
                position.x += influence*p.x;
                position.y += influence*p.y;
                position.z += influence*p.z;
                normal.x += influence*n.x;
                normal.y += influence*n.y;
                normal.z += influence*n.z;
            }
            normal = unit(normal);
            output[i] = {position.x,position.y,position.z,normal.x,normal.y,normal.z,v.u,v.v};
        }
        return true;
    }

    // The engine chooses between static GPU streams and a software update of the drawable.
    static constexpr bool hardware() {
#if ALPHA_PS1
        return false;
#else
        return true;
#endif
    }
    bool prepare(unsigned bones, auto& drawable, auto* attributes, bool gpu = hardware()) const {
        if (!valid(bones) || (gpu && (!hardware() || !attributes))) return false;
        drawable.clear();
        for (auto v : vertices) {
            auto index = drawable.addVertex(v.x,v.y,v.z,v.u,v.v);
            if (!index) return false;
            drawable.vertices[*index] = v;
        }
        for (unsigned i = 0; i < indices.size(); i += 3)
            if (!drawable.addTriangle(indices[i],indices[i+1],indices[i+2])) return false;
        if constexpr (hardware()) {
            if (attributes) attributes->clear();
            if (gpu) for (const auto& w : weights) {
                auto j = w.joints;
                auto v = w.values;
                if (!attributes->append("joints",j[0],j[1],j[2],j[3]) ||
                    !attributes->append("weights",v[0],v[1],v[2],v[3])) return false;
            }
        }
        return true;
    }
    bool apply(std::span<const Pose> pose, std::span<Matrix> scratch, auto& drawable,
               auto* material, bool gpu = hardware()) const {
        if (drawable.vertices.size() != vertices.size() || !palette(pose,scratch)) return false;
        if constexpr (hardware()) {
            if (gpu) {
                if (!material) return false;
                for (unsigned i = 0; i < joints.size(); ++i) {
                    auto& m = scratch[i];
                    if (!material->setRow("skinRows",3*i+1,m.x.x,m.y.x,m.z.x,m.origin.x) ||
                        !material->setRow("skinRows",3*i+2,m.x.y,m.y.y,m.z.y,m.origin.y) ||
                        !material->setRow("skinRows",3*i+3,m.x.z,m.y.z,m.z.z,m.origin.z)) return false;
                }
                return true;
            }
        }
        return !gpu && deform(scratch.first(joints.size()),{drawable.vertices.data(),drawable.vertices.size()});
    }
};
}
