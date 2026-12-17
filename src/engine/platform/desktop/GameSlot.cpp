#include <Alpha/Engine/GameSlot.hpp>
#include <cstdio>
#include <filesystem>
#include <string>

namespace Alpha::Engine {
namespace {
std::string pathFor(const char* name) { return std::string("BAALPHA-") + name + ".aslot"; }
}

Result<bool> GameSlot::fetch(const char* name, Block& block) {
    const auto path = pathFor(name);
    std::error_code error;
    const auto kind = std::filesystem::symlink_status(path, error);
    if (kind.type() == std::filesystem::file_type::not_found) return false;
    if (error || !std::filesystem::is_regular_file(kind)) return fail("Invalid save file");
    const auto length = std::filesystem::file_size(path, error);
    if (error || length < blockSize || length > maxBlocks * blockSize || length % blockSize)
        return fail("Invalid save file size");
    auto* file = std::fopen(path.c_str(), "rb");
    if (!file) return fail("Cannot open save file");
    if (std::fread(block.data, 1, blockSize, file) != blockSize) {
        std::fclose(file);
        return fail("Cannot read save header");
    }
    if (auto status = prepareRead(name, block, static_cast<unsigned>(length)); !status) {
        std::fclose(file);
        return fail(status.error());
    }
    const unsigned rest = block.bytes - blockSize;
    const bool ok = (!rest || std::fread(block.data + blockSize, 1, rest, file) == rest) &&
        std::fgetc(file) == EOF && !std::ferror(file);
    std::fclose(file);
    if (!ok) return fail("Invalid save file size");
    return true;
}

Status GameSlot::store(const char* name, Block& block, bool existing) {
    const auto path = pathFor(name);
    const auto temp = path + ".tmp";
    auto* file = std::fopen(temp.c_str(), "wbx");
    if (!file) return fail("Cannot create temporary save file");
    const bool ok = std::fwrite(block.data, 1, block.bytes, file) == block.bytes;
    if (std::fclose(file) || !ok) {
        std::remove(temp.c_str());
        return fail("Save write failed");
    }
    std::error_code error;
    if (existing) std::filesystem::rename(temp, path, error);
    else std::filesystem::create_hard_link(temp, path, error);
    if (!existing || error) std::remove(temp.c_str());
    if (error) return fail("Cannot commit save file");
    return {};
}
}
