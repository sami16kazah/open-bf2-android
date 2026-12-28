# Bots on the whole 64-player maps

Battlefield 2's bots walk and drive on navigation files that DICE made with its editor: `AIPathFinding/Infantry.qtr` and
`Vehicle.qtr` (a mesh of polygons in a quad-tree) with a `.clb` each (the same mesh in larger pieces, for long routes).
Most levels ship them for the 16-player area only. On a 32 or 64-player layout the bots outside that area stand still
([issue 5](https://github.com/sami16kazah/open-bf2-android/issues/5)).

The port makes the missing navigation itself, on the player's device and from the player's own copy, when such a layout is
loaded. The files have the game's own format, so the bots and their route finding are unchanged. Nothing made from game
files is part of this repository or of the APK.

**State: new. The maker is checked on the map files (below); no match has been played with it yet, on a PC or a phone.**

## What happens when a level loads

`NavMeshMaker::levelLoaded` (engine, `AI/AIDLL/AI/AIPathFinding/NavMesh/NavMeshMaker.cpp`) runs once the level's objects
stand, before the bots' strategic areas start:

1. It counts how many start points of the layout are on the loaded navigation: flags and spawn points for soldiers, vehicle
   spawners for vehicles. With 85 % or more the level's own navigation stays: every 16-player layout, and
   community map packs that bring files for the whole map.
2. Otherwise it describes the level (`BFObjectEnvironment::surveyForNavigation`, `BFNavigationSurvey.cpp`): the ground's
   heights, the water, the collision meshes of everything that stands there, bridges and gates that can be destroyed, and the
   combat areas. Soldiers get the meshes that stop soldiers, vehicles those that stop vehicles.
3. `navmesh/NavBuilder.cpp` makes the mesh and the route graph. If the result knows fewer start points than the level's own,
   the level's stays.
4. The result is kept in the app's data folder, `Navigation/<mod>/<level>-<mode>-<size>-<Infantry|Vehicle>.nav`, with a
   number computed from everything it was made of. The next time it is loaded; when the map or this code changes, it is
   made again. The files can be deleted at any time.
5. The places the bots are sent to (`setOrderPosition`) that are not on the mesh, such as the foot of a flag pole, move to the
   nearest point of it, up to 60 m away.

The log has a `[NavMesh]` line for each step. On a PC, `BF2_NAVMESH=off` leaves the level's navigation alone and
`BF2_NAVMESH=make` always makes one.

The original Kubra Dam, Highway Tampa and Wake Island 2007 get no bots this way: they lack more than the mesh. Community map
packs bring all of it (`AI/AI.ai`, `AIPathFinding/`, areas and bot layers), and with those the maps do have bots.

## The bot layers

`MapSizes.java` (and `tools/map_sizes.py`) v13 gives 32 and 64-player singleplayer and co-op the conquest layout of that size,
with strategic areas made from its flags. Up to v12 they repeated the 16-player layout. Layers that came with the level or with
a map pack are kept.

## NavBuilder

It uses the first half of [Recast](https://github.com/recastnavigation/recastnavigation) (`navmesh/recast`) and does the rest
itself, on several threads:

- The level is cut into squares of 64 x 64 cells. A cell is 25 cm for soldiers and 40 cm for vehicles, and twice that on squares
  without any object. Recast finds the free ground of a square, takes away what is too steep, too low or too close to a wall, and
  turns the rest into polygons.
- Too steep for soldiers is the level's own limit on the ground (`aiPathfinding.map.maxSlope`, 30 to 43 degrees), and 46 degrees on
  objects: stairs are steeper than the limit on many maps, and the original's makers added them by hand (the way down from the
  flight deck of the carrier on Dalian Plant is one of 44 degrees).
- Triangles of the game's meshes go round the other way than Recast expects; they are turned.
- Polygons are split until they follow the ground (within 55 cm for soldiers, 60 cm for vehicles), and polygons at the seam of two
  squares share their corners exactly: the engine's route finder walks from edge to edge.
- Deep water is a material of its own: soldiers swim there, boats and swimming cars use it, tanks stay out. For vehicles it
  starts at 1 m, as in the hand-made meshes of the original, so tanks use the fords.
- Bridges and gates that can be destroyed get polygons of their own, which the engine switches on and off.
- Only ground connected to a start point is kept, so no roofs and no hills outside.
- The route graph: pieces of at most 40 polygons, the gates between them, and the cost of each way through a piece for each kind of
  vehicle that the level lists.
- The quad-tree and both files, in the engine's records.

## Checks without the game

`navmesh/test/survey.py` reads a level from a Battlefield 2 folder and writes a rough stand-in for the engine's survey (no
destructible parts, no rivers made of objects); `navmesh/test/navtest.cpp` runs the builder on it:

```bash
cd navmesh/test && mkdir -p build && g++ -std=c++14 -O2 -I../recast/Include -o build/navtest navtest.cpp ../NavBuilder.cpp ../recast/Source/*.cpp -lpthread
```

The table is from a check that needs the game's own files: the engine's AI library, linked to a small program, loads each map's
64-player layout (Great Wall: 32), and its route finder is asked for up to 300 ways between two start points or flags. Counted are the ways
that lead to the goal; "hand-made" are navigation files for the whole maps that people made by hand. Tanks and cars also start
on ships and islands, so not every way can exist. A few ways more or less from run to run are normal.

| Map | Soldiers: ours | hand-made | Tanks: ours | hand-made | Armed cars: ours | hand-made |
| --- | --- | --- | --- | --- | --- | --- |
| Dalian Plant | 276 of 288 | 265 of 288 | 141 of 288 | 135 of 288 | 169 of 288 | 171 of 288 |
| Daqing Oilfields | 283 of 292 | 278 of 292 | 254 of 287 | 236 of 287 | 230 of 287 | 236 of 287 |
| Dragon Valley | 269 of 290 | 279 of 290 | 223 of 289 | 206 of 289 | 214 of 289 | 204 of 289 |
| FuShe Pass | 287 of 290 | 286 of 290 | 244 of 296 | 201 of 296 | 236 of 296 | 244 of 296 |
| Great Wall | 268 of 278 | none | 247 of 287 | none | 235 of 287 | none |
| Gulf of Oman | 181 of 289 | 196 of 289 | 167 of 284 | 161 of 284 | 177 of 284 | 176 of 284 |
| Operation Harvest | 290 of 290 | 290 of 290 | 275 of 280 | 270 of 280 | 270 of 280 | 271 of 280 |
| Operation Road Rage | 282 of 283 | 282 of 283 | 273 of 290 | 277 of 290 | 260 of 290 | 276 of 290 |
| Operation Clean Sweep | 284 of 293 | 282 of 293 | 175 of 291 | 164 of 291 | 265 of 291 | 248 of 291 |
| Road to Jalalabad | 265 of 284 | 265 of 284 | 211 of 289 | 175 of 289 | 205 of 289 | 179 of 289 |
| Sharqi Peninsula | 285 of 289 | 275 of 289 | 213 of 288 | 200 of 288 | 197 of 288 | 210 of 288 |
| Songhua Stalemate | 280 of 284 | 284 of 284 | 201 of 289 | 174 of 289 | 226 of 289 | 219 of 289 |
| Strike at Karkand | 286 of 286 | 265 of 286 | 248 of 289 | 242 of 289 | 239 of 289 | 238 of 289 |
| Zatar Wetlands | 206 of 297 | 274 of 297 | 187 of 291 | 160 of 291 | 197 of 291 | 181 of 291 |
| **All but Great Wall** | 3474 of 3755 | 3521 of 3755 | 2812 of 3751 | 2601 of 3751 | 2885 of 3751 | 2853 of 3751 |

Known limits:

- **Ships.** The flight deck of the ship at Zatar Wetlands has no walkable way down in the game's own model: its stairs end under the closed deck.
  The hand-made mesh leads the soldiers over the edge. This one does not, so soldiers who start there reach the shore only in a
  vehicle. Two start points on Dragon Valley are cut off as well.
- Not tried in a match yet: only the checks above.

## Credits

Recast by Mikko Mononen and contributors (zlib licence, `navmesh/recast/License.txt`), in the copy with two small fixes from
[Ryan1490's OpenBF2 fork](https://github.com/Ryan1490/OpenBF2). That fork also makes navigation with Recast and was the
proof that it works in this engine; its bot logic is not used here.
