#pragma once

#include "SpriteStream.hpp"

namespace Alpha::Engine::Render::GL {

struct Vertex {
    float x, y;
    std::array<float, 4> color;
    float u, v;
};

struct SpriteStaging {
    std::vector<Vertex> vertices;
    std::vector<SpriteInstance> instances;

    void expand(const auto& gl, std::span<const Quad> batch) {
        vertices.clear();
        vertices.reserve(batch.size() * 4);
        for (const auto& quad : batch) {
            if (quad.mesh) continue;
            if (quad.triangle) {
                for (unsigned i : {0u, 1u, 2u, 2u}) {
                    const auto [u, v] = quad.texCoord(i);
                    vertices.push_back({quad.xy[2*i], quad.xy[2*i+1], quad.color, u, v});
                }
                continue;
            }
            const auto [u, v, du, dv] = quad.uv;
            vertices.push_back({quad.xy[0], quad.xy[1], quad.color, u, v});
            vertices.push_back({quad.xy[2], quad.xy[3], quad.color, u + du, v});
            vertices.push_back({quad.xy[4], quad.xy[5], quad.color, u + du, v + dv});
            vertices.push_back({quad.xy[6], quad.xy[7], quad.color, u, v + dv});
        }
        gl.bufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vertices.size() * sizeof(Vertex)),
                      vertices.data(), GL_STREAM_DRAW);
    }

    std::span<const SpriteInstance> pack(std::span<const Quad> batch) {
        instances.clear();
        instances.reserve(batch.size());
        for (const auto& item : batch)
            if (!item.mesh) instances.emplace_back(item);
        return instances;
    }
};

class SpritePass {
    SpriteStaging& staging_;
    SpriteStream* stream_;
    std::span<const Quad> items_;
    std::size_t end_{}, offset_{};
    bool bound_{};

    void upload(const auto& gl, std::size_t first) {
        auto batch = items_.subspan(first, std::min(batchSize, items_.size() - first));
        if (stream_) stream_->upload(gl, staging_.pack(batch));
        else staging_.expand(gl, batch);
        end_ = first + batch.size();
        offset_ = 0;
    }

public:
    static constexpr std::size_t batchSize = spriteBatchSize;
    static_assert(batchSize * 4 <= 65536);

    SpritePass(SpriteStaging& staging, SpriteStream* stream, std::span<const Quad> items)
        : staging_(staging), stream_(stream), items_(items) {}

    void begin(const auto& gl, int width, int height, float flip) {
        if (stream_) {
            stream_->begin(gl, width, height, flip);
            bound_ = true;
        } else gl.vertexAttrib3f(2, 2.f / width, -2.f / height, flip);
    }

    void end(const auto& gl) {
        if (bound_) stream_->end(gl);
        bound_ = false;
    }

    void draw(const auto& gl, std::size_t first, std::size_t last) {
        while (first < last) {
            if (first >= end_) upload(gl, first);
            const auto count = std::min(last, end_) - first;
            if (stream_) stream_->draw(gl, items_[first].triangle, offset_, static_cast<GLsizei>(count));
            else {
                const auto offset = offset_ * 6 * sizeof(GLushort);
                gl.drawElements(GL_TRIANGLES, static_cast<GLsizei>(count * 6), GL_UNSIGNED_SHORT,
                                reinterpret_cast<const void*>(offset));
            }
            first += count;
            offset_ += count;
        }
    }
};

}
