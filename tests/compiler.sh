# SPDX-License-Identifier: GPL-3.0-or-later
# Sourced by tests/run.sh ($out set): a compiler whose programs run. The Mac's own cc can be older than its system: with Xcode
# deleted, the Command Line Tools' clang 17 stayed, and on macOS 27 every program it builds with AddressSanitizer hangs before
# main (12-28: a test sat there for 8 minutes at full load). Homebrew's llvm then stands in for cc, clang, c++ and clang++.
gv_asan_runs() { # <compiler...>: an empty program with AddressSanitizer ends within 10 s
    printf 'int main(void) { return 0; }\n' >"$out/asan_probe.c"
    rm -f "$out/asan_probe"
    "$@" -fsanitize=address -o "$out/asan_probe" "$out/asan_probe.c" 2>/dev/null &&
        perl -e 'alarm 10; exec @ARGV' "$out/asan_probe" 2>/dev/null
}
if ! gv_asan_runs cc; then
    gv_llvm=${GVR_LLVM:-/opt/homebrew/opt/llvm/bin}
    gv_sdk=$(xcrun --show-sdk-path 2>/dev/null || true)
    if [ -x "$gv_llvm/clang" ] && gv_asan_runs "$gv_llvm/clang" ${gv_sdk:+-isysroot "$gv_sdk"}; then
        mkdir -p "$out/compiler"
        for gv_name in cc:clang clang:clang c++:clang++ clang++:clang++; do
            printf '#!/bin/sh\nexec "%s/%s" %s "$@"\n' "$gv_llvm" "${gv_name#*:}" "${gv_sdk:+-isysroot \"$gv_sdk\"}" >"$out/compiler/${gv_name%%:*}"
            chmod +x "$out/compiler/${gv_name%%:*}"
        done
        PATH=$out/compiler:$PATH
        export PATH
        echo "compiler: Homebrew's llvm (programs of the Mac's own cc hang with AddressSanitizer)"
    else
        echo "compiler: programs built with AddressSanitizer don't run here (cc, $gv_llvm/clang): the tests can't" >&2
        exit 1
    fi
fi
