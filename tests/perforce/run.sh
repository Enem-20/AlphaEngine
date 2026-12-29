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
ln -s "$(realpath "$(command -v p4)")" "$work/real-p4"
# Let the real edit complete before dropping its reply or advancing the
# second client. This makes races with the confirming fstat deterministic.
cat > "$work/p4" <<'P4'
#!/usr/bin/env bash
set -euo pipefail
p4="$FIXTURE_ROOT/real-p4"
# Lose the connection after Perforce has written one reviewed file and
# updated its have list. Retrying must start with a fresh preview.
if [[ -e "$FIXTURE_ROOT/interrupt-sync" && " $* " == *" sync -s "* ]]; then
    IFS= read -r first
    cat >/dev/null
    printf '%s\n' "$first" | "$p4" "$@" >/dev/null
    mv "$FIXTURE_ROOT/interrupt-sync" "$FIXTURE_ROOT/interrupted"
    exit 1
fi
# Count each target even when several drafts share an edit command. A lost
# acknowledgement must be resolved by a fresh read before applying the file.
if [[ " $* " == *" edit "* ]]; then
    for arg in "$@"; do
        if [[ $arg == "$FIXTURE_ROOT/ws/auto"* ]]; then
            echo "${arg##*/}" >> "$FIXTURE_ROOT/automatic"
            if [[ " $* " == *" -t "* ]]; then echo unexpected-type >> "$FIXTURE_ROOT/automatic"; fi
        fi
    done
    if [[ " $* " == *" $FIXTURE_ROOT/ws/autoLost "* ]]; then
        "$p4" "$@" >/dev/null
        mv "$FIXTURE_ROOT/p4d" "$FIXTURE_ROOT/lost-ack"
        exit 1
    fi
fi
case " $* " in
    *" fstat -Ro "*" $FIXTURE_ROOT/ws/draftVerify "*)
        "$p4" "$@" >/dev/null
        exit 1 ;;
    *" edit $FIXTURE_ROOT/ws/draft"*|*" edit -t +l $FIXTURE_ROOT/ws/draft"*)
        name=$(basename "${!#}")
        echo "$name" >> "$FIXTURE_ROOT/attempts"
        case "$name" in
            draftLost)   "$p4" "$@" >/dev/null; exit 1 ;;
            draftSilent) "$p4" "$@" >/dev/null; exit 0 ;;
            draftRace|draftLock|draftTypeRace)
                "$p4" "$@"
                cd "$FIXTURE_ROOT/other"
                export P4USER=bob P4CLIENT=secondary
                # A pending +l conversion still allows a second client to
                # open the ordinary depot type before the submit lock.
                "$p4" edit "$name" >/dev/null
                if [[ "$name" == draftRace ]]; then
                    echo newer > "$name"
                    "$p4" submit -d 'Advance during checkout' "$name" >/dev/null
                elif [[ "$name" == draftLock ]]; then
                    "$p4" lock "$name" >/dev/null
                fi
                exit 0 ;;
        esac ;;
esac
exec "$p4" "$@"
P4
chmod +x "$work/p4"
cd "$work/ws"
env -i FIXTURE_ROOT="$work" PATH="$work:/usr/bin:/bin" HOME="$work/home" P4USER=alice P4CLIENT=primary \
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
regular=(editMe deleteMe shared locked missing stale draftOK draftLost draftSilent draftVerify
         draftRace draftLock draftType draftTypeRace autoPlain autoLost autoConflict autoLocked autoClean)
exclusive=(existing free draftExclusive autoExclusive)
for file in "${regular[@]}" "${exclusive[@]}"; do echo "base $file" > "$file"; done
p4 add -t text+l "${exclusive[@]}"
p4 reconcile -a "${regular[@]}"
p4 submit -d 'Seed isolated test'
p4 -c same-root sync -k shared
p4 -c same-root edit shared
(cd ../other && P4USER=bob P4CLIENT=secondary p4 sync shared locked existing free stale draftRace draftLock draftTypeRace autoLocked)
p4 edit stale
echo updated > stale
p4 submit -d 'Advance stale in one client' stale
p4 counter -f change 232
for file in .gitignore alternate; do
    echo "$file" > "$file"
    p4 add "$file"
    printf 'Change: new\nDescription:\n\tFixture\nFiles:\n\t//depot/%s\n' "$file" | p4 change -i
done
echo private > shelfOnly
p4 add shelfOnly
printf 'Change: new\nDescription:\n\tSaved review\nFiles:\n\t//depot/shelfOnly\n' | p4 change -i
p4 shelve -c 235
p4 revert -c 235 shelfOnly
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

# One empty and one out-of-date workspace on a separate stream. Run the
# normal client CLI for every operation, including edits by a second client.
printf 'Depot: Game\nType: stream\nMap: Game/...\nStreamDepth: //Game/1\n' | p4 depot -i
printf 'Stream: //Game/_Main\nName: Main\nParent: none\nOwner: alice\nParentView: inherit\nType: mainline\nPaths:\n\tshare ...\n' | p4 stream -i
for ws in writer reader fresh; do
    mkdir "../$ws"
    printf 'Client: %s\nRoot: %s\nStream: //Game/_Main\n' "$ws" "$(realpath "../$ws")" | p4 client -i
    echo "P4CLIENT=$ws" > "../$ws/.p4fixture"
done
(
    cd ../writer
    mkdir assets
    for i in {1..280}; do echo "$i" > "assets/asset $i"; done
    echo base > story
    echo old > obsolete
    printf 'binary\0data' > texture
    p4 add -t binary+l texture
    p4 add assets/* story obsolete >/dev/null
    p4 submit -d 'Seed stream project' >/dev/null
    (cd ../reader && p4 sync ... >/dev/null && p4 edit story)
    p4 edit story
    echo next > story
    p4 delete obsolete
    echo new > 'assets/level @#1'
    p4 add -f 'assets/level @#1'
    p4 submit -d 'Add, update and delete' >/dev/null
)
../check
test -z "$(sort ../attempts | uniq -d)"
printf '%s\n' autoExclusive autoLost autoPlain > ../expected
sort ../automatic | diff -u ../expected -
FIXTURE
