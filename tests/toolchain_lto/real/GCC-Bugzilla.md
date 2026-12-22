# LTO reads 1.0 as 0.0 across LP64 and LLP64 hosts for mipsel-none-elf

Component LTO, GCC 16.2.0, revision `78d4ac73dd391005b895a6148cd9831e28e1208b`.

Two GCC builds from the same source revision target `mipsel-none-elf`. The
hosts are `x86_64-pc-linux-gnu` and `x86_64-w64-mingw32`. Both were built
on Linux with LTO enabled, R3000, o32 and soft float. The Windows-hosted
compiler was run under Wine. The reverse failure occurs when native Linux
lto-dump reads a Windows-produced object. The reproducer requires no SDK,
target runtime or linker.

## Reproduce

Save as `range.c`.

```c
double clamp(double x)
{
  return x < 0.0 ? 0.0 : x > 1.0 ? 1.0 : x;
}
```

Run these commands on the Linux host. Copy `lp64.o` and `range.c` to the
Windows host.

```sh
mipsel-none-elf-gcc -Os -flto -c range.c -o lp64.o
mipsel-none-elf-lto-dump -dump-body=clamp lp64.o
```

Run these commands on the Windows host.

```bat
mipsel-none-elf-lto-dump.exe -dump-body=clamp lp64.o
mipsel-none-elf-gcc.exe -Os -flto -c range.c -o llp64.o
mipsel-none-elf-lto-dump.exe -dump-body=clamp llp64.o
```

Copy `llp64.o` back and run this command on the Linux host.

```sh
mipsel-none-elf-lto-dump -list llp64.o
```

## Observed result

For the same LP64 object, the Linux reader shows

```text
_4 = x_2(D) > 1.0e+0;
_3 = _4 ? 1.0e+0 : x_2(D);
```

The Windows reader exits successfully with

```text
_4 = x_2(D) > 0.0e+0;
_3 = _4 ? 0.0e+0 : x_2(D);
```

In a separate full LTO link with the same source, a Windows-built caller
testing `clamp(0.375) == 0.375` fails under qemu-mipsel when linked with
the Linux-produced object. The all-Windows control passes.

For the LLP64 object the Linux reader fails with

```text
fatal error: bytecode stream: trying to read 0 bytes after the end of the input buffer
```

A larger cross-host LTO link also hit an ICE in IPA fnsummary. This small
case exposes wrong code without relying on an ICE.

## Expected result

Preserve the floating-point value or diagnose an incompatible LTO stream
before generating code.

## Analysis and experimental patch

`gcc/real.h` gives LP64 a 192-bit significand and LLP64 a 160-bit one.
`bp_pack_real_value` and `bp_unpack_real_value` in `gcc/data-streamer.cc`
use the host's long width as the bitpack unit. A 64-bit bitpack word may
already contain the 32 flag and exponent bits. A 32-bit limb then fits in
that word, whereas a 64-bit limb starts a new one. Merely changing the
internal precision does not fix packing boundaries.

The attached `gcc-16.2-real192.patch` uses 192 bits and packs three
64-bit chunks, keeping the LP64 layout. A Windows build with this patch
reads the range correctly. Its objects are readable by the original Linux
compiler. Both hosts are little-endian. Big-endian hosts and the full GCC
regression suite remain untested.

The patch changes LLP64 internal precision and layout. The Windows
`real_value` size increases from 24 to 28 bytes, `SIGSZ` from 5 to 6 and
`REAL_WIDTH` from 3 to 4. Rebuild all affected compiler components,
including lto-dump. Old LLP64 LTO objects require regeneration. This
experimental patch does not introduce an upstream LTO version check.
