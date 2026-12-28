#pragma once

#include <array>
#include <filesystem>
#include <memory>
#include <string_view>
#include <tuple>

namespace Editor {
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

    std::array<Path, sizeof...(Panels)> paths_;

public:
    explicit PreviewRegistry(const Path& root) : paths_{(root / "assets" / Panels::path).lexically_normal()...} {}
    Path first() const { return paths_.empty() ? Path{} : paths_.front(); }
    bool contains(const Path& path) const {
        for (const auto& item : paths_) if (item == path) return true;
        return false;
    }

    bool visit(const Path& path, auto&& use) {
        if constexpr (sizeof...(Panels)) {
            unsigned index{};
            auto invoke = [&]<class T>() {
                if (path != paths_[index++]) return false;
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
