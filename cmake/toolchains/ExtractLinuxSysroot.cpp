// Host bootstrap helper. Only read regular streams, never let archive entries
// create symlinks or choose paths outside the private extraction directory.
#include <archive.h>
#include <archive_entry.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <regex>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace fs = std::filesystem;
namespace {
using namespace std;
using Bytes = vector<char>;
fs::path stage;
[[noreturn]] void fail(const string& message) {
    fprintf(stderr, "Sysroot: %s\n", message.c_str());
    exit(1);
}

string checked(const string& name) {
    static const regex reserved(R"((CON|PRN|AUX|NUL|CONIN\$|CONOUT\$|COM[1-9]|LPT[1-9]) *(\..*)?)", regex::icase);
    if (name.empty() || name.front() == '/' || name.find_first_of("<>:\"\\|?*") != name.npos ||
        any_of(name.begin(), name.end(), [](unsigned char c) { return c < 32; }))
        fail("Unsafe path " + name);
    fs::path result;
    for (auto& part : fs::path(name)) {
        auto s = part.string();
        if (s.empty() || s == ".") continue;
        if (s.back() == '.' || s.back() == ' ' || regex_match(s, reserved)) fail("Unsafe component " + name);
        result /= part;
    }
    return result.generic_string();
}

bool selected(const string& name) {
    static const set<string> skip{
        "usr/include/linux/netfilter/xt_CONNMARK.h",  "usr/include/linux/netfilter/xt_DSCP.h",
        "usr/include/linux/netfilter/xt_MARK.h",      "usr/include/linux/netfilter/xt_RATEEST.h",
        "usr/include/linux/netfilter/xt_TCPMSS.h",    "usr/include/linux/netfilter_ipv4/ipt_ECN.h",
        "usr/include/linux/netfilter_ipv4/ipt_TTL.h", "usr/include/linux/netfilter_ipv6/ip6t_HL.h"};
    if (skip.contains(name)) return false;
    for (auto prefix : {"usr/include/c++/", "usr/include/x86_64-linux-gnu/c++/", "usr/include/x86_64-linux-gnu/qt5/",
                        "usr/include/x86_64-linux-gnu/qt6/"})
        if (name.starts_with(prefix)) return false;
    static const regex library(R"((usr/)?lib/x86_64-linux-gnu/(mit-krb5/)?[^/]+\.(o|a|so(\.[0-9]+)*))");
    return name.starts_with("usr/include/") || regex_match(name, library) || name == "lib64/ld-linux-x86-64.so.2" ||
           ((name.starts_with("usr/lib/pkgconfig/") || name.starts_with("usr/share/pkgconfig/")) &&
            name.ends_with(".pc"));
}

template <class T> T load(const Bytes& b, size_t i) {
    T n;
    if (i > b.size() || b.size() - i < sizeof n) fail("Truncated ELF");
    memcpy(&n, b.data() + i, sizeof n);
    return n;
}

// Chromium stubs retain dynamic symbols pointing to removed sections.
// Restore empty SHT_NOBITS descriptors to keep GNU ld from binding them as ABS.
void restore(Bytes& b) {
    if (b.size() < 6 || memcmp(b.data(), "\177ELF\2\1", 6) || load<uint16_t>(b, 16) != 3) return;
    auto table = load<uint64_t>(b, 40);
    auto count = load<uint16_t>(b, 60);
    if (load<uint16_t>(b, 58) != 64 || table > b.size() || b.size() - table != count * 64u)
        fail("Unexpected ELF layout");
    map<unsigned, uint64_t> flags;
    for (size_t i = table; i < b.size(); i += 64) {
        if (load<uint32_t>(b, i + 4) != 11) continue;
        auto off = load<uint64_t>(b, i + 24), size = load<uint64_t>(b, i + 32);
        if (load<uint64_t>(b, i + 56) != 24 || size % 24 || off > table || size > table - off)
            fail("Invalid dynamic symbols");
        for (size_t p = off; p < off + size; p += 24) {
            auto index = load<uint16_t>(b, p + 6);
            auto kind = b[p + 4] & 15;
            if (index >= count && index < 0xff00) flags[index] |= kind == 6 ? 0x403 : kind == 2 || kind == 10 ? 6 : 3;
        }
    }
    if (flags.empty()) return;
    uint16_t total = flags.rbegin()->first + 1;
    memcpy(b.data() + 60, &total, 2);
    for (unsigned i = count; i < total; ++i) {
        const uint64_t section[]{uint64_t(8) << 32, flags[i], 0, 0, 0, 0, 1, 0};
        auto start = reinterpret_cast<const char*>(section);
        b.insert(b.end(), start, start + 64);
    }
}

void unpack(archive* input, const fs::path& root) {
    map<string, string> names, links;
    set<string> files;
    archive_entry* entry;
    int rc;
    while ((rc = archive_read_next_header(input, &entry)) == ARCHIVE_OK) {
        const char* raw = archive_entry_pathname(entry);
        if (!raw) fail("Invalid archive path encoding");
        // Debian service files contain literal backslashes (escaped unit names).
        // They are outside the SDK and must never be interpreted as NT paths.
        std::string_view path(raw);
        if (path.starts_with("./")) path.remove_prefix(2);
        if (path.starts_with("lib/systemd/")) continue;
        string name = checked(raw);
        if (archive_entry_filetype(entry) == AE_IFDIR || !selected(name)) continue;
        for (fs::path path = name; !path.empty(); path = path.parent_path()) {
            string key = path.generic_string();
            for (char& c : key)
                if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
            if (names.emplace(key, path.generic_string()).first->second != path.generic_string())
                fail("Case collision: " + name);
        }
        if (files.contains(name) || links.contains(name)) fail("Duplicate: " + name);
        auto sym = archive_entry_symlink(entry);
        auto link = sym ? sym : archive_entry_hardlink(entry);
        if (link) {
            fs::path target(link);
            if (sym && link[0] != '/') target = fs::path(name).parent_path() / target;
            if (target.has_root_name()) fail("Invalid link: " + name);
            links[name] = checked(target.lexically_normal().relative_path().generic_string());
        } else {
            if (archive_entry_filetype(entry) != AE_IFREG) fail("Not a regular file: " + name);
            fs::path dest = root / name;
            fs::create_directories(dest.parent_path());
            ofstream out(dest, ios::binary);
            array<char, 65536> buffer;
            Bytes data;
            bool stub = name.find(".so") != name.npos && (name.starts_with("lib/") || name.starts_with("usr/lib/"));
            for (;;) {
                auto n = archive_read_data(input, buffer.data(), buffer.size());
                if (n < 0) fail("Bad archive entry: " + name);
                if (!n) break;
                if (stub)
                    data.insert(data.end(), buffer.data(), buffer.data() + n);
                else
                    out.write(buffer.data(), n);
            }
            if (stub) {
                restore(data);
                out.write(data.data(), data.size());
            }
            out.close();
            if (!out) fail("Cannot write " + name);
            files.insert(name);
        }
    }
    if (rc != ARCHIVE_EOF) fail("Invalid tar archive");
    for (auto [name, target] : links) {
        set<string> seen{name};
        while (links.contains(target)) {
            if (!seen.insert(target).second) fail("Cyclic link: " + name);
            target = links.at(target);
        }
        fs::create_directories((root / name).parent_path());
        if (files.contains(target))
            fs::copy_file(root / target, root / name);
        else if (name == "usr/include/libpng" && target == "usr/include/libpng16")
            fs::copy(root / target, root / name, fs::copy_options::recursive);
        else
            fail("Unknown link: " + name + " -> " + target);
    }
    for (auto name : {"usr/include/stdio.h", "usr/include/linux/types.h", "usr/include/X11/Xlib.h",
                      "usr/include/GL/gl.h", "usr/include/x86_64-linux-gnu/bits/libc-header-start.h",
                      "lib64/ld-linux-x86-64.so.2", "lib/x86_64-linux-gnu/libc.so.6"})
        if (!fs::is_regular_file(root / name)) fail(string("Missing ") + name);
    for (auto name : {"crt1.o", "Scrt1.o", "crti.o", "crtn.o", "libc.so", "libc_nonshared.a", "libm.so",
                      "libpthread.so", "libX11.so", "libGL.so"})
        if (!fs::is_regular_file(root / "usr/lib/x86_64-linux-gnu" / name)) fail(string("Missing ") + name);
}
}

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
#else
int main(int argc, char** argv) {
#endif
    if (argc != 3) fail("Expected source.tar.xz and a new destination");
    fs::path dest(argv[2]);
    if (fs::exists(dest) || fs::is_symlink(dest)) fail("Destination exists");
    if (dest.has_parent_path()) fs::create_directories(dest.parent_path());
    stage = dest;
    stage += ".extract";
    if (!fs::create_directory(stage)) fail("Staging directory exists");
    std::atexit([] {
        std::error_code ec;
        if (!stage.empty()) fs::remove_all(stage, ec);
    });
    auto* input = archive_read_new();
    archive_read_support_format_tar(input);
    archive_read_support_filter_xz(input);
#ifdef _WIN32
    auto rc = archive_read_open_filename_w(input, argv[1], 65536);
#else
    auto rc = archive_read_open_filename(input, argv[1], 65536);
#endif
    if (rc != ARCHIVE_OK) fail("Cannot open archive");
    unpack(input, stage);
    archive_read_free(input);
    fs::rename(stage, dest);
    stage.clear();
}
