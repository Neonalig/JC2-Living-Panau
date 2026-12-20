# Living Panau

![Living Panau](artwork/cover.png)

[Installation and testing](INSTALL.md)

More pedestrians, road traffic, parked vehicles, boats and aircraft. Density follows the surroundings, the climate, the clock, the weather and heat. A wider spawn ring and prewarm fill an area before you arrive by plane, grapple or parachute. Road vehicles and pedestrians spawn out of view, and traffic you just saw stays when you turn away.

The mod scales the worldsim and spawnsettings values JC2 has already loaded. It works on top of any deployed `worldsim.bin` and `spawnsettings.bin`, including Enhanced Edition Better Traffic, Improved AI and Cut Content World's airport crew. No game file is replaced.

## Settings

| Setting | Effect |
| --- | --- |
| Preset | Stock, Lively (default), Busy or Custom. |
| Population | Pedestrians, up to 45. |
| Traffic | Moving road vehicles, up to 32. |
| Air and Sea Traffic | Boats up to 10, aircraft up to 6. 0 removes them. |
| Parked Vehicles | Parked cars, boats and aircraft, up to 16. 0 removes them. |
| Spawn Distance | Spawn and despawn rings for all categories and parked vehicles. |
| Prewarm | Extra spawn passes for 4 s after moving faster than 72 km/h or jumping 150 m in a frame. Rings grow 35% while fast. |
| Biome Scaling | Density by place and climate. |
| Heat Scaling | Traffic and pedestrians at 50% at heat 1-3 and 30% at heat 4-5, as in JC3. |
| Day Cycle | Density by hour. Replaces the stock 01:00-05:00 night factor. |
| Weather Scaling | Density falls with rain and snow. A full storm runs pedestrians at 30%, road traffic at 50% (40% in snow), boats and aircraft at 30-40%. |
| Hidden Spawn Range | Road vehicles never spawn in view closer than this. 300 m by default, 0 for stock. |
| Hidden Pedestrian Range | Pedestrians never spawn in view closer than this. 150 m by default, 0 for stock. |
| Spawn Behind Cover | A spot in view still spawns when buildings, terrain or other geometry hide it. |
| Pad Helicopters | At a completed military base, a used or destroyed pad attack helicopter respawns when you leave 400 m and return, or reload, if the pad is clear. It belongs to the nearest stronghold's faction. |
| Despawn Bias | At speed, the front despawn range grows 50% and the back range shrinks 40%. |
| Persistence | At low speed, traffic behind you stays as long as traffic ahead. Rings shrink by at most 5% a second. |
| Distant Air and Sea | Boat and aircraft rings 50% wider. |

Percentages apply to the deployed values. Stock with every World option off and both hidden ranges at 0 matches the unmodified game.

| Preset | Population | Traffic | Air and Sea | Parked | Distance |
| --- | --- | --- | --- | --- | --- |
| Stock | 100% | 100% | 100% | 100% | 100% |
| Lively | 175% | 150% | 150% | 200% | 125% |
| Busy | 250% | 200% | 200% | 300% | 150% |

### Day Cycle

Keys between which density is interpolated. Night follows JC4 (60% of the day budget, aircraft 50%).

| Hour | People | Road | Air | Sea | Parked |
| --- | --- | --- | --- | --- | --- |
| 00:00 | 0.6 | 0.6 | 0.5 | 0.6 | 1.25 |
| 04:00 | 0.5 | 0.5 | 0.5 | 0.6 | 1.25 |
| 06:00 | 0.75 | 0.85 | 0.8 | 0.8 | 1.15 |
| 08:00 | 1 | 1.15 | 1 | 1 | 1 |
| 12:00 | 1.15 | 1 | 1 | 1 | 1 |
| 17:00 | 1.1 | 1.15 | 1 | 1 | 1 |
| 20:00 | 0.85 | 0.85 | 0.8 | 0.8 | 1.1 |
| 22:00 | 0.7 | 0.7 | 0.6 | 0.7 | 1.2 |

