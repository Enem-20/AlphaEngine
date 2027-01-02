#pragma once
#include <Alpha/Contracts/Material.hpp>
#include <Alpha/Contracts/RenderFrame.hpp>
#include <Alpha/Engine/SaveFile.hpp>
#include <bit>
#include <concepts>
#include <string_view>

namespace Alpha::Server {
// Compare submitted data before rasterization. Exclude padding, addresses,
// allocation identities and texture revisions, which can differ between runs.
class FrameReference {
    struct Digest {
        std::uint64_t value{14695981039346656037ull};
        void bytes(const void* data, std::size_t n) {
            auto p = static_cast<const unsigned char*>(data);
            for (std::size_t i = 0; i < n; ++i) value = (value ^ p[i]) * 1099511628211ull;
        }
        void put(std::integral auto n) {
            auto bits = std::uint64_t(n);
            for (unsigned i = 0; i < sizeof(n); ++i, bits >>= 8)
                value = (value ^ (bits & 255)) * 1099511628211ull;
        }
        void put(float n) { put(std::bit_cast<std::uint32_t>(n)); }
        void put(std::string_view s) { put(unsigned(s.size())); bytes(s.data(), s.size()); }
        void put(const Engine::Vec3& v) { put(v.x); put(v.y); put(v.z); }
        void material(const Engine::Material* m) {
            put(bool(m));
            if (!m) return;
            put(m->source); put(m->texture); put(m->shader); put(m->filter); put(m->blend);
            put(m->r); put(m->g); put(m->b); put(m->a);
            put(m->offsetU); put(m->offsetV); put(m->scaleU); put(m->scaleV);
            put(unsigned(m->parameters.size()));
            for (const auto& p : m->parameters) {
                put(p.name); put(unsigned(p.kind)); put(p.path); put(p.integer);
                for (float x : p.numbers) put(x);
                put(unsigned(p.rows.size()));
                for (float x : p.rows) put(x);
            }
        }
    };
    std::string output_, expected_;
    std::size_t offset_{};
    bool recording_{}, visible_{};

    Engine::Status line(std::string text, unsigned tick) {
        text.push_back('\n');
        if (recording_) output_ += text;
        else if (expected_.compare(offset_, text.size(), text) != 0)
            return Engine::fail(tick ? "Render inputs changed at frame " + std::to_string(tick) :
                                       "Different scene, players, frame count or reference format");
        else offset_ += text.size();
        return {};
    }
public:
    Engine::Status begin(const std::filesystem::path& path, bool record, std::string_view scene,
                         unsigned players, unsigned ticks) {
        recording_ = record;
        if (!record) {
            std::error_code ec;
            if (std::filesystem::file_size(path, ec) > (4u << 20) || ec)
                return Engine::fail("Missing or oversized render reference");
            auto data = Engine::readDocumentFile(path);
            if (!data) return Engine::fail(data.error());
            expected_ = std::move(*data);
        }
        return line("AlphaFrame1 " + std::to_string(players) + " " + std::to_string(ticks) + " " +
                    std::string(scene), 0);
    }
    Engine::Status inspect(const Engine::RenderFrame& f, unsigned tick) {
        Digest draws, pages, transforms;
        visible_ |= f.count || f.objectCount;
        draws.put(f.count);
        for (unsigned i = 0; i < f.count; ++i) {
            const auto& c = f.commands[i];
            for (auto p : c.points) { draws.put(p.x); draws.put(p.y); }
            draws.put(c.color); draws.put(c.u); draws.put(c.v); draws.put(c.w); draws.put(c.h);
            draws.put(c.surface.page); draws.put(unsigned(c.layer)); draws.material(c.surface.material);
            draws.put(c.mapping.mapped);
            if (c.mapping.mapped)
                for (auto p : c.mapping.corners) { draws.put(p.u); draws.put(p.v); }
        }
        for (unsigned i = 0; i <= f.pageCount; ++i) {
            const auto& p = i ? f.pages[i - 1] : f.atlas;
            if (!i && !p.pixels && !p.rgba) continue;
            if (!p.valid()) return Engine::fail("Invalid texture page at frame " + std::to_string(tick));
            pages.put(i); pages.put(p.width); pages.put(p.height); pages.put(bool(p.rgba));
            if (p.rgba) pages.bytes(p.rgba, std::size_t(p.width) * p.height * 4);
            else for (unsigned k = 0; k < p.width * p.height; ++k) pages.put(p.pixels[k]);
        }
        transforms.put(f.objectCount);
        for (unsigned i = 0; i < f.objectCount; ++i) {
            const auto& item = f.objects[i];
            transforms.put(item.id);
            if (const auto* t = item.transform) {
                transforms.put(t->position); transforms.put(t->rotation); transforms.put(t->scale);
            }
            transforms.material(item.get<Engine::Material>());
        }
        return line(std::to_string(draws.value) + " " + std::to_string(pages.value) + " " +
                    std::to_string(transforms.value), tick);
    }
    Engine::Status finish(const std::filesystem::path& path) const {
        if (!visible_) return Engine::fail("No render inputs to compare");
        if (recording_) return Engine::createDocumentFile(path, output_);
        if (offset_ != expected_.size()) return Engine::fail("Unexpected trailing reference data");
        return {};
    }
};
}
