set -euo pipefail
ucrt=${1:-/ucrt64}
export PATH="$ucrt/bin:/usr/bin:$PATH"
build=$(cygpath -u "$ALPHA_GCC_BUILD_DIR")
install=$(cygpath -u "$ALPHA_GCC_INSTALL_DIR")
target="$install/x86_64-w64-mingw32"
stamp="$build/.alpha-ucrt"
packages=(mingw-w64-ucrt-x86_64-{headers,crt,winpthreads,windows-default-manifest})
tools=("$ucrt"/bin/{as,ld,ar,nm,ranlib,strip,objcopy,objdump,readelf,dlltool,windres,size,strings,c++filt,addr2line}.exe)
root=$(cygpath -am "$ucrt")
versions=$(pacman -Q "${packages[@]}" mingw-w64-ucrt-x86_64-binutils)
key="ucrt-v1|$root|$install|${versions//$'\n'/|}"

prepared() {
    local entry tool path
    local -a files
    IFS= read -r entry && [[ $entry == "$key" ]] || return 1
    for tool in "${tools[@]}"; do
        for path in "$install/bin/${tool##*/}" "$target/bin/${tool##*/}"; do
            [[ -s $path && ! $path -nt $stamp ]] || return 1
        done
    done
    mapfile -t files || return 1
    for entry in "${files[@]}"; do
        [[ $entry == complete ]] && return 0
        [[ -f "$target/$entry" && ! "$target/$entry" -nt "$stamp" ]] || return 1
        [[ -s "$target/$entry" || ! -s "$ucrt/$entry" ]] || return 1
    done
    return 1
}

if [[ -f $stamp ]] && prepared < "$stamp"; then
    echo "Reusing MinGW-w64 UCRT headers, libraries and binutils"
    exit 0
fi

echo "Copying MinGW-w64 UCRT headers, libraries and binutils from $root"
mkdir -p "$build" "$target/bin" "$install/bin"
rm -f -- "$stamp"
printf '%s\n' "$key" > "$stamp.tmp"
pacman -Qlq "${packages[@]}" |
    sed -nE 's@^/ucrt64/((include|lib)/.*[^/])$@\1@p' |
    tee -a "$stamp.tmp" |
    tar -C "$ucrt" -cf - -T - |
    tar -C "$target" -xf -
test -s "$target/include/windows.h"
test -s "$target/lib/crt2.o"
cp -- "${tools[@]}" "$install/bin/"
cp -- "${tools[@]}" "$target/bin/"
printf '%s\n' complete >> "$stamp.tmp"
mv -f -- "$stamp.tmp" "$stamp"
