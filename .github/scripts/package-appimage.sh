#!/bin/bash
# Assembles the Linux AppImage: an installer holding the Linux package (the very
# stage package-dist.sh builds and checks) and the toolchain from
# build-linux-toolchain.sh, so it installs and recompiles on a machine with no
# build tools at all (the Steam Deck).
#
#   ./.github/scripts/package-appimage.sh
#
# Env:
#   OUT=dir        output directory (default dist/)
#   TOOLCHAIN=dir  reuse a built toolchain/ instead of building one
#   CACHE=dir      downloads (default ~/.cache/ringout/toolchain-cache)
#   SKIP_SOURCE=1  passed to package-dist.sh (local test builds ONLY)
set -euo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
S="$REPO/.github/scripts"
OUT="${OUT:-$REPO/dist}"
CACHE="${CACHE:-${XDG_CACHE_HOME:-$HOME/.cache}/ringout/toolchain-cache}"
VERSION="${VERSION:-$(cat "$REPO/VERSION")}"
APPIMAGE="$OUT/RingOut-$VERSION-x86_64.AppImage"
WORK="$OUT/_appimage-stage"
APPDIR="$WORK/RingOut.AppDir"
SRC_APP="$REPO/dist/RingOut-1.0-dist/appimage"

fetch() { # name -> verified file in the cache (pins in linux-toolchain.lock)
    local url sha f
    read -r url sha <<< "$(awk -v n="$1" '$1 == n {print $2, $3}' "$S/linux-toolchain.lock")"
    f="$CACHE/$1-$(basename "$url")"
    if [ ! -f "$f" ] || ! echo "$sha  $f" | sha256sum -c --status; then
        curl -fL --retry 3 -s -S -o "$f.part" "$url"
        echo "$sha  $f.part" | sha256sum -c --status || { echo "SHA-256 mismatch: $url" >&2; rm -f "$f.part"; exit 1; }
        mv "$f.part" "$f"
    fi
    printf '%s' "$f"
}

rm -rf "$WORK"; mkdir -p "$APPDIR" "$CACHE"

echo "==> the Linux package (package-dist.sh's stage and checks)"
stage="$(OUT="$WORK/dist" STAGE_ONLY=1 "$S/package-dist.sh" | sed -n 's/^STAGE=//p')"
[ -d "$stage" ] || { echo "package-dist.sh gave no stage" >&2; exit 1; }
mv "$stage" "$APPDIR/package"

echo "==> toolchain"
if [ -n "${TOOLCHAIN:-}" ]; then cp -a "$TOOLCHAIN" "$APPDIR/toolchain"
else CACHE="$CACHE" "$S/build-linux-toolchain.sh" "$WORK/tc"; mv "$WORK/tc/toolchain" "$APPDIR/toolchain"; fi

echo "==> installer"
for f in AppRun ui.sh installer.sh build-step.sh RingOut.desktop ringout.png; do cp -a "$SRC_APP/$f" "$APPDIR/"; done
chmod 755 "$APPDIR/AppRun" "$APPDIR/build-step.sh"
ln -s ringout.png "$APPDIR/.DirIcon"

"$S/privacy-scan.sh" "$APPDIR"

echo "==> AppImage"
tool="$(fetch appimagetool)"; runtime="$(fetch appimage-runtime)"
chmod +x "$tool"
rm -f "$APPIMAGE"
ARCH=x86_64 "$tool" --appimage-extract-and-run --no-appstream --runtime-file "$runtime" --comp zstd \
    "$APPDIR" "$APPIMAGE" > "$WORK/appimagetool.log" 2>&1 || { tail -20 "$WORK/appimagetool.log"; exit 1; }

echo "==> checks"
X="$WORK/extract"; mkdir -p "$X"
( cd "$X" && "$APPIMAGE" --appimage-extract >/dev/null )
R="$X/squashfs-root"
for f in package/setup.sh package/RingOut toolchain/bin/clang toolchain/bin/clang.cfg build-step.sh; do
    [ -e "$R/$f" ] || { echo "FAIL: $f missing from the AppImage" >&2; exit 1; }
done
[ -x "$R/AppRun" ] || { echo "FAIL: AppRun is not executable" >&2; exit 1; }
bad="$(cd "$R" && find . \( -path ./package/game -o -path ./package/work -o -iname '*.iso' -o -iname '*.rvz' \
       -o -path ./package/userdata/GC -o -path '*/tests' \) -print | head -5)"
[ -z "$bad" ] || { echo "FAIL: the AppImage carries: $bad" >&2; exit 1; }
rm -rf "$X"
echo
echo "$(basename "$APPIMAGE")  $(du -h "$APPIMAGE" | cut -f1)"
