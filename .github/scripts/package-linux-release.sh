#!/bin/bash
# Builds all three Linux release assets into one folder, in the order the
# release route needs them:
#
#   RingOut-<v>-steamdeck-x86_64.zip   package-deck.sh  (builds the runtime in
#                                      the Debian 12 container unless SKIP_BUILD=1)
#   RingOut-<v>-linux-x86_64.zip       package-dist.sh  (same runtime)
#   RingOut-<v>-x86_64.AppImage        package-appimage.sh (the Linux package's
#                                      stage plus the bundled toolchain)
#
#   VERSION=2.0.4 OUT=/abs/dir ./.github/scripts/package-linux-release.sh
#
# Env (passed through to the three scripts):
#   VERSION=x.y.z  defaults to the VERSION file
#   OUT=dir        output directory (default dist/release-<VERSION>)
#   SKIP_BUILD=1   reuse build-deck/moderngekko-run (package-deck.sh)
#   TOOLCHAIN=dir  reuse a built toolchain/ for the AppImage
#   CACHE=dir      toolchain downloads (package-appimage.sh's default otherwise)
#
# WHY ONE SCRIPT. The AppImage was first built by hand beside the zips, and the
# Deck test copy was built with SKIP_SOURCE=1: a published AppImage without the
# GPL source bundle breaks the offer every other asset keeps. Building all three
# here, with SKIP_SOURCE refused, makes the release set one command and one
# version, and the summary at the end is what the release notes' asset list and
# the post-upload size check compare against.
set -euo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
S="$REPO/.github/scripts"
export VERSION="${VERSION:-$(cat "$REPO/VERSION")}"
export OUT="${OUT:-$REPO/dist/release-$VERSION}"

if [ -n "${SKIP_SOURCE:-}" ]; then
    echo "SKIP_SOURCE is set: release assets must carry the GPL source. Unset it." >&2
    exit 1
fi
case "$OUT" in /*) ;; *) echo "OUT must be an absolute path (got $OUT)" >&2; exit 1 ;; esac
mkdir -p "$OUT"

echo "==== Steam Deck zip ===="
"$S/package-deck.sh"
echo "==== Linux zip ===="
"$S/package-dist.sh"
echo "==== AppImage ===="
"$S/package-appimage.sh"
rm -rf "$OUT/_appimage-stage"

echo
echo "==== RingOut $VERSION Linux assets in $OUT ===="
missing=0
for f in "RingOut-$VERSION-steamdeck-x86_64.zip" "RingOut-$VERSION-linux-x86_64.zip" "RingOut-$VERSION-x86_64.AppImage"; do
    if [ -f "$OUT/$f" ]; then
        printf '%-42s %10s bytes  md5 %s\n' "$f" "$(stat -c %s "$OUT/$f")" "$(md5sum "$OUT/$f" | cut -c1-12)"
    else
        echo "MISSING: $f" >&2; missing=1
    fi
done
exit "$missing"
