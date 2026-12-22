#include "../Check.hpp"
#include <archive.h>
#include <archive_entry.h>
#include <array>
#include <cstring>
#include <string_view>

int main(int argc, char** argv) {
    CHECK(argc == 2);
    auto* tar = archive_write_new();
    CHECK(archive_write_set_format_pax_restricted(tar) == ARCHIVE_OK);
    CHECK(archive_write_open_filename(tar, "source.tar") == ARCHIVE_OK);
    auto add = [&](const char* name, const char* link = nullptr, std::string_view bytes = "data") {
        auto* entry = archive_entry_new();
        archive_entry_set_pathname(entry, name);
        archive_entry_set_filetype(entry, link ? AE_IFLNK : AE_IFREG);
        archive_entry_set_perm(entry, 0644);
        if (link)
            archive_entry_set_symlink(entry, link);
        else
            archive_entry_set_size(entry, bytes.size());
        CHECK(archive_write_header(tar, entry) == ARCHIVE_OK);
        if (!link) CHECK(archive_write_data(tar, bytes.data(), bytes.size()) == (long)bytes.size());
        archive_entry_free(entry);
    };
    for (auto path : {"usr/include/stdio.h", "usr/include/linux/types.h", "usr/include/X11/Xlib.h",
                      "usr/include/GL/gl.h", "usr/include/x86_64-linux-gnu/bits/libc-header-start.h",
                      "lib64/ld-linux-x86-64.so.2", "lib/x86_64-linux-gnu/libc.so.6"})
        add(path);
    for (auto name : {"crt1.o", "Scrt1.o", "crti.o", "crtn.o", "libc.so", "libc_nonshared.a", "libm.so",
                      "libpthread.so", "libX11.so", "libGL.so"})
        add((std::string("usr/lib/x86_64-linux-gnu/") + name).c_str());
    std::string_view mode(argv[1]);
    if (mode == "valid") {
        add("usr/include/one.h", "two.h");
        add("usr/include/two.h", "/usr/include/stdio.h");
        add("usr/include/linux/netfilter/xt_CONNMARK.h");
        add("usr/include/linux/netfilter/xt_connmark.h");
        // ELF64 DYN with a function whose section 12 was removed by stripping.
        std::array<char, 216> elf{};
        std::memcpy(elf.data(), "\177ELF\2\1", 6);
        elf[16] = 3;
        elf[40] = 88;
        elf[58] = 64;
        elf[60] = 2;
        elf[64] = 1;
        elf[68] = 0x12;
        elf[70] = 12;
        elf[72] = 0x34;
        elf[73] = 0x12;
        elf[80] = 16;
        elf[156] = 11;
        elf[160] = 2;
        elf[176] = 64;
        elf[184] = 24;
        elf[200] = 8;
        elf[208] = 24;
        add("usr/lib/x86_64-linux-gnu/stub.so", nullptr, {elf.data(), elf.size()});
    } else if (mode == "traversal")
        add("../outside");
    else if (mode == "device")
        add("usr/include/NUL.h");
    else if (mode == "collision")
        add("usr/include/STDIO.H");
    else if (mode == "duplicate")
        add("usr/include/stdio.h");
    else if (mode == "escape")
        add("usr/include/link.h", "../../../outside");
    else if (mode == "cycle")
        add("usr/include/link.h", "link.h");
    else
        return 2;
    CHECK(archive_write_free(tar) == ARCHIVE_OK);
}
