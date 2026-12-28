#pragma once

#include "../Shader.hpp"
#include <algorithm>
#include <map>
#include <utility>

namespace Alpha::Engine::Render::GL {

template<class Program>
class ProgramCache {
    struct Entry {
        Program program{};
        std::string path, error;
        std::vector<ShaderField> fields;
        std::vector<ShaderAttribute> attributes;
        std::size_t wordCount{}, samplerCount{};
        bool customVertex{}, used{};
        Entry* fallback{};

        bool compatible(const ShaderProgram& next) const {
            if (!program.id || path != next.path || wordCount != next.wordCount ||
                samplerCount != next.samplerCount || attributes != next.attributes ||
                customVertex != !next.vertex.spirv.empty()) return false;
            return std::ranges::equal(fields, next.fields, [](const auto& a, const auto& b) {
                return a.name == b.name && a.index == b.index && a.kind == b.kind &&
                       a.rows == b.rows && a.count == b.count && a.stride == b.stride;
            });
        }

        void store(const ShaderProgram& shader, Program value) {
            program = std::move(value);
            path = shader.path;
            fields = shader.fields;
            attributes = shader.attributes;
            customVertex = !shader.vertex.spirv.empty();
            wordCount = shader.wordCount;
            samplerCount = shader.samplerCount;
        }
    };

    std::map<std::uint64_t, Entry> versions_;

public:
    ProgramCache() = default;
    ProgramCache(const ProgramCache&) = delete;
    ProgramCache& operator=(const ProgramCache&) = delete;

    Result<Program*> resolve(const ShaderProgram& shader, auto&& build, auto&& log) {
        auto [it, added] = versions_.try_emplace(shader.version);
        auto& entry = it->second;
        entry.used = true;
        if (added) {
            if (auto program = build(shader)) entry.store(shader, std::move(*program));
            else {
                entry.error = shader.path + ": " + program.error();
                for (auto j = versions_.rbegin(); j != versions_.rend(); ++j) {
                    if (!j->second.compatible(shader)) continue;
                    entry.fallback = &j->second;
                    log(entry.error.c_str());
                    break;
                }
            }
        }
        auto* linked = entry.program.id ? &entry : entry.fallback;
        if (!linked) return fail(entry.error);
        linked->used = true;
        if (linked->wordCount != shader.wordCount || linked->samplerCount != shader.samplerCount)
            return fail("OpenGL shader layout changed without a version update");
        return &linked->program;
    }

    void collect(auto&& release) {
        for (auto it = versions_.begin(); it != versions_.end();) {
            if (std::exchange(it->second.used, false)) ++it;
            else {
                if (it->second.program.id) release(it->second.program.id);
                it = versions_.erase(it);
            }
        }
    }

    void clear(auto&& release) {
        for (auto& [_, entry] : versions_) if (entry.program.id) release(entry.program.id);
        versions_.clear();
    }
};

}
