#!/usr/bin/env bash
# The first look at a new game version, when the launcher has installed it (docs/development/game-update.md). It reads only, and writes into out/game-<version>/.
#   bash scripts/game_update/first_look.sh <out/game-<old version>>       from the repository root, in Git Bash
# With the exporter that the old version's folder keeps (bin/scviewer.exe), so that every difference is the game's. What it writes for the new version is what the
# next update compares with.
set -uo pipefail
OLD=${1:?the folder of the version before}; HERE=scripts/game_update; SB=$PWD/target/debug/starbreaker.exe; EXE=$PWD/$OLD/bin/scviewer.exe
for f in "$OLD/files.txt" "$OLD/Game2.dcb" "$EXE" "$SB"; do [ -f "$f" ] || { echo "there is no $f"; exit 1; }; done
P4K=$(cargo run -q --locked -p scbridge-ffi --example discover) || exit 1
LIVE=$(dirname "$(cygpath -u "$P4K")")
VER=$(python -I -c "import json,sys; print(json.load(open(sys.argv[1]))['Data']['Version'])" "$(cygpath -w "$LIVE/build_manifest.id")") || exit 1
OUT=out/game-$VER; [ "$OUT" -ef "$OLD" ] && { echo "the installed game is still $VER"; exit 1; }
mkdir -p "$OUT/bin" "$OUT/first"
say() { echo "$(date +%H:%M:%S) $*" | tee -a "$OUT/first/summary.txt"; }
step() { # name, command...: its output to a file, one line here
  local n=$1; shift; local t=$SECONDS; "$@" > "$OUT/first/$n.txt" 2>&1; local r=$?
  say "$([ $r = 0 ] && echo ok || echo "FAILED($r)") $n $((SECONDS-t))s $(tail -1 "$OUT/first/$n.txt" | cut -c1-220)"; return $r; }
say "game $VER, the exporter of $OLD"
# The archive's files, and the DataCore: what changed in the structs that our code reads.
"$SB" p4k list --crc > "$OUT/files.txt" 2> "$OUT/first/list.txt" || say "FAILED list: $(tail -1 "$OUT/first/list.txt")"
step files python -I $HERE/files.py "$OLD/files.txt" "$OUT/files.txt" "$OUT/first/files.md"
step extract "$SB" p4k extract -o "$OUT/dcb" --filter '**/Game2.dcb' && mv "$(find "$OUT/dcb" -name Game2.dcb | head -1)" "$OUT/Game2.dcb" && rm -r "$OUT/dcb"
step datacore python -I $HERE/datacore.py "$OLD/Game2.dcb" "$OUT/Game2.dcb" . "$OUT/first/datacore.md"
# One of each kind.
"$EXE" catalog --no-cache > "$OUT/catalog.json" 2> "$OUT/first/catalog.txt" || say "FAILED catalog: $(tail -1 "$OUT/first/catalog.txt")"
step fighter "$EXE" decomposed-tar AEGS_Gladius "$OUT/first/fighter.tar" --no-cache --materials colors
step hangar "$EXE" environment-tar Data/ObjectContainers/PU/loc/mod/common/hangar/hightech_a/hangar_xltop_001.socpak "$OUT/first/hangar.tar" --no-cache
step box "$EXE" decomposed-tar Carryable_TBO_FL_16SCU_Commodity_Organic "$OUT/first/box.tar" --no-cache
step rifle "$EXE" decomposed-tar behr_rifle_ballistic_01 "$OUT/first/rifle.tar" --no-cache
step pack "$EXE" sim-pack CRUS_Starlifter_C2 "$OUT/first/c2.ucpack" --no-cache
say "read $OUT/first/files.md and datacore.md, then go on with docs/development/game-update.md"