### Biome Scaling

The nearest settlement sets the place. A downward ray against sea level detects open water. The stock climate map (the one Cut Content World uses for Kenwall paint) gives snow, desert and jungle. Climate applies outside cities and towns.

| Place | Range | People | Road | Air | Sea | Parked |
| --- | --- | --- | --- | --- | --- | --- |
| City | 700 m of a Panau City district | 1.75 | 1.5 | 1 | 1 | 1.75 |
| Town | 350 m of a larger village or commercial site | 1.35 | 1.2 | 1 | 1 | 1.4 |
| Village | 300 m | 1.1 | 0.9 | 1 | 1 | 1 |
| Harbour | 500 m of a seaport or oil rig | 1.2 | 1 | 1 | 1.75 | 1.25 |
| Airport | 800 m | 0.8 | 1 | 2 | 1 | 1.25 |
| Military | 450 m of a base or stronghold | 0.4 | 0.8 | 1.25 | 1 | 0.75 |
| Rural | elsewhere on land | 0.6 | 1 | 1 | 1 | 0.6 |
| Sea | elsewhere on water | 0.25 | 0.1 | 1 | 1.5 | 0.5 |

| Climate | People | Road | Air | Sea | Parked |
| --- | --- | --- | --- | --- | --- |
| Desert | 0.75 | 0.5 | 0.5 | 0.75 | 0.5 |
| Snow | 0.5 | 0.5 | 0.5 | 0.25 | 0.5 |
| Jungle | 1 | 0.75 | 1 | 0.5 | 0.75 |

Settlement positions and sizes come from the JC2MapViewer settlement table (LGPL 2.1) in Panau Map Tools. `tools/settlements.py` regenerates `src/Settlements.inc`. `tools/pad_helicopters.py "<game folder>"` regenerates `src/PadHelicopters.inc` from the game archives. A civilian settlement with 10 or more saved objects counts as a town.

## How JC2 populates Panau

Steam 1.0.0.2 addresses.

- `CSpawnManager` (global at 0x1191918) owns every ambient spawn. `spawnsettings.bin` `max_num_characters` and `max_num_vehicles` land in words at +0x78 and +0x7A. Each spawn checks them against the live character and vehicle lists at +0x264 and +0x274.
- `CWorldSim` sits at `CSpawnManager`+0xA00. The loader at 0x740F50 reads `worldsim.bin`: pedestrian `max_count` at +0xF8, its spawn ring at +0x10C, and three vehicle categories of 0x110 bytes from +0x5E0 in the order lave, seve, arve. Each category has `max_count` at +4, a live count at +0x14 and a ring at +0x70. `parked_vehicles` fills +0x70 and +0x74 (squared distances) and +0x78 (count).
- A ring holds min and max inner and outer spawn ranges, front and back despawn ranges, and `speed_at_max` and `height_at_max`. The rings already widen with player speed and height. The road spawner gathers road segments inside the outer ring, so a wider ring reaches more roads.
- `CWorldSim::Update` (0x584440) runs one vehicle pass (0x7B8290), one pedestrian pass (0x522A70) and one parked pass (0x501330) per frame. A vehicle pass spawns at most one vehicle per spawner. A parked pass tries one category. This frame budget is why a fresh area fills slowly.
- A category's `max_count` covers its moving and parked vehicles. All parked vehicles share one count. In stock data that is 2.
- Pedestrians are also capped at half the free character slots. Regions in the list at 0x11FA0EC can lower the cap locally. The night factor (01:00 to 05:00) scales every `max_count`.

