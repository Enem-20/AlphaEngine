#pragma once

#include <Alpha/Engine/SaveFile.hpp>
#include <Alpha/Json/Json.hpp>
#include <cmath>

namespace Editor {
class DialogueGraphLayout {
  public:
    struct Position {
        float x{}, y{};
    };

  private:
    std::filesystem::path path_;
    Alpha::Json::Object positions_;
    static bool coordinate(const Alpha::Json::Value& v, float& out) {
        if (auto* d = v.getIf<double>())
            out = float(*d);
        else if (auto* i = v.getIf<std::int64_t>())
            out = float(*i);
        else
            return false;
        return std::isfinite(out) && std::abs(out) < 1000000.f;
    }

  public:
    bool open(const std::filesystem::path& directory, const std::filesystem::path& source) {
        path_ = directory / source.filename();
        positions_.clear();
        std::error_code ec;
        if (!std::filesystem::exists(path_, ec)) return !ec;
        auto bytes = Alpha::Engine::readDocumentFile(path_);
        if (!bytes) return false;
        auto value = Alpha::Json::Codec{}.parse(*bytes);
        if (!value || !value->getIf<Alpha::Json::Object>()) return false;
        positions_ = std::move(*value->getIf<Alpha::Json::Object>());
        return true;
    }
    bool apply(std::string_view id, Position& position) const {
        auto it = positions_.find(id);
        if (it == positions_.end()) return false;
        auto* coords = it->second.getIf<Alpha::Json::Array>();
        Position stored;
        if (!coords || coords->size() != 2 || !coordinate((*coords)[0], stored.x) ||
            !coordinate((*coords)[1], stored.y))
            return false;
        position = stored;
        return true;
    }
    void set(const std::string& id, Position point) { positions_[id] = Alpha::Json::Array{point.x, point.y}; }
    void reset(const std::string& id) { positions_.erase(id); }
    bool save() const {
        auto encoded = Alpha::Json::Codec{}.serialize(positions_);
        return encoded && Alpha::Engine::writeDocumentFile(path_, *encoded);
    }
};
}
