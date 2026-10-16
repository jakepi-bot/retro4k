#!/usr/bin/env bash
# Headless verification: proves the games render, are deterministic, and that
# each game's logic actually progresses. Exits non-zero on failure.
#
#   scripts/verify.sh [path-to-binary]
set -euo pipefail

BIN="${1:-./build/retro4k}"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
fail() { echo "  FAIL: $*"; exit 1; }

echo "== games registered =="
"$BIN" --list-games | sed 's/^/  /'

echo "== the launcher renders =="
"$BIN" --frames 1 --shot "$TMP/launcher.ppm" >/dev/null 2>&1
python3 tools/inspect.py stats "$TMP/launcher.ppm" | sed 's/^/  /'

echo "== every game is deterministic for a given seed =="
for g in drop capsule runner; do
  "$BIN" --game "$g" --seed 7 --frames 600 --shot "$TMP/$g.a.ppm" --shot-at 599 >/dev/null 2>&1
  "$BIN" --game "$g" --seed 7 --frames 600 --shot "$TMP/$g.b.ppm" --shot-at 599 >/dev/null 2>&1
  cmp -s "$TMP/$g.a.ppm" "$TMP/$g.b.ppm" || fail "$g is not deterministic"
  echo "  $g deterministic"
done

echo "== frame fingerprints (must match across platforms) =="
# macOS has no sha256sum, only shasum. Getting this wrong silently printed
# empty hashes on macOS and made the cross-platform claim meaningless.
hash_of() {
  if command -v sha256sum >/dev/null 2>&1; then
    sha256sum "$1" | cut -c1-16
  else
    shasum -a 256 "$1" | cut -c1-16
  fi
}
for g in drop capsule runner; do
  "$BIN" --game "$g" --demo --seed 42 --frames 1400 --shot "$TMP/$g.ppm" --shot-at 1399 >/dev/null 2>&1
  printf "  %-8s %s\n" "$g" "$(hash_of "$TMP/$g.ppm")"
done

echo "== the music engine produces sound =="
"$BIN" --audio-selftest || fail "the music sequencer produced silence"
echo

echo "== launch screen labels fit their tiles =="
"$BIN" --selfcheck >/dev/null || fail "a launch-screen label overflows its container"
echo "  all labels fit"
"$BIN" --frames 1 --shot "$TMP/launcher.ppm" >/dev/null 2>&1
python3 tools/inspect.py layout "$TMP/launcher.ppm" >/dev/null \
  || fail "launch-screen text bleeds into the gutters"
echo "  rendered layout is clean"

echo "== one- and two-player modes both work =="
for g in drop capsule runner; do
  "$BIN" --game "$g" --players 1 --seed 5 --frames 300 --shot "$TMP/$g.1p.ppm" --shot-at 299 >/dev/null 2>&1
  "$BIN" --game "$g" --players 2 --seed 5 --frames 300 --shot "$TMP/$g.2p.ppm" --shot-at 299 >/dev/null 2>&1
  cmp -s "$TMP/$g.1p.ppm" "$TMP/$g.2p.ppm" && fail "$g renders identically in 1P and 2P"
  echo "  $g differs between 1P and 2P"
done

# Note: capture the output first, then grep it. Piping straight into `grep -q`
# lets grep exit on the first match, which SIGPIPEs the game and — under
# pipefail — fails the whole pipeline even though the check succeeded.
# These checks ask whether the GAME LOGIC can reach a state — not whether the
# demo AI is strong. A greedy bot tops out on some seeds, so try a few.
echo "== BRICK RUNNER: mushrooms, growing, and breaking bricks =="

grow=$("$BIN" --game runner --players 1 --seed 42 --frames 240 \
       --script "1-95:right,68-76:a" --debug 220 2>&1 | tail -1)
case "$grow" in
  *"big=1"*) echo "  a mushroom block pops a mushroom, and it grows the player" ;;
  *) fail "no mushroom growth: $grow" ;;
esac

# Count bricks rather than hard-coding a number: the level design changes and a
# literal count would need editing every time.
n_bricks() { echo "$1" | grep -o 'brick=[0-9]*' | head -1 | cut -d= -f2; }
base_n=$(n_bricks "$grow")

big=$("$BIN" --game runner --players 1 --seed 42 --frames 260 \
      --script "1-95:right,68-76:a,200-212:a" --debug 240 2>&1 | tail -1)
big_n=$(n_bricks "$big")
case "$big" in
  *"big=1"*) : ;;
  *) fail "the player was not grown for the brick test: $big" ;;
esac
[ "$big_n" = "$((base_n - 1))" ] \
  || fail "a grown player broke $((base_n - big_n)) bricks, expected exactly 1: $big"
echo "  a grown player breaks a brick ($base_n -> $big_n)"

small=$("$BIN" --game runner --players 1 --seed 42 --frames 135 \
        --script "1-95:right,90-100:a" --debug 130 2>&1 | tail -1)
small_n=$(n_bricks "$small")
case "$small" in
  *"big=0"*) : ;;
  *) fail "the player was not small for the brick test: $small" ;;
