#!/usr/bin/env bash

set -Eeuo pipefail

ROOT="$(git rev-parse --show-toplevel)"

CACHE="${XDG_CACHE_HOME:-$HOME/.cache}/alphaengine/toolchains/v2"

WORK="$ROOT/build/validation/desktop-lto-probe"

mkdir -p "$WORK"

resolve_compiler()
{
    local triple="$1"
    local candidate
    local actual
    local version

    while IFS= read -r -d "" candidate; do

        [[ -x "$candidate" ]] || continue

        actual="$("$candidate" -dumpmachine 2>/dev/null)" || continue

        [[ "$actual" == "$triple" ]] || continue

        version="$("$candidate" -dumpfullversion 2>/dev/null)" || continue

        [[ "$version" == "16.2.0" ]] || continue

        printf "%s\n" "$candidate"
        return 0

    done < <(
        find "$CACHE" \
            \( -type f -o -type l \) \
            -path "*/install/bin/*" \
            \( -name "$triple-g++" -o -name g++ \) \
            -print0
    )

    return 1
}

LINUX_CXX="$(resolve_compiler x86_64-pc-linux-gnu || true)"

if [[ -z "$LINUX_CXX" ]]; then
    LINUX_CXX="$(resolve_compiler x86_64-linux-gnu || true)"
fi

WINDOWS_CXX="$(resolve_compiler x86_64-w64-mingw32 || true)"

test -n "$LINUX_CXX"
test -n "$WINDOWS_CXX"

printf "Linux GCC: %s\n" "$LINUX_CXX"
printf "Windows GCC: %s\n" "$WINDOWS_CXX"

printf "%s\n" "$LINUX_CXX" > "$WORK/linux-cxx.path"
printf "%s\n" "$WINDOWS_CXX" > "$WORK/windows-cxx.path"

for platform in linux windows; do

    echo
    echo "===== $platform ====="

    if [[ "$platform" == linux ]]; then

        CXX="$LINUX_CXX"
        EXE=""
        SHARED="libprobe.so"

    else

        CXX="$WINDOWS_CXX"
        EXE=".exe"
        SHARED="probe.dll"

    fi

    TRIPLE="$("$CXX" -dumpmachine)"
    PREFIX="$(dirname "$(dirname "$CXX")")"

    resolve_tool()
    {
        local name="$1"
        local path

        for path in \
            "$PREFIX/bin/$TRIPLE-$name" \
            "$PREFIX/bin/$name"
        do
            if [[ -x "$path" ]]; then
                printf "%s\n" "$path"
                return 0
            fi
        done

        if [[ "$platform" == linux ]]; then
            command -v "$name"
        else
            return 1
        fi
    }

    AR="$(resolve_tool gcc-ar)"
    RANLIB="$(resolve_tool gcc-ranlib)"
    OBJDUMP="$(resolve_tool objdump)"
    SIZE="$(resolve_tool size)"

    mkdir -p "$WORK/$platform"
    cd "$WORK/$platform"

    cat > library.cpp <<\CPP
#if defined(_WIN32)
#define EXPORT __declspec(dllexport)
#else
#define EXPORT __attribute__((visibility("default")))
#endif

extern "C" EXPORT int alpha_calculate(int value)
{
    return value * 7 + 3;
}
CPP

    cat > main.cpp <<\CPP
#include <cstdio>

extern "C" int alpha_calculate(int);

int main()
{
    const int result = alpha_calculate(5);

    std::printf("AlphaEngine LTO: %d\n", result);

    return result == 38 ? 0 : 1;
}
CPP

    cat > dynamic.cpp <<\CPP
#include <cstdio>

#if defined(_WIN32)
#include <windows.h>
#else
#include <dlfcn.h>
#endif

using Function = int (*)(int);

int main()
{
#if defined(_WIN32)

    auto handle = LoadLibraryA("probe.dll");

    if (!handle)
        return 1;

    auto calculate = reinterpret_cast<Function>(
        GetProcAddress(handle, "alpha_calculate")
    );

#else

    auto handle = dlopen("./libprobe.so", RTLD_NOW);

    if (!handle)
        return 1;

    auto calculate = reinterpret_cast<Function>(
        dlsym(handle, "alpha_calculate")
    );

#endif

    if (!calculate)
        return 2;

    const int result = calculate(5);

    std::printf("Dynamic module: %d\n", result);

#if defined(_WIN32)
    FreeLibrary(handle);
#else
    dlclose(handle);
#endif

    return result == 38 ? 0 : 3;
}
CPP

    COMMON=(-std=c++26 -O2)

    if [[ "$platform" == linux ]]; then
        COMMON+=(-fPIC)
    fi

    run_program()
    {
        local program="$1"

        if [[ "$platform" == linux ]]; then

            LD_LIBRARY_PATH="$PREFIX/lib64:$PREFIX/lib" \
                "./$program"

        else

            WINEPREFIX="$HOME/.wine-alphaengine" \
            WINEDEBUG=-all \
                wine "./$program"

        fi
    }

    echo "===== SLIM LTO ====="

    "$CXX" "${COMMON[@]}" \
        -flto -fno-fat-lto-objects \
        -c library.cpp -o slim.o

    rm -f libslim.a

    "$AR" rcs libslim.a slim.o
    "$RANLIB" libslim.a

    "$CXX" "${COMMON[@]}" \
        -flto -fuse-linker-plugin \
        -static-libgcc -static-libstdc++ \
        main.cpp libslim.a \
        -o "slim$EXE"

    run_program "slim$EXE"

    echo "SLIM LTO: PASS"

    echo "===== FAT LTO ====="

    "$CXX" "${COMMON[@]}" \
        -flto -ffat-lto-objects \
        -c library.cpp -o fat.o

    rm -f libfat.a

    "$AR" rcs libfat.a fat.o
    "$RANLIB" libfat.a

    "$OBJDUMP" -h fat.o > fat.sections

    grep -F ".gnu.lto_" fat.sections

    "$CXX" "${COMMON[@]}" \
        -flto -fuse-linker-plugin \
        -static-libgcc -static-libstdc++ \
        main.cpp libfat.a \
        -o "fat-lto$EXE"

    run_program "fat-lto$EXE"

    echo "FAT LTO: PASS"

    echo "===== FAT WITHOUT LTO ====="

    "$CXX" "${COMMON[@]}" \
        -fno-lto -fno-use-linker-plugin \
        -static-libgcc -static-libstdc++ \
        main.cpp libfat.a \
        -o "fat-normal$EXE"

    run_program "fat-normal$EXE"

    echo "FAT WITHOUT LTO: PASS"

    echo "===== SHARED LIBRARY LTO ====="

    "$CXX" "${COMMON[@]}" \
        -flto -fuse-linker-plugin \
        -fvisibility=hidden \
        -static-libgcc -static-libstdc++ \
        -shared library.cpp \
        -o "$SHARED"

    DYNAMIC_LIBS=()

    if [[ "$platform" == linux ]]; then
        DYNAMIC_LIBS+=(-ldl)
    fi

    "$CXX" "${COMMON[@]}" \
        -static-libgcc -static-libstdc++ \
        dynamic.cpp "${DYNAMIC_LIBS[@]}" \
        -o "dynamic$EXE"

    run_program "dynamic$EXE"

    echo "DYNAMIC MODULE LTO: PASS"

    echo "===== SIZES ====="

    "$SIZE" \
        "slim$EXE" \
        "fat-lto$EXE" \
        "fat-normal$EXE" \
        "$SHARED"

    echo "===== $platform: PASS ====="

done

echo
echo "===== DESKTOP LTO PROBE: PASS ====="
