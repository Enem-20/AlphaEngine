#pragma once
#include "../project/RecentProjects.hpp"

namespace Editor {
inline Alpha::Engine::Status checkRecentProjects() {
    namespace fs = std::filesystem;
    using Alpha::Engine::fail;
    std::error_code ec;
    const auto temporary = fs::temp_directory_path(ec);
    if (ec) return fail("Cannot locate a temporary directory for recent projects");
    const auto id = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto root = temporary / ("alpha-recent-" + std::to_string(id));
    if (!fs::create_directory(root, ec)) return fail("Cannot create a temporary recent projects folder");
    struct Cleanup {
        fs::path directory;
        ~Cleanup() {
            std::error_code ignored;
            fs::remove_all(directory, ignored);
        }
    } cleanup{root};

    const auto file = root / "config" / "recent-projects.json";
    const auto a = root / u8"Проект с пробелами", b = root / "Another";
    RecentProjects one(file), two(file);
    if (!one.load() || !two.load() || !one.paths().empty() || fs::exists(file, ec))
        return fail("Loading missing project history wrote a file");
    if (!one.remember(a) || !two.remember(b) || !one.remember(a / "tmp" / "..") || one.paths() != std::vector{a, b})
        return fail("Recent projects lost an update or duplicated an existing project");
    if (!two.forget(b) || !one.load() || one.paths() != std::vector{a} || fs::exists(a, ec))
        return fail("Recent project removal or UTF-8 round trip failed");
    for (int i = 1; i <= 13; ++i)
        if (auto s = one.remember(root / std::to_string(i)); !s) return s;
    if (!two.load() || two.paths().size() != 12 || two.paths().front() != root / "13" ||
        two.paths().back() != root / "2")
        return fail("Recent projects did not evict the oldest entries");
    if (!Alpha::Engine::writeDocumentFile(file, "[false,\"relative\",null]") || !one.load() || !one.paths().empty() ||
        !Alpha::Engine::writeDocumentFile(file, "[") || !one.remember(b) || !two.load() ||
        two.paths() != std::vector{b})
        return fail("Cannot recover from invalid recent project entries");
    if (one.remember({}) || RecentProjects(file / "blocked").remember(a) || one.paths() != std::vector{b})
        return fail("Invalid recent project write accepted");
    return {};
}
} // namespace Editor
