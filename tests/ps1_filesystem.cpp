#include <Alpha/Engine/GameAssets.hpp>
#include <filesystem>
#include <format>
#include <ranges>

namespace fs = std::filesystem;
static_assert(std::ranges::input_range<fs::directory_iterator>);
static_assert(std::ranges::input_range<fs::recursive_directory_iterator>);

int filesystemProbe() {
    std::error_code ec;
    const auto root = fs::current_path(ec);
    const auto models = fs::path("materials");
    const auto asset = models / "glider.amaterial";
    if (ec || root != "/" || !fs::is_directory(root) || !fs::exists(".", ec) || ec) return 1;
    if (!fs::is_directory(models, ec) || ec || fs::is_empty(models)) return 2;
    if (fs::file_size(models, ec) != std::uintmax_t(-1) || ec != std::errc::is_a_directory) return 3;
    if (fs::exists("missing", ec) || ec || fs::is_regular_file("missing", ec) ||
        ec != std::errc::no_such_file_or_directory) return 4;
    if (fs::canonical("./materials/../materials/glider.amaterial", ec) != root / asset || ec) return 5;
    if (fs::directory_iterator(asset, ec) != fs::directory_iterator{} || ec != std::errc::not_a_directory) return 6;
    if (!fs::is_regular_file(asset, ec) || ec || fs::file_size(asset, ec) != 594 || ec) return 7;
    if (std::format("{:g}", asset) != "materials/glider.amaterial") return 8;
    if (fs::path(u"уровень/ёж").filename().u32string() != U"ёж") return 9;
    Alpha::Engine::GameAssets archive;
    if (!archive.open()) return 10;
    unsigned visited{};
    for (const auto& entry : fs::directory_iterator(models, ec)) {
        if (entry.path() != asset) continue;
        auto file = archive.stream(root / entry.path());
        char magic[4];
        if (!file || file->size() != entry.file_size(ec) || ec || !file->read(magic, sizeof(magic)) ||
            std::memcmp(magic, "AMT2", 4)) return 11;
        ++visited;
    }
    if (visited != 1 || ec) return 12;
    unsigned files{};
    for (fs::recursive_directory_iterator it(root, ec), end; it != end; it.increment(ec)) {
        if (it->is_regular_file()) {
            if (++files > archive.count() || !fs::exists(it->path(), ec) || ec) return 13;
            if (it->path() == root / asset && it.depth() != 1) return 14;
        }
    }
    if (ec || files != archive.count()) return 15;
    for (fs::recursive_directory_iterator it(root, ec), end; it != end; it.increment(ec)) {
        if (it.depth() != 0) return 16;
        if (it->is_directory()) it.disable_recursion_pending();
    }
    return ec ? 17 : 0;
}
