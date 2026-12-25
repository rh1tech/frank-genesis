#!/bin/bash
# frank-genesis — release images for every board: ./release.sh [A.BB]
# Output: release/<board>_frank-genesis_A_BB.uf2 (console on the UART: the native USB is the host)
# and release/sdcard_A_BB.zip: sdcard/, with metadata.bin when a ScreenScraper download is
# in $FRANK_GENESIS_METADATA (tools/mkmeta.py; descr/ and images/160/ inside)
# JOBS=N: boards built at a time (default 4, three compilers each)
# SPDX-License-Identifier: GPL-3.0-or-later
set -e
cd "$(dirname "$0")"
[ -n "$1" ] && echo "$1" > version.txt
V=$(tr -d '[:space:]' < version.txt); V=${V//./_}
mkdir -p release
export V CMAKE_BUILD_PARALLEL_LEVEL=${CMAKE_BUILD_PARALLEL_LEVEL:-3}
one() {   # BOARD: its own empty build directory, its log beside the image
    l=$(echo "$1" | tr A-Z a-z)
    log=release/build_$l.log
    ./build.sh "$1" -clean -uart > "$log" 2>&1 || { echo "FAILED $1: $log" >&2; return 1; }
    f=$(ls "build-$l"/*.uf2 | head -1)
    n=$(basename "$f" .uf2)
    cp "$f" "release/${n}_$V.uf2"
    rm "$log"
    echo "release/${n}_$V.uf2"
}
export -f one
# one chip, and FRANK Next's two (the masters NA, NB and their slaves SL, SB)
printf '%s\n' M2 M1 Z0 PC OL NA NB SL SB | xargs -P "${JOBS:-4}" -L1 bash -c 'one "$@"' _

# the card: sdcard/ as it is in git, and metadata.bin made now when there is a download
META=${FRANK_GENESIS_METADATA:-/Volumes/1TB/Documents/FRANK/genesis/metadata}
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
cp -R sdcard/ "$T/"
find "$T" -name .gitkeep -delete
if [ -d "$META" ]; then
    python3 tools/mkmeta.py "$META" "$T/genesis/metadata.bin"
else
    echo "no ScreenScraper metadata in $META (FRANK_GENESIS_METADATA): the card without box art" >&2
fi
rm -f "release/sdcard_$V.zip"
(cd "$T" && zip -qr -X "$OLDPWD/release/sdcard_$V.zip" README.md genesis)
echo "release/sdcard_$V.zip"
