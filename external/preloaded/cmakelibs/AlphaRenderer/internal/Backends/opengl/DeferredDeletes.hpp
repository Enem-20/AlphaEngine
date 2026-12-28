#pragma once

#include <vector>

namespace Alpha::Engine::Render::GL {

class DeferredDeletes {
    std::vector<unsigned> buffers_, textures_, programs_, storage_;

public:
    bool empty() const {
        return buffers_.empty() && textures_.empty() && programs_.empty() && storage_.empty();
    }

    void deleteBuffers(int count, const unsigned* ids) { buffers_.insert(buffers_.end(), ids, ids + count); }
    void deleteTextures(int count, const unsigned* ids) { textures_.insert(textures_.end(), ids, ids + count); }
    void renderbuffer(unsigned id) { storage_.push_back(id); }
    void program(unsigned id) { programs_.push_back(id); }

    void flush(auto& gl) {
        if (!buffers_.empty()) gl.deleteBuffers(static_cast<int>(buffers_.size()), buffers_.data());
        if (!textures_.empty()) gl.deleteTextures(static_cast<int>(textures_.size()), textures_.data());
        for (auto id : programs_) gl.programs.destroy(id);
        buffers_.clear();
        textures_.clear();
        programs_.clear();
        if (!storage_.empty() && gl.framebuffers.init(gl.profile) && gl.framebuffers.deleteStorage) {
            gl.framebuffers.deleteStorage(static_cast<int>(storage_.size()), storage_.data());
            storage_.clear();
        }
    }
};

}
