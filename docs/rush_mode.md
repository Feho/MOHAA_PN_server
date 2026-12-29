# Rush mode: design and module contract

`m5l3`, `m1l2b` and `m3l3`: Allies attack, Axis defend, three sectors with two objectives each.
The maps play normal ticket Team-Match unless cvar `g_rush` is `1`.

Needs our `game.so` with `startteamrespawn` and `#walkable` brush models in the
navigation mesh (without them: no reinforcements after 0 tickets, bots cannot cross the bridge).

The engine also cuts the navigation mesh along brush entities (the houses of the south
bank and their added walls), so bots walk around them. Sector 3 defenders used to be
stuck there: bots-only balance figures measured before that change no longer hold.

m5l3:

| Sector | A | B |
| --- | --- | --- |
| 1. Town | Supply Depot | King Tiger |
| 2. Bridgehead | Tower (collapses) | House |
| 3. South bank | Detonator | Flak 88 |

m1l2b, whose objectives are the tanks, truck and munitions of the map itself:

| Sector | A | B |
| --- | --- | --- |
| 1. Depot road | Tiger | Supply Truck |
| 2. Munitions hall | Tiger | Munitions Cache |
| 3. Workshop | Panzer IV | Tiger Hull |

m3l3, whose objectives are the vehicles and a rocket launcher of the map itself, plus three ammunition props:

| Sector | A | B |
| --- | --- | --- |
| 1. Village | Half-track | Munitions Cache |
| 2. Farm | Tiger | Shell Stockpile |
| 3. Church | Church Munitions | Nebelwerfer |

On m3l3, Rush has no moving front line, no air raid on the half-track, and the half-track does not
fire. The walls of the farm are breached from the start, as in normal mode: bots do not see the
intact ones. Half of the attackers of sector 2 spawn in the farmyard, because the only way in from
the street is the door of the farmhouse. The rocket battery is not used: it is too open, and about 13,000 units
on foot from the farm. One of its launchers stands behind the church instead. The church has a
single door, to the west: half of the attackers of sector 3 spawn in its north aisle, otherwise
the whole fight stays in front of that door. From sector 3 on,
nobody spawns near a squad leader who is still at the farm (`level.squad_spawn_center`): the
defenders would otherwise keep coming back there. Living players are never moved.

## Rules

- Attackers have finite tickets (`rush_tickets`), plus `rush_reinforce` per sector taken,
  which also reopens their respawns if they had reached 0. Defenders respawn without limit.
- Any attacker can arm: no bomb pickup. Hold USE 5 s to arm, 6 s to defuse, 45 s fuse.
- Both objectives may be armed at the same time.
- When both have exploded, the next sector opens after 18 s. Attackers win after the last one.
- Defenders win when attackers have 0 tickets, none alive, and no bomb is live; or after
  15 minutes for the whole round (`rush_round_limit`) with no bomb live. On m5l3 the Germans then blow the bridge.

## Cvars

`g_rush` (0), `rush_tickets` (120), `rush_reinforce` (60), `rush_round_limit` (15, minutes),
`rush_arm_time` (5), `rush_defuse_time` (6),
`rush_fuse_time` (45), `xp_rush_arm` (100), `xp_rush_defuse` (150), `xp_rush_destroy` (200).
Every reader must supply the default when the cvar is empty. They stay commented out in
`server.cfg`: a value there would override `+set` on the command line.

## Files and owners

| File | Responsibility |
| --- | --- |
| `global/feho/rush.scr` | Mode gate, state, sector start, win conditions, announcements, HUD |
| `global/feho/rush_objective.scr` | Objective entity, arm/defuse/explode, sounds, marker, XP |
| `global/feho/rush_presets/<map>.scr` | Map data (`main`, `end 1`), spawns per sector, final destruction |
| `global/feho/rush_ending.scr` | Camera and effects for the end of a round |
| `global/feho/rush_respawn.scr` | The one call that needs our engine build |
| `global/feho/rush_bots.scr` | Bot orders through `level bot_setobjective` |
| `global/feho/tickets.scr` | Small backward-compatible hooks |

## Shared state (`level.`)

- `rush_active`: 1 as soon as the mode is selected, set before `prespawn`, otherwise NIL.
- `rush_phase`: `"setup"`, `"live"`, `"transition"` (between sectors), `"over"`. Loops stop on `"over"`.
- `rush_attackers` / `rush_defenders`: `"allies"` / `"axis"`.
- `rush_sector`, `rush_sector_count`, `rush_sector_name[n]`.
- `rush_sector_hook` (called with the sector number at setup) and `rush_defended_hook`:
  unquoted script labels set by the preset. Quoted strings do not work with `waitthread`.
