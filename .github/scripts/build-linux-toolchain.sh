#!/bin/bash
# Builds the toolchain the Linux AppImage ships: clang 23 + lld + llvm-profdata,
# cmake, ninja, and a Debian 12 sysroot, so a player's machine needs no build
# tools or headers at all (SteamOS has neither). Every download is pinned in
# linux-toolchain.lock and checked against its SHA-256.
#
#   .github/scripts/build-linux-toolchain.sh <out-dir>      -> <out-dir>/toolchain/
#
# Env: CACHE=dir   where downloads are kept (default ~/.cache/ringout/toolchain-cache)
#
# It ends by proving the result with an EMPTY environment (env -i): a probe
# compiles and links as a program and as an -flto shared library, against the
# sysroot only, and nothing it or the tools need is newer than the floors below.
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
LOCK="$HERE/linux-toolchain.lock"
OUT="${1:?usage: build-linux-toolchain.sh <out-dir>}"
CACHE="${CACHE:-${XDG_CACHE_HOME:-$HOME/.cache}/ringout/toolchain-cache}"
TC="$OUT/toolchain"
CLANG_MAJOR=23
MODULE_GLIBC_FLOOR=2.36   # the sysroot's glibc: what the player's module may need
HOST_GLIBC_FLOOR=2.35     # what the bundled tools themselves may need (SteamOS 3.5+, Ubuntu 22.04)
# Debian drops superseded versions from its pool; the snapshot archive keeps them all.
SNAPSHOT=https://snapshot.debian.org/archive/debian/20261204T000000Z

mkdir -p "$CACHE"
case "$(cd "$OUT" 2>/dev/null && pwd)" in "$CACHE"*) echo "out-dir must not be inside the cache" >&2; exit 1 ;; esac

fetch() { # url sha256 -> path of the verified file in the cache
    local url="$1" sha="$2" f
    f="$CACHE/$(basename "$url")"
    if [ ! -f "$f" ] || ! echo "$sha  $f" | sha256sum -c --status; then
        rm -f "$f.part"
        if ! curl -fL --retry 3 -s -S -o "$f.part" "$url"; then
            case "$url" in
                https://deb.debian.org/debian/*) curl -fL --retry 3 -s -S -o "$f.part" "$SNAPSHOT/${url#https://deb.debian.org/debian/}" ;;
                *) return 1 ;;
            esac
        fi
        echo "$sha  $f.part" | sha256sum -c --status || { echo "SHA-256 mismatch: $url" >&2; rm -f "$f.part"; return 1; }
        mv "$f.part" "$f"
    fi
    printf '%s' "$f"
}

lock() { awk -v n="$1" '$1 == n {print $2, $3}' "$LOCK"; }

# Highest GLIBC_x.y a binary needs (0 when it needs none).
glibc_need() {
    { objdump -T "$1" 2>/dev/null | grep -o 'GLIBC_[0-9.]*' | sed 's/GLIBC_//'; echo 0; } | sort -V | tail -1
}
le() { [ "$(printf '%s\n%s\n' "$1" "$2" | sort -V | head -1)" = "$1" ]; }   # $1 <= $2

rm -rf "$TC"
mkdir -p "$TC/bin" "$TC/lib" "$TC/share" "$TC/sysroot" "$TC/LICENSES"
X="$(mktemp -d)"; trap 'rm -rf "$X"' EXIT

echo "==> LLVM"
read -r url sha <<< "$(lock llvm)"
llvm="$(fetch "$url" "$sha")"
top="$(basename "$url" .tar.xz)"
tar -xJf "$llvm" -C "$X" --wildcards \
    "$top/bin/clang-$CLANG_MAJOR" "$top/bin/lld" "$top/bin/llvm-profdata" "$top/bin/llvm-ar" \
    "$top/lib/clang/$CLANG_MAJOR/include/*" "$top/lib/clang/$CLANG_MAJOR/lib/*" "$top/LICENSE.TXT" 2>/dev/null ||
tar -xJf "$llvm" -C "$X" --wildcards \
    "$top/bin/clang-$CLANG_MAJOR" "$top/bin/lld" "$top/bin/llvm-profdata" "$top/bin/llvm-ar" \
    "$top/lib/clang/$CLANG_MAJOR/include/*" "$top/lib/clang/$CLANG_MAJOR/lib/*"
