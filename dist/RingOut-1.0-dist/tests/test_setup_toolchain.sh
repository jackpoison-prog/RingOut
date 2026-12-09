#!/bin/bash
# Checks setup.sh's choice of compiler: a toolchain/ shipped beside setup.sh (the
# macOS package, and the Linux AppImage install) is used ALONE, so a system clang
# or gcc of another version, or headers from another glibc, can never leak in.
# Without one, Linux keeps probing the system's compilers as before. One candidate per
# line: an install path with a space in it must stay one candidate.
#
#   bash dist/RingOut-1.0-dist/tests/test_setup_toolchain.sh
set -u
HERE="$(cd "$(dirname "$0")/.." && pwd)"
RINGOUT_SETUP_LIB=1 source "$HERE/setup.sh"
set +eu +o pipefail
fail=0
check() { # name expected actual
    if [ "$2" = "$3" ]; then echo "ok   $1"; else echo "FAIL $1: want '$2', got '$3'"; fail=1; fi
}
T="$(mktemp -d)"; trap 'rm -rf "$T"' EXIT
P="$T/My Install"                     # a space, as in "Steam Games"
mkdir -p "$P/toolchain/bin"
printf '#!/bin/sh\n' > "$P/toolchain/bin/clang"; chmod +x "$P/toolchain/bin/clang"

check "linux, no toolchain: system compilers" $'clang\ngcc\ncc' "$(compiler_candidates Linux "$T/none")"
check "linux, bundled toolchain: it alone"    "$P/toolchain/bin/clang" "$(compiler_candidates Linux "$P")"
check "macOS: its toolchain"                  "$P/toolchain/bin/clang" "$(compiler_candidates Darwin "$P")"
check "bundled dir found"                     "$P/toolchain/bin" "$(bundled_toolchain "$P")"
check "no bundled dir"                        "" "$(bundled_toolchain "$T/none")"
chmod -x "$P/toolchain/bin/clang"
check "non-executable clang is not a toolchain" "" "$(bundled_toolchain "$P")"
exit $fail
