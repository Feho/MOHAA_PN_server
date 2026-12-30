# Test bench

Plays bot-only rounds, compares two versions of the scripts or of the engine, and films a real
client. Everything runs in `~/.cache/mohaa-bench` (`BENCH_DIR`), on 127.0.0.1, without GameSpy: it
never touches the production home. Works in a cloud session: no screen, sound or graphics card.

## What it needs

- `Pak0.pk3` to `Pak5.pk3` of the game. They are commercial files: **never commit them**. The bench
  looks in `MOHAA_PAKS`, then in the files attached to a Claude session, `main/` and `~/dev/main`.
- For `film` only: the openmohaa checkout (`OPENMOHAA_DIR`, by default next to this repository) and
  `apt-get install -y libsdl2-dev libopenal-dev libcurl4-openssl-dev xvfb ffmpeg cmake ninja-build`.
  The client is built once. To build it again after an engine change, delete
  `~/.cache/mohaa-bench/client-build`.

## Compare a change

```bash
just bench m5l3 --rounds 10 --rev HEAD --label old
just bench m5l3 --rounds 10 --label new
just bench-compare m5l3 old new
```

`--rev` takes the scripts and `game.so` of a commit, otherwise those of the checkout. A new engine
build goes in with `--game-so ../openmohaa/.cmake/Release/game.so`. A 15 min round takes about
3 min at the default timescale of 5, and three run at once on 4 cores. More rounds with the same
label are added to the group.

Other options: `--sector 3` opens a Rush sector at once, `--set cvar=value`, `--no-rush`, `--secs`.
The logs stay in `~/.cache/mohaa-bench/logs/<label>`. `recorder.scr` writes in them, each second,
where every player is. Without Rush, `bench-compare` only gives the stuck bots and script errors.

## Film

```bash
just film m5l3 --secs 120 --sector 3 --out /tmp/film.mkv
```

A spectator joins and follows another player every 12 s. It runs in real time, and the first 25 s
or so are the loading screen. Keep the machine free of other rounds meanwhile.

## Traps

- **Always play the control group again**, on the same bench and at the same load. An older group
  is not a reference.
- **Few rounds prove nothing.** The number of bombs varies a lot from one round to the next: play
  at least 10 per version, and mind the standard error that `bench-compare` prints.
- **Test the whole round, not only the sector you changed.** A fix for sector 3 of m5l3 once
  trapped the attackers at their spawns in sector 1.
- The bench must have every folder of `main/` that the server reads. An
  earlier version lacked the squad settings, and showed a difference in sector 3 of m5l3 that this
  one does not. The cause was not isolated.
- What follows `[rush] over` in a log belongs to the next map. `bench.py` stops reading there.
- `--sector` leaves the attackers at their first spawns, so their first minutes are not normal.
- Bots are not players: they show paths, blockages and script errors, not the balance of a map.
- Film in 1920x1080. At 1024x768 the HUD panels overlap, which players do not see.
- As a spectator, `+use` changes player. `+attack` opens the team menu again.
- `+set` on the command line loses to `server.cfg`, so the bench writes its own config.
- A `println` with a `NIL` variable is a script error: give it a default first.
- The recorder hooks into `main:` of `main/maps/<map>.scr`, so the map needs a script there.

## Look at a map file

`just bspview` renders a view of a `.bsp`, finds holes in the scenery and checks camera paths. The
usage is at the top of `bspview.cpp`. Unzip the map from its pak first.