- `rush_obj_count`, `rush_obj[1..n]`: objective entities of the current sector.
- `tickets_infinite_team`: team whose tickets never drain. NIL outside Rush.
- `tickets_start_override`: attacker starting tickets. NIL outside Rush.
- `planting_team`: set to the attackers by rush.scr; without it the engine clock ignores live bombs.
- `bombs_planted`: engine counter. ++ on arm, -- on defuse and after explosion.

## Preset format

`level.rush_def_count` and `level.rush_def[n][key]`, keys: `sector`, `id` ("A"/"B"),
`label` (English, shown to players, 15 characters at most to fit the TAB scoreboard), `angles` (yaw),
`stand` (floor point where a player arms or defuses), `look` (point to aim at),
`cover1`, `cover2` (floor points near the objective for guards and escorts), `radius`, `damage`,
and optionally `model` and `origin` (prop to spawn, on the floor; without them the scenery of the
map is the objective), `exploder` and `exploder2` (map `#set`s to blow up), `wreck` (targetname to
remove) and `destroyed_hook` (unquoted script label, threaded when the objective explodes).

`look` must stay clear of the prop: if the prop hides it from `stand`, nobody can arm it.

The navigation mesh ignores vehicles: put `stand` where bots arrive in a straight line without
crossing the hull, and on the side that hides the planter from the defenders.

When a sector opens, `rush_bots.scr::move_to_sector` sends the bots still alive to it with
`bot_movenear`. That order beats their combat AI until they are within 1000 units of the objective.

`rush_bots.scr` gives each job to the nearest bot in a straight line. Next to an outer wall, that
is often a bot on the wrong side of it: keep `stand` away from such walls.

Attacker bots escort a live bomb until 7 s before it explodes, then run out of its radius by the
way they came. `bot_stuck.scr` leaves alone a bot that stands at the post of its current order.

Two things on m5l3 exist only for the paths of bots. Bots stay off low ground under a trigger named
`minefield` (`maps/m5l3.scr`): it covers the river and the south, never the low Allied spawns in the
north-east. The hidden box under the Flak 88 (`spawn_flak`) makes them walk around the gun; an
obstacle counts only if it is at least 100 units from its centre to a corner.

## Scene tour

`scene_tour.scr` shows views of the current sector to players who connect and, with `scene_death`,
to dead players. They are the entries of `level.scene_view` whose `sector` matches, in
`scene_presets/<map>.scr`. Only m5l3 has any. The connection text names the objectives from
`level.rush_def`.

## Ending scene

A preset can set `level.rush_defended_hook` and `level.rush_conquered_hook` (unquoted script labels).
`end_rush` calls the one of the winning side before it closes the round, which it does when the hook
returns. `rush_ending.scr` has the helpers: `show_all` films it for every player if `scene_ending` is `1`,
`blast`, `fire` and `fly_by` are effects without damage. Only m5l3 has endings, about 9 s long.

- `show_all` needs our `game.so`: the last argument of `startscenecamera` makes it take over living
  players too, who then can't act nor be hurt. The last view stays behind the scores.
- `level.rush_blast_delay`, set by the hook, holds the blast of the last objective until the view is there.
- The hook of the defenders runs when time is up: `end_rush` then gives the engine clock one more minute.

## Scoreboard

`update_scoreboard` in `rush.scr` writes the current sector and its objectives into the
`g_obj_alliedtext1-3` / `g_obj_axistext1-3` cvars, over the texts of the map script.

## Objective entity fields (written only by rush_objective.scr)

`id`, `label`, `trigger` (trigger_use entity), `stand`, `look`, `cover1`, `cover2`,
`live` (0/1), `exploded` (0/1), `explode_at` (level.time), `user` (player holding USE or NIL).

## Calls between modules

- `waitthread global/feho/rush_objective.scr::spawn_objective <n>` returns the entity.
- rush_objective threads these when they happen:
  `global/feho/rush.scr::on_armed <obj> <player>`, `::on_defused <obj> <player>`,
  `::on_exploded <obj> <planter>`. The player can be NULL if they left.
- `thread global/feho/rush_bots.scr::main` is started by rush.scr when phase becomes `"live"`.

## Log lines (used by tests)

`[rush] live sector=1 tickets=120`, `[rush] armed A by=<entnum> bot=<0|1> t=<time>`,
`[rush] defused A ...`, `[rush] exploded A t=<time>`, `[rush] over winner=<team> reason=<objectives|tickets|time>`.

## Spawn points

The engine lists spawn points once, at prespawn. Points created later are ignored and the
team falls back to `info_player_start`, so `add_spawns` runs from the map script and
sectors only enable or disable points.

## Invariant

An exploded objective entity stays in place with `exploded = 1`, set before `on_exploded`
is threaded. Removing it would make the attackers' win undetectable.
