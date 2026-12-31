#include "Storage.hpp"
#include <Alpha/Engine/GameSlot.hpp>
#include <cerrno>
#include <cstdio>
#include <string>
#include <unistd.h>

namespace Alpha::Engine {
namespace {
std::string directory;
}
void Android::saveDirectory(const char* path) { directory = path ? path : ""; }
const char* Android::saveDirectory() noexcept { return directory.empty() ? "." : directory.c_str(); }

Result<bool> GameSlot::fetch(const char* name, Block& block) {
    if (directory.empty()) return false;
    const auto path = directory + "/" + name + ".aslot";
    auto* f = std::fopen(path.c_str(), "rb");
    if (!f) {
        if (errno == ENOENT) return false;
        return fail("Cannot open saved data");
    }
    struct File {
        std::FILE* stream;
        ~File() { std::fclose(stream); }
    } close{f};
    if (std::fseek(f, 0, SEEK_END)) return fail("Cannot read save length");
    const auto bytes = std::ftell(f);
    if (bytes < blockSize || bytes > blockSize * maxBlocks || bytes % blockSize)
        return fail("Invalid save length");
    std::rewind(f);
    if (std::fread(block.data, 1, blockSize, f) != blockSize) return fail("Cannot read save header");
    if (auto status = prepareRead(name, block, unsigned(bytes)); !status) return fail(status.error());
    const unsigned rest = block.bytes - blockSize;
    if (std::fread(block.data + blockSize, 1, rest, f) != rest || std::fgetc(f) != EOF || std::ferror(f))
        return fail("Invalid save data");
    return true;
}

Status GameSlot::store(const char* name, Block& block, bool existing) {
    if (directory.empty()) return fail("No private storage");
    const auto path = directory + "/" + name + ".aslot";
    const auto temp = path + ".tmp";
    auto* f = std::fopen(temp.c_str(), "wb");
    if (!f) return fail("Cannot create save");
    bool ok = std::fwrite(block.data, 1, block.bytes, f) == block.bytes;
    if (std::fclose(f)) ok = false;
    if (ok) ok = !(existing ? std::rename(temp.c_str(), path.c_str()) : link(temp.c_str(), path.c_str()));
    if (!existing || !ok) std::remove(temp.c_str());
    return ok ? Status{} : fail("Cannot commit save");
}
}