esac
[ "$small_n" = "$base_n" ] \
  || fail "a SMALL player changed the bricks ($base_n -> $small_n): $small"
echo "  a small player only bumps a brick ($small_n unchanged)"

shrink=$("$BIN" --game runner --players 1 --seed 42 --frames 460 \
         --script "1-95:right,68-76:a,200-212:a,305-460:right,350-366:a" \
         --debug 440 2>&1 | tail -1)
case "$shrink" in
  *"lives=3"*"big=0"*) echo "  a hit while grown shrinks instead of killing" ;;
  *) fail "a grown player did not shrink on being hit: $shrink" ;;
esac

echo "== pipes have rims and actually work =="
# Standing on a pipe, DOWN must warp to its partner (pipe 2, world x=1536 ->
# x=1538 after the spawn offset). We try three different frames for the press:
# on_ground used to be true only one frame in three while standing still, so
# two of these three would silently do nothing.
pipe_ok=0
for off in 0 1 2; do
  line=$("$BIN" --game runner --players 1 --seed 42 --frames 400 \
         --script "1-296:right,284-296:a,$((330+off))-$((340+off)):down" \
         --debug 396 2>&1 | tail -1)
  case "$line" in
    *"x=1538"*) pipe_ok=$((pipe_ok + 1)) ;;
  esac
done
[ "$pipe_ok" = "3" ] || fail "a DOWN press on a pipe only worked $pipe_ok of 3 times"
echo "  DOWN on a pipe warps to its partner, on any frame the press lands"

echo "== BRICK RUNNER: no level contains an impassable wall =="
# A wall is impassable if it is stacked on the ground and taller than the 61px
# jump, or if it is a ceiling leaving under 16px of headroom. Level 3 shipped
# with a brick sitting on a 3-high pipe: a 64px wall, and the player was stuck
# against it forever.
for L in 1 2 3 4 5 6 7 8 9; do
  line=$("$BIN" --game runner --level $L --seed 42 --frames 2 --debug 1 2>&1 | tail -1)
  b=$(echo "$line" | grep -o 'blocked=[0-9]*' | cut -d= -f2)
  [ "$b" = "0" ] || fail "level $L has $b column(s) no player can pass"
  o=$(echo "$line" | grep -o 'opipe=[0-9]*' | cut -d= -f2)
  [ "$o" = "0" ] || fail "level $L has $o solid tile(s) sitting on a pipe"
  e=$(echo "$line" | grep -o 'epipe=[0-9]*' | cut -d= -f2)
  [ "$e" = "0" ] || fail "level $L has $e enemy(s) stuck on a pipe"
  echo "  level $L: columns passable, pipes clean"
done

echo "== BRICK RUNNER: nine levels, and the flag moves you on =="
ok=0
for s in 42 7 1 123; do
  out="$("$BIN" --game runner --demo --seed "$s" --frames 3000 --debug 100 2>&1 || true)"
  if grep -q "lvl=2" <<<"$out"; then ok=1; echo "  cleared level 1 and moved on (seed $s)"; break; fi
done
[ "$ok" = 1 ] || fail "the platformer never cleared its first level"

echo "== BRICK RUNNER: the boss can be beaten =="
ok=0
for s in 42 7 1; do
  out="$("$BIN" --game runner --level 9 --demo --seed "$s" --frames 20000 --debug 500 2>&1 || true)"
  if grep -q "won=1" <<<"$out"; then ok=1; echo "  beat the boss and finished the game (seed $s)"; break; fi
done
[ "$ok" = 1 ] || fail "the boss could not be beaten on any seed"

echo "== BRICK RUNNER: self-play can finish all nine worlds =="
ok=0
for s in 42 7 1; do
  out="$("$BIN" --game runner --demo --seed "$s" --frames 150000 --debug 2000 2>&1 || true)"
  if grep -q "won=1" <<<"$out"; then ok=1; echo "  full run reached the final clear (seed $s)"; break; fi
done
[ "$ok" = 1 ] || fail "the self-play AI never finished the nine-world run"

echo "== DROP ZONE can clear lines =="
ok=0
for s in 42 7 1; do
  out="$("$BIN" --game drop --demo --seed "$s" --frames 9000 --debug 1000 2>&1 || true)"
  if grep -qE "ln=[1-9]" <<<"$out"; then ok=1; echo "  lines cleared (seed $s)"; break; fi
done
[ "$ok" = 1 ] || fail "no line was ever cleared"

echo "== CAPSULE CLASH can clear viruses =="
ok=0
for s in 999 1 123 42; do
  out="$("$BIN" --game capsule --demo --seed "$s" --frames 9000 --debug 1000 2>&1 || true)"
  if grep -qE "viruses=[0-7]" <<<"$out"; then ok=1; echo "  viruses cleared (seed $s)"; break; fi
done
[ "$ok" = 1 ] || fail "no virus was ever cleared"

echo
echo "ALL CHECKS PASSED"