- Government heat is a float at `CHeatSystem` (0x1191710) +0x30. Level N covers (N-1, N]. The world clock at 0x1191154 holds the hour as a float at +0x20. The night window is `CWorldSim`+0x5C to +0x68 and its factor +0x6C.
- `CRoadSpawner::Spawn` (0x79A200) picks a random road point through 0x62D310 (called at 0x79A52B), then rejects points outside the spawn ring. Boats and aircraft pick random points in their rings.
- The pedestrian pass places a pedestrian at a smart object (0x5EC0D0), a local spawn area (0x6A30A0) or a fallback point (0x71E580). All three then go through one position check (0x51FC00, called at 0x522E31) that drops the spawn when it returns true.
- Weather: the world at [0x1191C48] holds the environment at +0x2C, its weather object at +0x4CC and precipitation at +0x204. Intensity is at +0x48 and the snow share at +0x50; 0xA40080 returns rain as intensity x (1 - share) and snow as intensity x share. The renderer scales intensity by 15, which fits a 0-1 range.
- Ring loader 0x774380 names the eight ring values `min_inner_spawn_range`, `max_inner_spawn_range`, `min_outer_spawn_range`, `max_outer_spawn_range`, `front_despawn_range`, `back_despawn_range`, `speed_at_max` and `height_at_max`. Each frame 0x5F08E0 (from 0x74B040) derives circles from them: a no-spawn inner circle around the camera (+0x24, radius +0x30), an outer spawn circle pushed forward with speed (+0x34, radius +0x40), and a despawn circle (+0x44, radius +0x50). The despawn circle reaches `front_despawn_range` ahead of the camera and `back_despawn_range` behind it along the camera's forward axis, then grows to the smallest circle that also holds the outer spawn circle. Front and back are distances from the camera, not margins. At rest the outer spawn circle usually covers them (Enhanced Edition road: outer 140 m against front 160 m and back 30 m), so they matter at speed, where the spawn circle's back reach falls towards 0, and for aircraft, whose front range (1200 m) exceeds the outer ring.

Living Panau wraps the three spawn calls and the pedestrian position check. Before the vehicle pass it reads the settings, heat and clock, surveys the surroundings once a second, and writes the new counts, rings and caps every frame. During the ambient vehicle pass, a road point inside the camera frustum and the hidden range is replaced with one the ring test rejects, so the spawner tries again next pass. Heat and mission spawns keep stock placement. A pedestrian position in view and inside the hidden pedestrian range fails the position check the same way. With Spawn Behind Cover, a spot in the frustum is tested with a physics ray (0x9A9A50) from the camera to 2 m above a road point or 1.8 m above a pedestrian position. The ray starts 20 m out, past the player and their vehicle, and stops 1.5 m short. Any hit hides the spot. Eight rays a frame are shared by both checks; spots past the budget count as visible and are retried. Each hooked call forwards to whatever the site called before, so a hook another mod placed first keeps running. While prewarm is active it repeats each pass three more times. A reload of the spawn data is detected and the new values become the baseline.

## Limits

| Value | Stock | Enhanced Edition | Living Panau ceiling |
| --- | --- | --- | --- |
| Pedestrians | 15 | 16 | 45 |
| Moving road vehicles | 15 | 18 | 32 |
| Boats | 4 | 6 | 10 |
| Aircraft | 1 | 3 | 6 |
| Parked vehicles | 2 | 8 | 16 |
| `max_num_characters` | 30 | 75 | 100 |
| `max_num_vehicles` | 10 | 50 | 64 |

Ceilings follow JC3's `settings/spawn_budget_pools.bin`: 50 civilians, 25 combatants, 30 ground vehicles, 12 aircraft and 12 boats. Ambient vehicles always leave 14 vehicle slots free for heat responders, missions and the player. Character cap allows two slots per pedestrian, one per driver and 20 spare. Deployed values above a ceiling are kept.

JustCause2.exe is large-address aware. The FPS cost of the Busy preset is unmeasured. AI and physics run on the main thread, so expect the cost to grow with pedestrians and moving vehicles.

## JC3 and JC4 reference

Read from the Steam installs with the workspace JC3 and JC4 readers.

