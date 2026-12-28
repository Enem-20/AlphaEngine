set -euo pipefail
script="$(dirname "$0")/../../cmake/scripts/WindowsUCRT.sh"
work=$(mktemp -d "${TMPDIR:-/tmp}/alpha-ucrt.XXXXXXXX")
trap 'rm -rf -- "$work"' EXIT
export ALPHA_GCC_BUILD_DIR="$work/build dir" ALPHA_GCC_INSTALL_DIR="$work/install dir"
target="$ALPHA_GCC_INSTALL_DIR/x86_64-w64-mingw32"
stamp="$ALPHA_GCC_BUILD_DIR/.alpha-ucrt"
source="$work/msys64/ucrt64"
mkdir -p "$source"/{bin,include/sub,lib}
for tool in as ld ar nm ranlib strip objcopy objdump readelf dlltool windres size strings c++filt addr2line; do
    printf '%s\n' "$tool" > "$source/bin/$tool.exe"
done
for path in include/windows.h 'include/sub/header name.h' lib/crt2.o lib/libpthread.a include/unrelated.h; do
    printf '%s\n' "$path" > "$source/$path"
done

export version=1
cygpath() { printf '%s\n' "$2"; }
pacman() {
    case $1 in
        -Q) [[ $# == 6 && $6 == *-binutils ]] || return 1
            printf '%s %s\n' "$6" "$version" ;;
        -Qlq) [[ $# == 5 ]] || return 1
            printf '/ucrt64/%s\n' include/ include/windows.h 'include/sub/header name.h' lib/crt2.o lib/libpthread.a bin/gcc.exe ;;
        *) return 1 ;;
    esac
}
cp() {
    printf 'copy\n' >> "$ALPHA_GCC_BUILD_DIR/copies"
    if [[ ${interrupt:-} && ${!#} == */x86_64-w64-mingw32/bin/ ]]; then return 1; fi
    command cp "$@"
}
export -f cygpath pacman cp

expect() {
    local result
    result=$(bash "$script" "$source")
    [[ $result == "$1"* ]] || { echo "Expected $1, got $result" >&2; exit 1; }
}
expect Copying
[[ -s $stamp && -s "$target/include/sub/header name.h" && ! -e "$target/include/unrelated.h" ]]
[[ -s "$ALPHA_GCC_INSTALL_DIR/bin/as.exe" && -s "$target/bin/c++filt.exe" ]]
expect Reusing
[[ $(wc -l < "$ALPHA_GCC_BUILD_DIR/copies") == 2 ]]
rm "$target/include/sub/header name.h"
expect Copying
truncate -s 0 "$target/lib/libpthread.a"
expect Copying
rm "$target/bin/ld.exe"
expect Copying
printf 'damaged\n' > "$ALPHA_GCC_INSTALL_DIR/bin/nm.exe"
touch -d '+1 minute' "$ALPHA_GCC_INSTALL_DIR/bin/nm.exe"
expect Copying
cmp "$source/bin/nm.exe" "$ALPHA_GCC_INSTALL_DIR/bin/nm.exe"
touch -d '+1 minute' "$target/include/windows.h"
expect Copying
expect Reusing
version=2
if interrupt=1 bash "$script" "$source" >/dev/null; then exit 1; fi
[[ ! -e $stamp ]]
expect Copying
expect Reusing
mv "$source" "$work/another root"
source="$work/another root"
expect Copying
expect Reusing
echo "UCRT export and recovery passed"
