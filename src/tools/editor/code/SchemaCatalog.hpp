#pragma once
#include "CodeKind.hpp"

#include <Alpha/Contracts/Result.hpp>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Alpha::Json { struct Value; }

namespace Editor {
struct ComponentSource;

class SchemaCatalog {
    struct Data;
    std::unique_ptr<Data> data_;
    using Path = std::filesystem::path;
    using View = std::string_view;

  public:
    struct Issue {
        std::size_t offset{};
        std::string message;
    };

    explicit SchemaCatalog(Path root = {});
    ~SchemaCatalog();
    static SchemaCatalog& shared();
    void bind(std::span<const ComponentSource> sources);
    unsigned revision() const;
    bool complete(const Path& path, View beforePrefix, View prefix, std::vector<std::string>& choices,
                  View suffix = {}, CodeKind* kind = nullptr) const;
    View hint(const Path& path, View beforePrefix, View key, View suffix = {}) const;
    std::optional<Issue> validate(const Path& path, View text, const Alpha::Json::Value& parsed) const;
    Alpha::Engine::Status exportTo(const Path& directory) const;
};
}
