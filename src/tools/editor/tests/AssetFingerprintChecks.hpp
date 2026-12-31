#pragma once

#include <Alpha/Contracts/IO.hpp>
#include "AssetFingerprint.hpp"
#include <chrono>

namespace Editor {
inline Alpha::Engine::Status checkAssetFingerprint(const std::filesystem::path& dir) {
    namespace fs = std::filesystem;
    using Alpha::Engine::fail;
    using Fingerprint = AssetFingerprint;
    if (Fingerprint::hash("") != "cbf29ce484222325" || Fingerprint::hash("hello") != "a430d84680aabd0b" ||
        Fingerprint::hash({"\0\xff\r\n\x80", 5}) != "f96518a112eca145")
        return fail("Asset digest depends on byte representation");
    const auto root = dir / "fingerprints";
    const auto source = root / u8"Лист.bin", copy = root / "copy.bin", moved = root / "old.bin";
    std::error_code ec;
    if (!fs::create_directories(root, ec)) return fail("Cannot create fingerprint test directory");
    if (Fingerprint::read(root) || Fingerprint::read(source)) return fail("Accepted missing asset or directory");
    auto write = [](const fs::path& path, std::string_view data) {
        Alpha::IO::OutputFile file(path, Alpha::IO::binary);
        file.write(data.data(), std::size_t(data.size()));
        file.close();
        return bool(file);
    };
    std::string bytes(2 * 65536 + 3, '\0');
    for (std::size_t i = 0; i < bytes.size(); ++i) bytes[i] = char(i & 255);
    if (!write(source, bytes)) return fail("Cannot write asset fingerprint fixture");
    auto first = Fingerprint::read(source);
    if (!first || first->size != bytes.size() || first->digest != Fingerprint::hash(bytes))
        return fail("Streaming digest disagrees with the planned file bytes");
    const auto time = fs::last_write_time(source, ec);
    if (ec) return fail(ec.message());
    auto marker = *first;
    marker.digest = "0000000000000000";
    auto cached = Fingerprint::read(source, &marker);
    if (!cached || cached->digest != marker.digest) return fail("Unchanged asset was rehashed");
    if (!fs::copy_file(source, copy, ec)) return fail(ec.message());
    fs::last_write_time(copy, time, ec);
    if (ec) return fail(ec.message());
    auto duplicate = Fingerprint::read(copy, first->identity.empty() ? &*first : &marker);
    if (!duplicate || duplicate->digest != first->digest ||
        (!first->identity.empty() && duplicate->identity == first->identity))
        return fail("Copy inherited the source file's identity or cached digest");
    fs::rename(source, moved, ec);
    if (ec) return fail(ec.message());
    auto renamed = Fingerprint::read(moved);
    if (!renamed || renamed->identity != first->identity || renamed->digest != first->digest ||
        Fingerprint::read(source, &*first))
        return fail("Rename invalidated an asset fingerprint");
    fs::last_write_time(moved, time + std::chrono::seconds(20), ec);
    if (ec) return fail(ec.message());
    auto retimed = Fingerprint::read(moved, &*renamed);
    if (!retimed || retimed->identity != renamed->identity || retimed->digest != renamed->digest ||
        retimed->stamp == renamed->stamp || renamed->current(moved) || !retimed->current(moved))
        return fail("Modification time changed file identity or failed to invalidate cached metadata");
    bytes[65536] = 'X';
    if (!write(moved, bytes)) return fail("Cannot update asset fingerprint fixture");
    fs::last_write_time(moved, time + std::chrono::seconds(10), ec);
    if (ec) return fail(ec.message());
    auto changed = Fingerprint::read(moved, &*first);
    if (!changed || changed->identity != first->identity || changed->stamp == first->stamp ||
        changed->digest == first->digest || changed->digest != Fingerprint::hash(bytes))
        return fail("In-place edit did not invalidate the cached digest");
    if (!write(copy, "")) return fail("Cannot truncate asset fingerprint fixture");
    fs::last_write_time(copy, time, ec);
    if (ec) return fail(ec.message());
    auto empty = Fingerprint::read(copy, &*duplicate);
    if (!empty || empty->size || empty->digest != Fingerprint::hash(""))
        return fail("Size change with unchanged time reused a stale digest");
#if defined(__linux__)
    fs::create_symlink(moved, source, ec);
    if (ec || Fingerprint::read(source)) return fail("Followed a symbolic link while fingerprinting");
#endif
    return {};
}
}
