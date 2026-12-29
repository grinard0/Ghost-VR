#!/usr/bin/env bash
# wowprospero's translator (32-bit games) and prefixes a processor ignores (Alien: Isolation 760, pc/wowprospero): the
# kit's own translator has to refuse the report's bytes, ours to take every one, and prospero-win's own translator tests
# have to pass with our patches. x86-64 programs: on the Mac they run under Rosetta.
#   run.sh [prospero-win checkout]
set -euo pipefail
cd -- "$(dirname -- "$0")/../../.."
pw=${1:-pc/prospero-win-src}; here=tests/pc/x86prefix
rev=$(python3 -c 'import json; print(json.load(open("pc/upstream.json"))["prospero_win"]["revision"])')
git -C "$pw" cat-file -e "$rev" 2>/dev/null || { echo "no prospero-win $rev in $pw"; exit 2; }
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
export ROSETTA_ADVERTISE_AVX=1   # Rosetta says it has BMI2 only when asked: the re-encoder's bt and ah-bh forms need it
for tree in kit ours; do
    mkdir "$work/$tree"
    git -C "$pw" archive "$rev" src include tests wine/wowprospero | tar -x -C "$work/$tree"
done
for p in pc/wowprospero/patches/*.patch; do patch -d "$work/ours" -p1 -s -F0 < "$p"; done
flags=(-std=gnu11 -O1 -w -D_DEFAULT_SOURCE)
link=()
if [ "$(uname -s)" = Darwin ]; then
    # Mach-O has no .type and .size and its C names begin with _; a guest needs memory below 4 GiB; the tests read
    # Linux's register names, and the Mac calls a protected page SIGBUS
    flags+=(-arch x86_64 -D_DARWIN_C_SOURCE -D_XOPEN_SOURCE=700 -DMAP_FIXED_NOREPLACE=MAP_FIXED -include unistd.h)
    link=(-Wl,-pagezero_size,0x1000 -Wl,-no_pie)
    for tree in kit ours; do
        sed -i '' -E 's/"[[:space:]]*\.(type|size) [^"]*"/""/; s/"\.globl ([a-z])/"\.globl _\1/; s/^( *)"([a-z_0-9]+:\\n")/\1"_\2/' \
            "$work/$tree/src/pw_x86_block.c" "$work/$tree/tests/test_pw_x86_reencode.c"
        sed -i '' -E 's/uc_mcontext\.gregs\[REG_R(SP|IP)\]/uc_mcontext->__ss.__r\1/g; s/__rSP/__rsp/g; s/__rIP/__rip/g; s/\(greg_t\)//g
            s/^( *)assert\(!sigaction\(SIGSEGV, &([a-z]+), NULL\)\);/\1assert(!sigaction(SIGSEGV, \&\2, NULL)); assert(!sigaction(SIGBUS, \&\2, NULL));/' "$work/$tree"/tests/test_pw_x86_*.c
    done
fi
dbt="engine cache block reencode hostexec"; rest="x87 guest_fp guest_call vm vm_posix"
CC=${CC:-clang}; root=$PWD; upstream="block hostexec engine reencode smc"
# Rosetta doesn't keep the flags of a lock add that faults, which this one reads (the kit's own source fails it there too)
[ "$(uname -s)" = Darwin ] || upstream="$upstream fault_markers"
object() { "$CC" "${flags[@]}" -I"$work/$1/src" -I"$work/$1/include" -c "$2" -o "$work/$1/$3.o" > "$work/$1/$3.build" 2>&1 || { echo "FAIL: $1's $3 doesn't build"; grep -m5 error "$work/$1/$3.build"; }; }
# four at a time: the translator once for each tree, then the tests
jobs_=0; go() { "$@" & jobs_=$((jobs_ + 1)); [ $((jobs_ % 4)) != 0 ] || wait; }
for tree in kit ours; do
    for u in $dbt; do go object $tree "$work/$tree/src/pw_x86_$u.c" $u; done
    for u in $rest; do go object $tree "$work/$tree/src/pw_$u.c" $u; done
    go object $tree "$root/$here/test.c" prefix
done
for t in $upstream; do go object ours "$work/ours/tests/test_pw_x86_$t.c" test_$t; done
wait
program() { local o=(); for u in $dbt $rest; do o+=("$work/$1/$u.o"); done; "$CC" "${flags[@]}" ${link[@]+"${link[@]}"} "$work/$1/$2.o" "${o[@]}" -o "$work/$3" > "$work/$3.build" 2>&1 || { echo "FAIL: $3 doesn't link"; grep -m5 -A3 -iE "error|undefined" "$work/$3.build"; }; }
go program kit prefix kit-prefix; go program ours prefix our-prefix
for t in $upstream; do go program ours test_$t our-$t; done
wait
fail=0
timeout 60 "$work/kit-prefix" > "$work/kit.txt" 2>&1 && { echo "FAIL: the kit's own translator takes the report's bytes: this test proves nothing"; fail=1; }
grep -q "FAIL (engine): f3 | 9c 8f 44 24 24" "$work/kit.txt" || { echo "FAIL: the kit's translator didn't stop where the report did"; head -3 "$work/kit.txt"; fail=1; }
echo "the kit's translator: $(tail -1 "$work/kit.txt") (they have to fail)"
if timeout 60 "$work/our-prefix" > "$work/ours.txt" 2>&1; then echo "ours: $(tail -1 "$work/ours.txt")"; else head -20 "$work/ours.txt"; tail -1 "$work/ours.txt"; echo "FAIL: ours"; fail=1; fi
for t in $upstream; do { c=0; timeout 60 "$work/our-$t" > "$work/$t.txt" 2>&1 || c=$?; echo $c > "$work/$t.code"; } & done
wait
for t in $upstream; do
    if [ "$(cat "$work/$t.code")" = 0 ]; then echo "prospero-win's $t test: ok"; else echo "FAIL: prospero-win's $t test"; tail -3 "$work/$t.txt"; fail=1; fi
done
exit $fail
