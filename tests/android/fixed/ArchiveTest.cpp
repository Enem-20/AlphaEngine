#include "FixedAssets.hpp"
#include <Alpha/Engine/GameAssets.hpp>
#include <Alpha/Engine/detail/ArchiveStartup.hpp>
#include <Alpha/Engine/detail/DiscTransfer.hpp>
#include <vector>
#include <cstdio>
#include <cassert>
#include <cstring>
using namespace Alpha::Engine;

int main(int argc, char** argv) {
    assert(argc == 2);
    auto* file = std::fopen(argv[1], "rb");
    assert(file);
    std::fseek(file, 0, SEEK_END);
    std::vector<unsigned char> data(std::ftell(file));
    std::rewind(file);
    assert(std::fread(data.data(), 1, data.size(), file) == data.size());
    std::fclose(file);
    auto& arena = detail::resourceArena();
    auto before = arena.used();
    GameAssets a, b;
    assert(!a.open() && !a.openBuffered());
    Android::setArchive(data.data(), unsigned(data.size()) - 1);
    assert(!a.open() && !b.openBuffered());
    data[1] ^= 0xff;
    Android::setArchive(data.data(), unsigned(data.size()));
    assert(!a.open() && !b.openBuffered());
    data[1] ^= 0xff;
    Android::setArchive(data.data(), unsigned(data.size()));
    assert(!a.open("bad.pak"));
    assert(a.open() && b.openBuffered());
    assert(a.count() == b.count() && a.count());
    unsigned long long total = 0;
    for (unsigned i=0; i<a.count(); ++i) {
        char path[512];
        unsigned bytes{};
        assert(a.entry(i, path, sizeof(path), bytes));
        std::vector<unsigned char> contents(bytes);
        auto n = a.read(path, contents.data(), bytes);
        assert(n && *n == bytes);
        auto stream = b.stream(path);
        assert(stream && stream->size() == bytes);
        unsigned char page[3073];
        while (stream->position() < bytes) {
            unsigned offset = stream->position();
            auto chunk = stream->read(page, sizeof(page));
            assert(chunk && *chunk && !std::memcmp(page, contents.data()+offset, *chunk));
        }
        total += bytes;
    }
    assert(b.discardReadBuffer() && !b.discardReadBuffer());
    a.close();
    b.close();
    assert(arena.used() == before);
    detail::DiscTransfer transfer;
    unsigned char buffer[2048];
    assert(!transfer.start(0, 0, buffer));
    assert(!transfer.start(0, ~0u, buffer));
    assert(!transfer.start(~0u, 1, buffer));
    assert(!transfer.start(unsigned(data.size()/2048), 1, buffer));
    assert(transfer.start(0, 1, buffer));
    assert(!transfer.available());
    assert(!transfer.start(0, 1, buffer));
    assert(*transfer.poll());
    assert(transfer.available());
    assert(!std::memcmp(data.data(), buffer, sizeof(buffer)));
    assert(transfer.start(1, 1, buffer));
    transfer.wait();
    assert(transfer.available());
    Android::setArchive(nullptr, 0);
    assert(!a.open());
    std::printf("Verified %llu bytes in game archive, buffered and direct\n", total);
}
