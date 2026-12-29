#!/usr/bin/env bash
# Linux, public SDK only. Use the editor's compiler with CXX if needed.
# P4D=/path/to/p4d CXX=/path/to/g++ bash tests/perforce/run.sh /path/to/sdk
set -euo pipefail
project=$(cd "$(dirname "$0")/../.." && pwd)
sdk=$(realpath "${1:?pass the installed AlphaEngine SDK directory}")
work=$(mktemp -d /tmp/alpha-p4-test.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
editor="$project/src/tools/editor"
"${CXX:-g++}" -std=gnu++26 -freflection -fno-exceptions -pthread \
    -I"$editor/core" -I"$editor/project" -I"$editor/vcs" -I"$sdk/include" \
    "$project/tests/perforce/pending.cpp" "$editor/vcs/Repository.cpp" \
    -L"$sdk/bin" -Wl,-rpath,"$sdk/bin" -lAlphaEngine -lAlphaJson -o "$work/check"

# Run through local pipes. No listener, real tickets, or inherited P4 settings.
mkdir "$work"/{home,db,ws,other}
ln -s "$(realpath "$(command -v "${P4D:-p4d}")")" "$work/p4d"
ln -s "$(realpath "$(command -v p4)")" "$work/p4"
cd "$work/ws"
env -i PATH="$work:/usr/bin:/bin" HOME="$work/home" P4USER=alice P4CLIENT=primary \
    P4PORT="rsh:$work/p4d -r $work/db -L $work/log -i" P4CONFIG=.p4fixture bash -eu <<'FIXTURE'
touch .p4fixture
mkdir ../other/.git
echo P4CLIENT=secondary > ../other/.p4fixture
client() {
    printf 'Client: %s\nOwner: %s\nRoot: %s\nView:\n\t//depot/... //%s/...\n' \
        "$1" "$2" "$3" "$1" | p4 client -i
}
client primary alice "$PWD"
client secondary bob "$(realpath ../other)"
client same-root alice "$PWD"
for file in editMe deleteMe shared locked existing free missing stale; do echo "base $file" > "$file"; done
p4 add -t text+l existing free
p4 reconcile -a editMe deleteMe shared locked missing stale
p4 submit -d 'Seed isolated test'
p4 -c same-root sync -k shared
p4 -c same-root edit shared
(cd ../other && P4USER=bob P4CLIENT=secondary p4 sync shared locked existing free stale)
p4 edit stale
echo updated > stale
p4 submit -d 'Advance stale in one client' stale
p4 counter -f change 232
for file in .gitignore alternate; do
    echo "$file" > "$file"
    p4 add "$file"
    printf 'Change: new\nDescription:\n\tFixture\nFiles:\n\t//depot/%s\n' "$file" | p4 change -i
done
mkdir build
for i in {1..500}; do echo generated > "build/file $i"; done
echo generated > "build/file@0"
p4 add -f build/* >/dev/null
echo 'build/' > .p4ignore
echo opened > "default add"
p4 add "default add"
echo new > new
chmod u+w editMe
echo changed > editMe
mv deleteMe ../removed
../check
FIXTURE
