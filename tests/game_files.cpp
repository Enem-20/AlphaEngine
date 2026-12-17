#include <Alpha/Engine/GameFiles.hpp>
#if !ALPHA_PS1
#include <filesystem>
#endif

using namespace Alpha::Engine;

int gameFilesProbe(const char* archive) {
    GameFiles files;
    constexpr auto resource = "materials/glider.amaterial";
    if (files.assets.exists(resource) || !files.open(archive)) return 1;
    auto found = files.assets.exists(resource);
    auto missing = files.assets.exists("materials/missing.amaterial");
    if (!found || !*found || !missing || *missing || files.assets.size("missing")) return 2;
    auto length = files.assets.size(resource);
    if (!length || *length < 4) return 3;
    char scratch[128], magic[4];
    unsigned matches{};
    auto count = files.assets.each("materials/", scratch, [&](const char* path, unsigned bytes) -> Status {
        auto size = files.assets.size(path);
        if (!size || *size != bytes || std::strncmp(path, "materials/", 10)) return fail("Unexpected asset");
        if (!std::strcmp(path, resource)) ++matches;
        return {};
    });
    if (!count || !*count || matches != 1) return 4;
    auto noop = [](const char*, unsigned) {};
    auto none = files.assets.each("not-in-pack/", scratch, noop);
    if (!none || *none || files.assets.each("materials/", magic, noop)) return 5;
    auto all = files.assets.each("", scratch, noop);
    if (!all || *all != files.assets.count()) return 6;
    if (files.assets.each(resource, scratch, [](const char*, unsigned) -> Status { return fail("Stopped"); })) return 7;
    auto input = files.assets.stream(resource);
    if (!input || !input->read(magic, 2) || !input->read(magic + 2, 2) || std::memcmp(magic, "AMT2", 4)) return 8;
    if (input->position() != 4 || !input->seek(*length)) return 9;
    auto eof = input->read(magic, 4);
    if (!eof || *eof) return 10;
    if (files.assets.each("", scratch, [&](const char*, unsigned) { files.close(); }) || input->seek(0)) return 11;
    if (!files.open(archive) || input->read(magic, 1)) return 12;
    auto read = files.assets.read(resource, magic, 4);
    if (!read || *read != 4 || std::memcmp(magic, "AMT2", 4)) return 13;
    constexpr auto slot = "FILES_TEST";
    if (files.saves.write(resource, magic, 4) || files.saves.exists("../bad") ||
        !files.saves.write(slot, magic, 4) || files.saves.write(slot, magic, GameSlot::capacity + 1)) return 14;
    auto saved = files.saves.exists(slot);
    auto size = files.saves.size(slot);
    if (!saved || !*saved || !size || *size != 4 || files.saves.read(slot, magic, 3)) return 15;
    char restored[4];
    auto result = files.saves.read(slot, restored, 4);
    return result && *result == 4 && !std::memcmp(restored, magic, 4) ? 0 : 16;
}

#if !ALPHA_PS1
int main(int argc, char** argv) {
    if (argc != 2) return 17;
    namespace fs = std::filesystem;
    std::error_code ec;
    const auto archive = fs::absolute(argv[1], ec);
    if (ec || !fs::create_directory("game-files-test", ec)) return 18;
    fs::current_path("game-files-test", ec);
    if (ec) return 19;
    const int result = gameFilesProbe(archive.string().c_str());
    fs::remove("BAALPHA-FILES_TEST.aslot", ec);
    fs::current_path("..", ec);
    if (ec || !fs::remove("game-files-test", ec)) return 20;
    return result;
}
#endif