for b in "clang-$CLANG_MAJOR" lld llvm-profdata llvm-ar; do install -m 755 "$X/$top/bin/$b" "$TC/bin/$b"; done
ln -s "clang-$CLANG_MAJOR" "$TC/bin/clang"
ln -s lld "$TC/bin/ld.lld"
ln -s llvm-ar "$TC/bin/llvm-ranlib"; ln -s llvm-ar "$TC/bin/ar"; ln -s llvm-ar "$TC/bin/ranlib"
mkdir -p "$TC/lib/clang"; cp -a "$X/$top/lib/clang/$CLANG_MAJOR" "$TC/lib/clang/"
[ -f "$X/$top/LICENSE.TXT" ] && cp "$X/$top/LICENSE.TXT" "$TC/LICENSES/LLVM.txt"
# Of compiler-rt, setup needs the builtins, crtbegin/crtend and the profile runtime
# (--pgo); the sanitizers, fuzzer and flang runtime are most of its size.
for f in "$TC/lib/clang/$CLANG_MAJOR"/lib/*/*; do
    case "$(basename "$f")" in
        libclang_rt.builtins.a|clang_rt.crtbegin.o|clang_rt.crtend.o|libclang_rt.profile.a) ;;
        *) rm -rf "$f" ;;
    esac
done

echo "==> CMake"
read -r url sha <<< "$(lock cmake)"
cm="$(fetch "$url" "$sha")"
tar -xzf "$cm" -C "$X"
ctop="$X/$(basename "$url" .tar.gz)"
install -m 755 "$ctop/bin/cmake" "$TC/bin/cmake"
cp -a "$ctop/share/"cmake-* "$TC/share/"
cp "$(find "$ctop/doc" -name Copyright.txt | head -1)" "$TC/LICENSES/CMake.txt"

echo "==> ninja"
read -r url sha <<< "$(lock ninja)"
nz="$(fetch "$url" "$sha")"
python3 -I -c 'import sys, zipfile; zipfile.ZipFile(sys.argv[1]).extract("ninja", sys.argv[2])' "$nz" "$X"
install -m 755 "$X/ninja" "$TC/bin/ninja"
echo "ninja $(basename "$(dirname "$url")"), Apache License 2.0: https://github.com/ninja-build/ninja/blob/master/COPYING" > "$TC/LICENSES/ninja.txt"

echo "==> Debian 12 sysroot"
while read -r url sha; do
    deb="$(fetch "$url" "$sha")"
    d="$X/deb"; rm -rf "$d"; mkdir -p "$d"
    ( cd "$d" && ar x "$deb" )
    tar -xf "$d"/data.tar.* -C "$TC/sysroot"
done < <(awk '$1 == "deb" {print $2, $3}' "$LOCK")
rm -rf "$TC/sysroot/usr/share/man" "$TC/sysroot/usr/share/locale" "$TC/sysroot/usr/share/lintian"
# Debian 12's packages put the C runtime under /lib; a merged-/usr system links /lib to
# /usr/lib. Do the same here, so the linker scripts' absolute paths resolve inside the sysroot.
if [ -d "$TC/sysroot/lib" ] && [ ! -L "$TC/sysroot/lib" ]; then
    cp -a "$TC/sysroot/lib/." "$TC/sysroot/usr/lib/"; rm -rf "$TC/sysroot/lib"; ln -s usr/lib "$TC/sysroot/lib"
fi
[ -d "$TC/sysroot/lib64" ] && [ ! -L "$TC/sysroot/lib64" ] && {
    mkdir -p "$TC/sysroot/usr/lib64"; cp -a "$TC/sysroot/lib64/." "$TC/sysroot/usr/lib64/"
    rm -rf "$TC/sysroot/lib64"; ln -s usr/lib64 "$TC/sysroot/lib64"; }
# Debian's packages carry absolute links (/lib64/ld-linux-x86-64.so.2 -> /lib/...):
# inside a sysroot those point at the HOST. Make every one relative to the sysroot.
while IFS= read -r -d '' l; do
    t="$(readlink "$l")"
    case "$t" in /*) ln -sfr "$TC/sysroot$t" "$l" ;; esac
done < <(find "$TC/sysroot" -type l -print0)
mkdir -p "$TC/LICENSES/debian"
for c in "$TC"/sysroot/usr/share/doc/*/copyright; do cp "$c" "$TC/LICENSES/debian/$(basename "$(dirname "$c")").txt"; done

# clang reads clang.cfg from its own folder: every compile uses the sysroot and lld.
printf '%s\n' '--sysroot=<CFGDIR>/../sysroot' '-fuse-ld=lld' > "$TC/bin/clang.cfg"
for b in "clang-$CLANG_MAJOR" lld llvm-profdata llvm-ar cmake ninja; do
    file "$TC/bin/$b" | grep -q 'not stripped' && strip --strip-unneeded "$TC/bin/$b"
done

echo "==> checking, with an empty environment"
P="$X/probe"; mkdir -p "$P"
cat > "$P/probe.c" <<'EOF'
#include <string.h>
#include <stdio.h>
#include <math.h>
#include <pthread.h>
int probe(double x) { return (int)strlen("x") + (int)sqrt(x) + (int)sizeof(pthread_t); }
int main(void) { printf("%d\n", probe(4.0)); return 0; }
EOF
E=(env -i HOME="$X" PATH="$TC/bin")
v="$("${E[@]}" clang --version | head -1)"
case "$v" in "clang version $CLANG_MAJOR."*) ;; *) echo "FAIL: clang says '$v'" >&2; exit 1 ;; esac
"${E[@]}" clang -O2 "$P/probe.c" -o "$P/probe" -lm -lpthread
[ "$("$P/probe")" = 11 ] || { echo "FAIL: the probe program did not run" >&2; exit 1; }
"${E[@]}" clang -O2 -fPIC -shared -flto "$P/probe.c" -o "$P/probe.so" -lm
# The sysroot, not the host, must have supplied the headers.
"${E[@]}" clang -E -v "$P/probe.c" -o /dev/null 2>&1 | awk '/search starts here/,/End of search/' |
    grep -q '^ /usr/include' && { echo "FAIL: the host's /usr/include is on the search path" >&2; exit 1; }
need="$(glibc_need "$P/probe.so")"
le "$need" "$MODULE_GLIBC_FLOOR" || { echo "FAIL: the module would need glibc $need" >&2; exit 1; }
for b in "clang-$CLANG_MAJOR" lld llvm-profdata llvm-ar cmake ninja; do
    need="$(glibc_need "$TC/bin/$b")"
    le "$need" "$HOST_GLIBC_FLOOR" || { echo "FAIL: $b needs glibc $need (> $HOST_GLIBC_FLOOR)" >&2; exit 1; }
done
"${E[@]}" cmake --version >/dev/null
"${E[@]}" ninja --version >/dev/null
echo "OK: $v, glibc floors module <= $MODULE_GLIBC_FLOOR and tools <= $HOST_GLIBC_FLOOR"
du -sh "$TC"
