# Retro 4K

Three games and a launcher, written from scratch in C11 on SDL2.

No ROMs, no emulation, no third-party game code. The engine, the sprites, the
levels, the music and the sound effects are all in this repository, and the
games are original work that plays like the classics they are modelled on
rather than copies of them.

```
  RETRO 4K
  ┌──────────────┐ ┌──────────────┐ ┌──────────────┐
  │  DROP ZONE   │ │CAPSULE CLASH │ │ BRICK RUNNER │
  │falling blocks│ │match viruses │ │run and jump  │
  └──────────────┘ └──────────────┘ └──────────────┘
```

## The games

| | id | players | what it is |
|---|---|---|---|
| **DROP ZONE** | `drop` | 1 or 2 | Falling blocks, 10x20 well, seven pieces, four rotations, line clears, speed ramp. Two wells side by side. |
| **CAPSULE CLASH** | `capsule` | 1 or 2 | Two-tone capsules drop into a bottle. Four or more of one colour in a line clears, and viruses count toward the run. Chains score more. Two bottles head to head. |
| **BRICK RUNNER** | `runner` | 1 or 2 | Side-scrolling platformer: acceleration, friction, variable-height jumps, coyote time, stompable enemies, coins, question blocks, pits, a flagpole. Punch bricks from below to break them once you are grown, grab a mushroom to grow, and take a hit while grown and you shrink rather than die. Two players take turns. |

Each game has an original chiptune theme around ten seconds long, in **two
sections**: it opens calm and moves to a busier arrangement as the game heats
up — a taller stack, a higher level, an enemy closing in — then settles back
when you are safe. Matches in CAPSULE CLASH flash, shrink and fade out rather
than vanishing.

## Controls

| | Player 1 | Player 2 |
|---|---|---|
| Move / choose | arrows or WASD | IJKL |
| A (jump / rotate) | `X` or `K` | `N` |
| B (rotate / back) | `Z` or `J` | `M` |
| Start | `Enter` or `1` | `U` |
| Select | `RShift` or `2` | `Y` |

Any SDL-compatible **gamepad works**: d-pad or left stick to move, A/B to act,
Start/Select. Two controllers give two players.

On the launch screen: d-pad picks a game, up/down moves to the **players** row
(1 or 2), `A` starts, `SELECT` opens **options**.

Options — `SELECT` on the launch screen, `START` in a game — cover resume,
scanlines, fullscreen, music on/off, music volume, sound volume and quit. That
is the whole controller route, so fullscreen and scanlines need no keyboard.

`Esc` back to the launcher (quit from the launcher), `F11` fullscreen,
`F3` scanlines.

## Cross-platform

| platform | build | output |
|---|---|---|
| Linux x86_64 | native, `libsdl2-dev` | `build/retro4k` |
| Windows x86_64 | cross-compiled with mingw-w64 | `build-win/retro4k.exe` + `SDL2.dll` |
| macOS (Apple Silicon & Intel) | native on a Mac; SDL2 is built from source and linked statically | `Retro 4K.app` |

All three build from the same sources with no `#ifdef` in the game code. CI
builds and verifies every platform on each push.

## Why it looks right on a 4K TV

Everything is drawn into a fixed **320x240** pixel buffer and then scaled to the
window by the **largest whole-number factor that fits** — 9x on a 3840x2160
panel, giving a 2880x2160 image with square pixels and no blur, letterboxed on
a black background. Never a fractional scale, never bilinear filtering.

`F11` goes fullscreen; `F3` toggles scanlines for the CRT look.

## Build

```bash
./scripts/build-linux.sh      # build + verify
./scripts/build-windows.sh    # cross-build + smoke test under wine
./scripts/build-macos.sh      # build, make Retro 4K.app, verify
```

## What the tests actually prove

`scripts/verify.sh` runs the games headlessly (SDL's dummy video driver) and
checks real behaviour, not just that the code compiles:

- the launcher renders, with real distinct colours in the frame;
- each game is **deterministic** for a given `--seed` (two runs, byte-identical frames);
- the **music engine produces sound** — a second is rendered through the real
  audio callback and silence fails the run;
- **no launch-screen label overflows** — checked as arithmetic (`--selfcheck`)
  and by measuring the rendered frame for text in the gutters between tiles;
- every game behaves differently in **1P and 2P**;
- **BRICK RUNNER**'s power-ups work: a mushroom block really pops a mushroom
  that really grows you, a grown player really breaks a brick, a small one
  really does not, and a hit while grown really does shrink you instead of
  taking a life;
- **BRICK RUNNER** can be played to the flag — a demo AI runs the whole level;
- **DROP ZONE** actually clears lines (and levels up);
- **CAPSULE CLASH** actually clears viruses;
- and it prints a **frame fingerprint** per game. Those hashes are identical on
  Linux, Windows and macOS, which is what proves the three platforms agree
  pixel for pixel.

On macOS the build additionally runs `tools/verify-macho.py`, which parses the
Mach-O load commands and **fails if any dependency is not a system library or
inside the bundle**. A valid signature and a correct architecture tell you
nothing about whether the binary can find its libraries on someone else's Mac.

Test hooks in the engine: `--game <id>`, `--frames N`, `--shot out.ppm`,
`--shot-dir d --shot-every N`, `--seed N`, `--script "30-90:right,120:a"`,
`--demo` (attract mode: the game plays itself), `--debug N` (one line of game
state every N frames), `--list-games`.

`tools/inspect.py` reads the PPM frames: `ascii`, `diff`, `stats`, `colors`.

## Layout

```
src/r4k.h          engine API: canvas, input, game interface
src/engine.c       SDL2 host: window, integer scaling, gamepad, main loop, tests
src/canvas.c       pixel buffer, primitives, built-in 5x7 font
src/audio.c        square-wave synth — every sound is generated, no audio files
src/launcher.c     the front screen, with procedurally drawn previews
src/games/drop.c   DROP ZONE
src/games/capsule.c CAPSULE CLASH
src/games/runner.c BRICK RUNNER
tools/inspect.py       reads the PPM frames: ascii, diff, stats, colors
tools/verify-macho.py  audits a Mach-O's load commands for portability
scripts/make-icon-icns.py  draws assets/Retro4K.icns from code
```

Adding a game means writing one file that fills in an `R4KGame` struct and
adding it to `src/main.c`. It gets the launcher, controller support, scaling
and the test harness for free.

## Notes

- The demo AI (`--demo`) is a simple greedy bot. It is good enough to prove the
  games work and to serve as an attract mode, but a human plays much better.
- No external *game* assets: the font is a bitmap table, the sprites are drawn
  from primitives, and the audio is synthesised at runtime. The app icon is also
  generated from code (`scripts/make-icon-icns.py`); the resulting `.icns` is
  committed so a Mac build needs no Python.
- The macOS build links **SDL2 statically**. Linking Homebrew's dylib produced
  an `.app` that died in dyld on any Mac without that exact Homebrew path, which
  is why `tools/verify-macho.py` now audits the load commands and fails the
  build on any non-system dependency.

## Licence

MIT for everything in this repository.
