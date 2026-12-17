#include <Alpha/Engine/GameSlot.hpp>
#include <psxapi.h>
#include <sys/fcntl.h>

namespace Alpha::Engine {
namespace {
struct CardPath {
    char value[26] = "bu00:BAALPHA-";
    explicit CardPath(const char* name) { std::strcat(value, name); }
};

void initializeCard() {
    static bool active = false;
    if (active) return;
    InitCARD(1);
    StartCARD();
    _bu_init();
    active = true;
}
}

Result<bool> GameSlot::fetch(const char* name, Block& block) {
    initializeCard();
    const CardPath path(name);
    const int fd = ::open(path.value, FREAD);
    if (fd < 0) return false;
    if (::read(fd, block.data, blockSize) != int(blockSize)) {
        ::close(fd);
        return fail("Memory card header read failed");
    }
    if (auto status = prepareRead(name, block); !status) {
        ::close(fd);
        return fail(status.error());
    }
    const unsigned rest = block.bytes - blockSize;
    const bool ok = !rest || ::read(fd, block.data + blockSize, rest) == int(rest);
    ::close(fd);
    if (!ok) return fail("Memory card read failed");
    return true;
}

Status GameSlot::store(const char* name, Block& block, bool existing) {
    const CardPath path(name);
    if (!existing) {
        const int created = ::open(path.value, FCREATE | FNBLOCKS(block.bytes / blockSize));
        if (created < 0) return fail("Memory card unavailable or full");
        ::close(created);
    }
    const int fd = ::open(path.value, FWRITE);
    if (fd < 0) {
        if (!existing) ::erase(path.value);
        return fail("Cannot open memory card save");
    }
    const int count = ::write(fd, block.data, block.bytes);
    ::close(fd);
    if (count != int(block.bytes)) {
        if (existing) {
            const int backup = ::open(path.value, FWRITE);
            const bool restored = backup >= 0 && ::write(backup, block.previous, block.bytes) == int(block.bytes);
            if (backup >= 0) ::close(backup);
            if (!restored) return fail("Memory card write and recovery failed");
        } else ::erase(path.value);
        return fail("Memory card write failed");
    }
    return {};
}
}
