#pragma once

#include <array>
#include <filesystem>
#include <memory>
#include <string_view>
#include <tuple>

namespace Editor {
// A path from CMake and one from the file browser can name the same file
// with different spelling. Check aliases once when switching documents.
class PreviewPath {
    using Path = std::filesystem::path;
    Path source_;
    mutable Path last_;
    mutable bool matched_{};

public:
    explicit PreviewPath(const Path& source) : source_(source.lexically_normal()) {}
    const Path& source() const { return source_; }
    bool matches(const Path& file) const {
        if (source_.empty() || file.empty()) return false;
        if (file == source_) return true;
        if (file != last_) {
            last_ = file;
            std::error_code ec;
            matched_ = file.lexically_normal() == source_ || std::filesystem::equivalent(file, source_, ec);
        }
        return matched_;
    }
};

template<class... Panels>
class PreviewRegistry {
    using Path = std::filesystem::path;
    std::tuple<std::unique_ptr<Panels>...> instances_;

    static consteval bool unique() {
        constexpr std::array<std::string_view, sizeof...(Panels)> keys{Panels::path...};
        for (unsigned i = 0; i < keys.size(); ++i) {
            if (keys[i].empty()) return false;
            for (unsigned j = 0; j < i; ++j)
                if (keys[i] == keys[j]) return false;
        }
        return true;
    }
    static_assert(unique(), "Each panel preview needs a unique asset path");

    std::array<PreviewPath, sizeof...(Panels)> paths_;

public:
    explicit PreviewRegistry(const Path& root) : paths_{PreviewPath(root / "assets" / Panels::path)...} {}
    Path first() const { return paths_.empty() ? Path{} : paths_.front().source(); }
    bool contains(const Path& path) const {
        for (const auto& item : paths_) if (item.matches(path)) return true;
        return false;
    }

    bool visit(const Path& path, auto&& use) {
        if constexpr (sizeof...(Panels)) {
            unsigned index{};
            auto invoke = [&]<class T>() {
                if (!paths_[index++].matches(path)) return false;
                auto& panel = std::get<std::unique_ptr<T>>(instances_);
                if (!panel) panel = std::make_unique<T>();
                use(*panel);
                return true;
            };
            return (invoke.template operator()<Panels>() || ...);
        } else return false;
    }
};
}