- **JC4 `ai/worldsim.aisystunec`** (boot `game0.tab`). Day and night budgets: characters 25/15, land vehicles 25/15, sea 5/3, air 2/1. Object spawn rings: characters 20-100 m, land 75-300 m, sea 100-400 m, air 300-750 m. Impostor rings reach 200, 500, 850 and 1200 m. Air spawns at most every 25 s, sea every 3 s.
- **JC4 biome multipliers** (desert, grassland, alpine, rainforest, ocean): characters 0.75/1/0.5/1/0.25, land 0.5/1/0.5/0.4/0.1, sea 0.75/1/0/0.5/1, air 0.5/1/0.5/1/1. Weather and heat multipliers: blizzard 0.3-0.5, tropical storm 0.4-0.5, heat 0.6-0.7.
- **JC4 `settings/spawn_characters_defs.bin`** tags spawn points by place: village, wealthy city, favela, beach, harbour, factory, farmer, lumberyard, airport, vendor.
- **JC4 `ai/traffic.aisystunec`** `TrafficDensity`: road 120, super highway 60, off-road 300, sea 500, air 800, pedestrians 30.
- **JC3 `global/global.blo`** `CAmbientTrafficRule`: civilian cars spawn 50-400 m with a 1200 m limit; boats 75-400 m; civilian planes 200-800 m every 20 s. `CAITrafficImpostorSystem` keeps 60 impostors at 350-550 m.
- **JC3 `settings/spawn_budget_pools.bin`**: civilians 50, ground vehicles 30, aircraft 12, boats 12, animals 10, combatants 25.
- **JC3 `settings/heat.gadfc`**: ambient traffic 100% without heat, 50% at heat 1-3, 30% at heat 4-5. Early despawn on foot 200 m, land and water 350 m, air 500 m. JC3 never spawns in view or too close to the player.

Neither game has an explicit prewarm setting. JC4's impostor ring populates the area beyond 300 m before the player arrives. JC2 has no impostors, so Living Panau uses extra spawn passes and a wider ring instead.

## Roadmap

Done in 0.2.0: hidden road spawns, despawn bias, heat-aware density, time of day, persistence and distant air and sea. Done in 0.3.0: weather density and hidden pedestrian spawns. Done in 0.4.0: spawning behind cover. Done in 0.4.1: pad helicopters at completed military bases.

- **Context spawn points.** `CWorldsimSpawnableSmartObject` and `CLocalSpawnArea` come from the world data. More of them at docks, farms and markets need new placements in the location bundles, and `CParkedVehiclePoint` placements for parking lots.
- **Vehicle spawns at claimed locations.** Done for military base pad helicopters in 0.4.1. Location vehicles are `CSpawnSet` objects (vtable 0xEBB5BC) in the location `.blo` files. `tools/pad_helicopters.py` lists the 37 v060 and v061 attack helicopter sets within 600 m of 35 military bases that disable themselves through `::disable.spawn` when entered or destroyed. Living Panau records them as their loader enables them (0x651AF4) and drops them in the destructor (0x522760). Once a second, a pad whose base icon reads completed gets the faction of the nearest stronghold (reapers 1, roaches 2, Ular Boys 3, as the stronghold claim spawns use) and, if disabled, is re-enabled (0x7B8F10) after the player leaves 400 m and comes back with a downward ray finding the pad clear. Stronghold jeeps already respawn as faction vehicles through `msy.<code>obj04.completed` and are left alone. Runways and docks remain.
- **Traffic with purpose.** Road traffic follows the road network at random and air and sea spawners pick random ring points. Routes need a path system: JC3's `global/airplane_paths.blo` splines have no JC2 equivalent.
- **Impostors at distance.** JC4 draws cheap vehicles out to 500-1200 m. JC2 has no impostor renderer; one would need its own instanced draw of vehicle LODs.
- **Ambient events.** Roadblocks, breakdowns and faction patrols need scripted AI setups, not spawn counts.

## Build

From the JC2 workspace, run `pwsh -File "Vortex Extension/build-fomods.ps1" -Project 'Living Panau' -Configuration Release`. Packages go in `releases/`.
