#!/bin/bash
# What runs in the build window: setup.sh with the discs the player picked, then the
# window stays open until they have read the end of it.
#
#   build-step.sh <install> <status file> <setup.sh arguments...>
install="$1"; status="$2"; shift 2
cd "$install" || { echo 1 > "$status"; exit 1; }
rc=0
"$install/setup.sh" --yes "$@" || rc=$?
echo "$rc" > "$status"
echo
if [ "$rc" = 0 ]; then echo "RingOut is installed in $install."
else echo "The build stopped (status $rc). The logs are in $install/work/."; fi
printf 'Press Enter to close this window. '
read -r _ || true
exit "$rc"
