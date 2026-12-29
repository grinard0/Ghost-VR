#!/usr/bin/env bash
# SPDX-License-Identifier: LGPL-2.1-or-later
# Builds wowprospero.prx, the processor of 32-bit games (it translates their code to 64-bit), with patches/, for the kit
# runtime pc/upstream.json names: compiled and linked as prospero-win's tools/build_wine_ps5.sh does at that revision,
# against a stand-in for the 13 names it takes from ntdll.prx. About 10 seconds.
#   build.sh [out dir]           -> <out dir>/wowprospero.prx (pc/wowprospero/out by default)
# It builds the kit's own first: without our patches it has to give the kit's file, every byte (12-28: kit048's does).
set -euo pipefail
export LC_ALL=C   # the order of the SDK's *.so decides which library a name comes from: libkernel.so before libkernel_web.so
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd); pc=$(cd -- "$here/.." && pwd)
mkdir -p "${1:-$here/out}"; out=$(cd "${1:-$here/out}" && pwd)
pw=$pc/prospero-win-src; foundation=$pc/refs/boilerplate-3059751; tool=$foundation/build/host/ps5-native-tool
export PS5_PAYLOAD_SDK=$pc/refs/sdk/ps5-payload-sdk
export LLVM_CONFIG=${LLVM_CONFIG:-/opt/homebrew/opt/llvm@18/bin/llvm-config}
export PS5_CLANG=${PS5_CLANG:-/opt/homebrew/opt/llvm@18/bin/clang}
sdk=$PS5_PAYLOAD_SDK; ar=$("$LLVM_CONFIG" --bindir)/llvm-ar; cc=(sh "$foundation/tooling/prospero-clang18")
field() { python3 -c 'import json, sys; d = json.load(open(sys.argv[1])); print(d[sys.argv[2]][sys.argv[3]])' "$pc/upstream.json" "$1" "$2"; }
rev=$(field prospero_win revision); kit=$(field kit name); kit=${kit#kit}; kit=$((10#$kit))
theirs=$pc/dl/playden-kit-0.$kit-runtime/lib/wine/x86_64-unix/wowprospero.prx
[ -f "$theirs" ] || { echo "no $theirs" >&2; exit 1; }
commit=$(git -C "$pw" show "$rev:tools/build_wine_ps5.sh" | sed -n 's/^WINE_COMMIT=//p')
headers=$pc/refs/wine-$commit-winebus/include   # pc/winebus/build_unix.sh fetches them
[ -f "$headers/winternl.h" ] || { echo "no $headers: run pc/winebus/build_unix.sh first" >&2; exit 1; }
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT

module() {   # module <tree> <output prx>
    local tree=$1 obj=$1/obj objects=() pids=() u
    mkdir -p "$obj/lib"
    for u in wine/wowprospero/unix.c src/pw_x86_engine.c src/pw_x86_block.c src/pw_x86_cache.c src/pw_x86_hostexec.c \
             src/pw_x86_reencode.c src/pw_x87.c src/pw_guest_fp.c src/pw_vm.c src/pw_vm_posix.c; do
        "${cc[@]}" -std=gnu11 -O2 -fPIC -D__WINESRC__ -DWINE_UNIX_LIB -D_REENTRANT -I"$tree/wine/wowprospero" \
            -I"$headers" -I"$tree/src" -I"$tree/include" -c "$tree/$u" -o "$obj/wow_$(basename "$u" .c).o" & pids+=($!)
        objects+=("$obj/wow_$(basename "$u" .c).o")
    done
    for u in "${pids[@]}"; do wait "$u"; done
    (cd "$obj" && "$ar" x "$sdk/target/lib/libc.a" emutls.o)
    python3 "$tree/tools/gen_prx_descriptor.py" "$obj/desc.c" __wine_unix_call_funcs
    "${cc[@]}" -std=c11 -O2 -fPIC -I"$tree/wine/ps5" -c "$obj/desc.c" -o "$obj/desc.o"
    "${cc[@]}" -std=gnu11 -O2 -fPIC -w -c "$here/ntdll_standin.c" -o "$obj/standin.o"
    "$sdk/bin/prospero-lld" --shared -soname ntdll.prx -o "$obj/ntdll.elf" "$obj/standin.o"
    for u in libm libpthread libunwind; do "$ar" rcs "$obj/lib/$u.a"; done
    "$sdk/bin/prospero-lld" --shared -Bsymbolic -T "$foundation/tooling/native/ps5-pie.ld" -T "$tree/wine/ps5/prx_eh_frame.ld" \
        --eh-frame-hdr -soname wowprospero.prx -z defs --warn-unresolved-symbols -L"$obj/lib" -o "$obj/shared.elf" \
        "${objects[@]}" "$obj/emutls.o" "$obj/desc.o" "$obj/ntdll.elf" "$sdk/target/lib/libunwind.a" \
        --as-needed "$sdk"/target/lib/*.so > "$obj/link.log" 2>&1 || { cat "$obj/link.log" >&2; exit 1; }
    ! grep -i undefined "$obj/link.log" >&2 || exit 1
    "$tool" link --module --in "$obj/shared.elf" --out "$obj/module.elf" --stub-dir "$sdk/target/lib" --stub "$obj/ntdll.elf" \
        --module-sdk 0x02000009 --companion-sdk 0x08050001 --file-name wowprospero.prx >/dev/null
    "$tool" self --sign --in "$obj/module.elf" --out "$2" >/dev/null
}

for tree in kit ours; do
    mkdir "$work/$tree"
    git -C "$pw" archive "$rev" src include tests wine/wowprospero wine/ps5 tools/gen_prx_descriptor.py | tar -x -C "$work/$tree"
done
for p in "$here"/patches/*.patch; do patch -d "$work/ours" -p1 -s -F0 < "$p"; done
module "$work/kit" "$work/kit.prx"
cmp "$work/kit.prx" "$theirs" || { echo "wowprospero built without our patches is not $theirs: nothing built" >&2; exit 1; }
module "$work/ours" "$out/wowprospero.prx"
echo "wowprospero: $(stat -f %z "$out/wowprospero.prx" 2>/dev/null || stat -c %s "$out/wowprospero.prx") bytes; without our patches, byte for byte kit0$kit's"
