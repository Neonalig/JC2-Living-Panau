# Living Panau

![Living Panau](artwork/cover.png)

[Installation and testing](INSTALL.md)

More pedestrians, road traffic, parked vehicles, boats and aircraft. Density follows the surroundings, the climate, the clock, the weather and heat. A wider spawn ring and prewarm fill an area before you arrive by plane, grapple or parachute. Road vehicles and pedestrians spawn out of view, and traffic you just saw stays when you turn away.

The mod scales the worldsim and spawnsettings values JC2 has already loaded. It works on top of any deployed `worldsim.bin` and `spawnsettings.bin`, including Enhanced Edition Better Traffic, Improved AI and Cut Content World's airport crew. No game file is replaced.

## Settings

| Setting | Effect |
| --- | --- |
| Density Preset | Stock, Quiet, Lived In (default), Busy or Custom. Sets every time of day and area preset. |
| Night, Dawn and Dusk, Day | Time of day presets. |
| City, Village, Rural Road, Rivers and Coast, Wilderness | Area presets. Lived In and Busy also let passing pedestrians walk up to benches, stalls, phones and other smart objects from 2.5 m and 4 m, against 1 m stock. |
| Locations | Soldier squads at military bases, comm stations, harbours and airports: Stock and Quiet keep them, Lived In adds one soldier per squad and Busy two, up to 5. Past Stock, a completed location gets squads of the nearest stronghold's faction. Applies as locations load. |
| Spawn Distance | Spawn and despawn rings for all categories and parked vehicles. Counts grow with the ring's area, so density stays the same. |
| Prewarm | Extra spawn passes for 4 s after moving faster than 72 km/h or jumping 150 m in a frame. Rings grow 35% while fast. |
| Heat Scaling | Traffic and pedestrians at 50% at heat 1-3 and 30% at heat 4-5, as in JC3. |
| Weather Scaling | Density falls with rain and snow. A full storm runs pedestrians at 30%, road traffic at 50% (40% in snow), boats and aircraft at 30-40%. |
| Hidden Spawn Range | Road vehicles never spawn in view closer than this. 300 m by default, 0 for stock. |
| Hidden Pedestrian Range | Pedestrians never spawn in view closer than this. 150 m by default, 0 for stock. |
| Spawn Behind Cover | A spot in view still spawns when buildings, terrain or other geometry hide it. |
| Pad Helicopters | At a completed military base, a used or destroyed pad attack helicopter respawns when you leave 400 m and return, or reload, if the pad is clear. It belongs to the nearest stronghold's faction. |
| Despawn Bias | At speed, the front despawn range grows 50% and the back range shrinks 40%. |
| Persistence | At low speed, traffic behind you stays as long as traffic ahead. Rings shrink by at most 5% a second. |
| Distant Aircraft | Aircraft rings 50% wider. |
| Far Traffic | Off (default), Near (1 km) or Far (2 km). Light vehicles drive the roads beyond the game's traffic, for Graphics Options to draw. |
| Diagnostic Logging | On by default in preview builds. |

Stock everywhere, Spawn Distance 100, every World option off and both hidden ranges at 0 matches the unmodified game.

### Presets

Density is a share of the deployed values: the area preset's scale, times the place and climate shape, times the time of day. The area preset's floor is the least it falls to at any hour. Heat and weather thin it after the floor. A Stock area keeps the deployed density; a Stock night keeps the deployed 01:00-05:00 night factor. Any non-Stock Rivers and Coast preset moves the boat ring to 100-400 m, as in JC4, so rivers and lakes near you get boats instead of only the sea 300-600 m out.

| Level | Area scale (people, road, air, sea, parked) | Floor | Time of day |
| --- | --- | --- | --- |
| Quiet | 0.85 each | 0.35, 0.5, 0.35, 0.5, 0.5 | x0.85 |
| Lived In | 1.5, 1.4, 1.3, 1.4, 1.75 | 0.6, 0.8, 0.5, 0.8, 0.75 | x1 |
| Busy | 2.25, 1.9, 1.75, 1.9, 2.5 | 0.9, 1.1, 0.7, 1.1, 1 | x1.2 |

| Period | Hours | People | Road | Air | Sea | Parked |
| --- | --- | --- | --- | --- | --- | --- |
| Night | 20:30-04:30 | 0.6 | 0.7 | 0.5 | 0.75 | 1.25 |
| Dawn and Dusk | 04:30-07:30, 17:30-20:30 | 0.85 | 0.95 | 0.85 | 0.95 | 1.1 |
| Day | 07:30-17:30 | 1.1 | 1.05 | 1 | 1 | 1 |

Periods blend over 1.5 h at each change. Night follows JC4 (60% of the day budget, aircraft 50%) with roads and boats kept at 70-75%.

The nearest settlement sets the place and the area. A downward ray against sea level detects open water, and eight more 200 m out detect a river, lake or coast nearby. The stock climate map (the one Cut Content World uses for Kenwall paint) gives snow, desert and jungle. Climate applies outside cities and towns.

| Place | Range | Area | People | Road | Air | Sea | Parked |
| --- | --- | --- | --- | --- | --- | --- | --- |
| City | 700 m of a Panau City district | City | 1.75 | 1.5 | 1 | 1 | 1.75 |
| Town | 350 m of a larger village or commercial site | Village | 1.35 | 1.2 | 1 | 1 | 1.4 |
| Village | 300 m | Village | 1.1 | 0.9 | 1 | 1 | 1 |
| Harbour | 500 m of a seaport or oil rig | Rivers and Coast | 1.2 | 1 | 1 | 1.75 | 1.25 |
| Airport | 800 m | Rural Road | 0.8 | 1 | 2 | 1 | 1.25 |
| Military | 450 m of a base or stronghold | Rural Road | 0.4 | 0.8 | 1.25 | 1 | 0.75 |
| Shore | water within 200 m | Rivers and Coast | 0.8 | 1 | 1 | 1.5 | 0.8 |
| Rural | elsewhere on land | Rural Road, or Wilderness in desert and snow | 0.8 | 1 | 1 | 1 | 0.8 |
| Sea | elsewhere on water | Rivers and Coast | 0.25 | 0.1 | 1 | 1.5 | 0.5 |

| Climate | People | Road | Air | Sea | Parked |
| --- | --- | --- | --- | --- | --- |
| Desert | 0.75 | 0.5 | 0.5 | 0.75 | 0.5 |
| Snow | 0.5 | 0.5 | 0.5 | 0.25 | 0.5 |
| Jungle | 1 | 0.9 | 1 | 1 | 0.9 |

Example with the Enhanced Edition (18 road vehicles, 6 boats) at Spawn Distance 125: a jungle road at 02:00 gets 25 moving vehicles on Lived In and 14 on Quiet, against 13 in the stock game. Boats beside a jungle river at night reach the 10-boat ceiling on Lived In.

Settlement positions and sizes come from the JC2MapViewer settlement table (LGPL 2.1) in Panau Map Tools. `tools/settlements.py` regenerates `src/Settlements.inc`. At startup Living Panau reads roads and helicopter pads from the installed archives. It caches the result in `AssetComposition/generated-cache/living-panau.bin` until the archives change. A civilian settlement with 10 or more saved objects counts as a town.

## How JC2 populates Panau

Steam 1.0.0.2 addresses.

- `CSpawnManager` (global at 0x1191918) owns every ambient spawn. `spawnsettings.bin` `max_num_characters` and `max_num_vehicles` land in words at +0x78 and +0x7A. Each spawn checks them against the live character and vehicle lists at +0x264 and +0x274. Those lists hold spawn records, not objects: a vehicle record keeps a weak reference to its object's game object interface at +8, 4 bytes into the object (0x83F650 casts it back). A character record's +8 is the character's AI agent (NAITeam::CAIAgent), which holds the character at +0x3C, as pooled pedestrians do.
- A pedestrian that passes the position check is made by 0x76A2A0 (called at 0x522E59). It reuses an idle pooled pedestrian of the same kind when the pool at `CWorldSim`+0x910 is at the pedestrian `max_count`, else builds one from a loaded character resource. A road vehicle is made by 0x84C4C0 (called at 0x79AC1D) once the spawner finds a loaded model. Either fails without a loaded resource to build from.
- `CWorldSim` sits at `CSpawnManager`+0xA00. The loader at 0x740F50 reads `worldsim.bin`: pedestrian `max_count` at +0xF8, its spawn ring at +0x10C, and three vehicle categories of 0x110 bytes from +0x5E0 in the order lave, seve, arve. Each category has `max_count` at +4, a live count at +0x14 and a ring at +0x70. `parked_vehicles` fills +0x70 and +0x74 (squared distances) and +0x78 (count).
- A ring holds min and max inner and outer spawn ranges, front and back despawn ranges, and `speed_at_max` and `height_at_max`. The rings already widen with player speed and height. The road spawner gathers road segments inside the outer ring, so a wider ring reaches more roads.
- `CWorldSim::Update` (0x584440) calls 0x74B040 every frame, then spawns only while `CWorldSim`+8 is set, the manager's +0x248 is set and +0x24C is 0, and 0x510E80 finds no character cooldown (manager +0x118, set to +0x4C s by a failed character add) or vehicle request timer (+0x130, set to +0x5C s by a failed request below priority 6) running. Living Panau's own update runs inside the spawn branch, so a held stretch shows as a gap in its 5 s lines: run 6 had 7-18 s gaps at three of the four city pedestrian wipes. The "pool" at `CWorldSim`+0x910 is the pedestrians' `NAITeam::CAITeam` (vtable 0xEBB804); its agents are the pedestrians. The spawner region reset (0x6FE4F0) releases every spawner's character model and the road, sea and air entries' vehicle models at priority 6, leaving them loaded but unrequested (state 3); run 6 counted no region reset in the minutes of the city wipes.
- `CWorldSim::Update` (0x584440) runs one vehicle pass (0x7B8290), one pedestrian pass (0x522A70) and one parked pass (0x501330) per frame. A vehicle pass spawns at most one vehicle per spawner. A parked pass tries one category. This frame budget is why a fresh area fills slowly.
- A category's `max_count` covers its moving and parked vehicles. All parked vehicles share one count. In stock data that is 2.
- Boats spawn at a random point in their ring. 0x82D580 accepts it only when the terrain lies 2 m below sea level across a 20 m radius, sampled every 16 m (spawner +0xC, +0x10, +0x14; one try per pass at +8). Panau's rivers and lakes sit at sea level, so they qualify, but the stock 300-600 m ring mostly lands on the sea.
- Both passes take a character spawner from a list of up to 8 at `CWorldSim`+0x184. Each frame 0x5FAFB0 adds one from the camera region's candidates whose model is loaded or loadable, and a region change empties the list (0x6FE4F0). A spawner is ready (0x68A850) when its model is loaded and 0x753390 can add a character: the character list is under `max_num_characters`, the instance memory fits the model registry's budget, and fewer than 35 characters (the int at 0x106D934) are built from loaded models across every spawn priority. The model registry at `CSpawnManager`+0x16AC loads one model at a time, highest priority first; ambient spawns ask at the lowest.
- The pedestrian create tests a smart object spot with a cached physics overlap (0x61AD20, test 11) and builds nothing when it is blocked. The smart object finder offers the same spot again until it is used, then skips it for 5 s.
- The roadside search (0x71E580) gathers segments of the road types listed in `worldsim.bin`'s people section (`CWorldSim`+0x1C0, at most four) inside the pedestrian ring. A segment needs a pedestrian navigation lane (0x893000) and room beside the road (0x6A9700).
- Pedestrians are also capped at half the free character slots. Regions in the list at 0x11FA0EC can lower the cap locally. The night factor (01:00 to 05:00) scales every `max_count`.

- Government heat is a float at `CHeatSystem` (0x1191710) +0x30. Level N covers (N-1, N]. The world clock at 0x1191154 holds the hour as a float at +0x20. The night window is `CWorldSim`+0x5C to +0x68 and its factor +0x6C.
- `CRoadSpawner::Spawn` (0x79A200) picks a random road point through 0x62D310 (called at 0x79A52B), then rejects points outside the spawn ring. Boats and aircraft pick random points in their rings.
- The vehicle pass walks a category's vehicle entries (up to 8 at +0x30). An entry spawns only when its model can be added now (0x735530: vehicle model loaded, vehicle list below the vehicle cap less one, vehicle memory in budget) and its respawn delay (+0x48, seconds) has run out since its last spawn. A road spawner lists up to 32 road segments and skips the 16 it used last until each segment's reuse delay (+0x24) runs out, so a road spawner with few segments goes quiet while the player stands still. The vehicle model registry charges each built vehicle its model's two costs (slot words +6 and +8) against two budgets (+8 and +0xC, deployed 25000 and 30). Only ambient spawns (priority 6) are held back past a budget, so location, mission and parked vehicles can fill it and starve road traffic. Living Panau raises both budgets to the vehicle cap times the costliest loaded model, never below the deployed values.
- The pedestrian pass places a pedestrian at a smart object (0x5EC0D0), a local spawn area (0x6A30A0) or a fallback point (0x71E580). All three then go through one position check (0x51FC00, called at 0x522E31) that drops the spawn when it returns true.
- Weather: the world at [0x1191C48] holds the environment at +0x2C, its weather object at +0x4CC and precipitation at +0x204. Intensity is at +0x48 and the snow share at +0x50; 0xA40080 returns rain as intensity x (1 - share) and snow as intensity x share. The renderer scales intensity by 15, which fits a 0-1 range.
- Ring loader 0x774380 names the eight ring values `min_inner_spawn_range`, `max_inner_spawn_range`, `min_outer_spawn_range`, `max_outer_spawn_range`, `front_despawn_range`, `back_despawn_range`, `speed_at_max` and `height_at_max`. Each frame 0x5F08E0 (from 0x74B040) derives circles from them: a no-spawn inner circle around the camera (+0x24, radius +0x30), an outer spawn circle pushed forward with speed (+0x34, radius +0x40), and a despawn circle (+0x44, radius +0x50). The despawn circle reaches `front_despawn_range` ahead of the camera and `back_despawn_range` behind it along the camera's forward axis, then grows to the smallest circle that also holds the outer spawn circle. Front and back are distances from the camera, not margins. At rest the outer spawn circle usually covers them (Enhanced Edition road: outer 140 m against front 160 m and back 30 m), so they matter at speed, where the spawn circle's back reach falls towards 0, and for aircraft, whose front range (1200 m) exceeds the outer ring.

Living Panau wraps the three spawn calls, the pedestrian position check and the pedestrian and road vehicle creates, which it only counts. It also wraps the call slot of the despawn functor table (0xE57C28), which it only times: each pedestrian and road spawn is aged from its first despawn check to its last. It also wraps the spawner readiness check (0x68A850) of both passes, which it counts by the first check that holds a spawner back, the three pedestrian spot searches (smart objects, local spawn areas, roadside) and the roadside lane and room checks. A smart object spot the create would find blocked, or one in plain view within 60 m of the camera (or the hidden pedestrian range, if shorter), is reported as not found and marked used, so the pass tries a spawn area and the roadside in the same frame and the finder offers the next smart object, which favours spots out of view. A smart object spot that passes is exempt from the hidden pedestrian check, so every kind of smart object can be taken up in view past 60 m. The character instance cap follows the character cap Living Panau writes, never below the stock 35. When the road target is above the deployed road count, the road category's vehicle respawn delays and its road spawners' segment reuse delays are scaled by deployed count over target, and restored at or below it. The road vehicle pass's entry checks and each step of `CRoadSpawner::Spawn` before the road point pick are counted. While the Rural Road or Village preset is not Stock, the open road network (`normal`) is added to the roadside road types when the list has room. Every frame the front and back despawn ranges of each ring are raised to at least 1.25x the engine's current outer spawn radius: the engine despawns outside the smallest circle holding the spawn circle and the front and back span, so without the margin a spawn on the ring edge is despawned at once. Before the vehicle pass it reads the settings, heat and clock, surveys the surroundings once a second, and writes the new counts, rings and caps every frame. During the ambient vehicle pass, a road point inside the camera frustum and the hidden range is replaced with one the ring test rejects, so the spawner tries again next pass. Heat and mission spawns keep stock placement. A pedestrian position in view and inside the hidden pedestrian range fails the position check the same way. New ambient pedestrians keep half their even spacing over the spawn circle (sqrt(pi r^2 / target) / 2) from other new pedestrians, and new road vehicles half their even spacing around it (2 pi r / target / 2), for as long as the first takes to walk (1.4 m/s) or drive (14 m/s) that far. A crowded smart object spot is marked used so the finder offers the next one; other crowded spots fail like hidden ones. The stock pedestrian position check (0x51FC00) already rejects a spot near a recent entry of the list at [0x1190414] using the worldsim age (+0x54, s) and radius (+0x58). With Spawn Behind Cover, a spot in the frustum is tested with a physics ray (0x9A9A50) from the camera to 2 m above a road point or 1.8 m above a pedestrian position. The ray starts 20 m out, past the player and their vehicle, and stops 1.5 m short. Any hit hides the spot. Eight rays a frame are shared by both checks; spots past the budget count as visible and are retried. Each hooked call forwards to whatever the site called before, so a hook another mod placed first keeps running. While prewarm is active it repeats each pass three more times. A reload of the spawn data is detected and the new values become the baseline.

## Far Traffic

JC3 keeps cheap impostor vehicles on roads past its real traffic (`CAITrafficImpostorSystem`, 60 impostors at 350-550 m). Living Panau simulates the same on Panau's road network out to 1 or 2 km and exports the list; Graphics Options draws it.

- **Roads.** The startup worker reads `CRoadObject` splines from the world `.blo` files and builds the network of 4,736 roads, 1,203 km, 43,146 points. It keeps valid roads of `road_type` 0 (rural) and 8 (city streets and bridges); 5 runs along the delta rivers, 7 is runways and service roads, 1, 3 and 4 are mission roads. A road's `spline` is (x, y, z, tension) nodes in the object's frame; the road runs from the second node to the second last, and the outer nodes repeat the neighbours' so curves stay smooth across joins. Between nodes it is a cubic Hermite with tangent tension x (next - previous). A road end within 16 m of the side of another road, and arriving at it, splits that road and moves onto the split, since side roads stop short of the main road's centre line. Ends within 3 m and 4 m of height join (92% of ends). Groups still apart are bridged by a straight connector between their nearest ends within 30 m, since roads stop at the edge of a wide junction. That leaves 155 groups of joined roads: the main island network as one group with 89% of the length, the other islands and isolated service roads. A highway (`speed_limit` 4 or `size` 3) with another highway 6-30 m beside it is one carriageway of a divided road, one way with the other carriageway on its left.
- **Density.** Road metres per vehicle follow JC4 `TrafficDensity`: 300 on minor roads (`size` 0-1), 120 on main roads (`size` 2), 60 on highways. Each 100 m of road takes the road density of its own place and climate under the area and time of day presets, then heat and weather, as near traffic does. Panau City by day on Lived In holds about 725 far vehicles within 2 km; a jungle road at 02:00 on Quiet about 80.
- **Driving.** Speeds 11, 17 and 25 m/s by road class, 12 m/s in Panau City, each vehicle 85-115%. Two-way roads carry both directions, keeping right. At a join a vehicle takes a random road it may enter; at a dead end it turns around, or on a carriageway fades out.
- **Hand-off.** Far vehicles live outside the game's road despawn circle, where real traffic never is. They fade in over 100 m past that circle and out over the last 10% of the range, and fade in over 1.5 s after spawning. Thinned vehicles fade out over 1.5 s. The count is recomputed once a second and filled at once, so far traffic is in place after fast travel.
- **Look.** Each far vehicle copies the model and kind (car or motorbike) of a real car or motorbike seen within 400 m in the last 32 samples, one sample per vehicle per second. Paint is chosen from common car colours. Lights are on from 18:30 to 06:30 and in rain above 0.5.
- **Cost.** One pass over 12,500 road chunks a second, and one position per vehicle a frame. Up to 1,700 vehicles, the densest 2 km disk on Busy; `FarTrafficTests` checks the network against it.

### Export

`src/LivingPanauFarTraffic.h` is the C header. `LivingPanau.asi` exports:

```c
const LpFarTrafficV1* __cdecl LivingPanauFarTrafficV1(void);
```

It returns the same pointer for the process lifetime. `LpFarTrafficV1` holds `version` (1), `vehicleSize` (48), `sequence`, `count`, `capacity`, `range` (0 when Off), the hand-off circle centre and radius, and `vehicles`. Each `LpFarVehicleV1` holds position (road surface at the lane centre), forward (unit, following the slope), speed, fade (0-1), model hash, colour (0x00RRGGBB), kind, light bits, road class and an id that stays the same while the vehicle lives.

Living Panau rewrites the list once a frame on the game thread, before the world spawn pass. `sequence` is odd while it writes. A reader on another thread copies the vehicles between two equal, even reads of `sequence`. A later version adds a new export and keeps this one.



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

Done in 0.2.0: hidden road spawns, despawn bias, heat-aware density, time of day, persistence and distant air and sea. Done in 0.3.0: weather density and hidden pedestrian spawns. Done in 0.4.0: spawning behind cover. Done in 0.4.1: pad helicopters at completed military bases. Done in 0.4.4: time of day and area presets with floors, near boat ring, minute census. Done in 0.4.6: far traffic on the road network, exported for Graphics Options. 0.4.8 logs spawn lifetimes and spawn pass limits. 0.4.9 keeps the despawn circle 25% past the spawn circle, so spawns on the ring edge live, and reads characters through their AI agents. 0.4.10 lifts the character instance cap with the character cap, passes over blocked smart object spots and lists the open road network for roadside pedestrians. 0.4.11 shortens the road respawn and segment reuse delays in step with the road target and logs each step of the road vehicle pass. 0.4.12 lets pedestrians appear at smart objects in view past 60 m, passes over nearer ones in view and logs the population around the nearest map location. 0.4.13 joins the far traffic road network at junctions, so the main island network is one group (533 groups before, 155 now). 0.4.14 grows location soldier squads and puts faction squads at completed locations. 0.4.15 lets passing pedestrians walk up to smart objects from further away. 0.4.16 raises the vehicle model memory budget with the vehicle cap, which held back most road traffic. 0.4.17 keeps new pedestrians and road vehicles apart, so a refill after a population loss spreads over the spawn ring instead of crowding one spot. 0.4.18 logs which check refuses smart object walk-ups. 0.4.19 logs pedestrian wipes and spawning holds every world frame. 0.4.20 samples a few pedestrians each second and logs the fields that track their walking speed. 0.4.21 logs its own CPU time each minute and pauses far traffic while Graphics Options does not draw it. 0.4.22 logs the game's character update cost and which shared pose clocks pedestrians use. 0.4.23 builds the far traffic road network on the startup loading screen instead of the first frame of play. 0.4.24 checks memory before the diagnostic probes read it and logs each pedestrian wipe once. 0.4.25 passes over a road vehicle entry that made one of the last two road spawns, so one model no longer fills a lane. 0.4.26 updates pedestrians beyond 25 m every 2nd to 4th frame and stops failed higher-priority spawns holding ambient spawning for more than 2 s. 0.4.27 names its slowest hook and part each minute, paces ambient spawns let through a held gate, and lowers the pedestrian target while other characters' updates exceed 2 ms a frame. 0.4.28 lets walkers take a smart object 3 s after the last user left instead of 10 s and logs which later walk-up check refuses them. 0.4.29 shows road network loading progress on the loading screen and needs Asset Composition 0.27.9. 0.4.30 picks a ready road vehicle entry by weighted random, favouring models that have gone longest without a spawn. Entries cool for 20 s, reset when every ready entry is cooling. 0.4.31 logs which pedestrian roaming and smart object behaviours begin and end, and samples the current civilian context actions once a second.

- **Location squads.** Done in 0.4.14. Location soldiers are `CSpawnSet` objects with a `CTeamComponent` naming a team file: `bofcx1.aiteam` to `bofcx5.aiteam` (1874, 334, 190, 91 and 56 sets), one spawn point each, plus tower guards and mounted gunners. The team loader (0x5F84A0) looks the file up among the loaded team resources (0x69AA20, called at 0x5F857C). For a set of context 3 or 4 (world tiles; missions use 1 and 2) within range of a military base (450 m), comm station (300 m), harbour (500 m) or airport (800 m), and not within 450 m of a stronghold, Living Panau asks for the largest squad file the Locations preset allows and falls back one size at a time to the deployed file. A squad file only loads with the bundles that use it, so a location gets the larger squads its own bundles carry. Spawning still goes through the character caps. Before the team lists its member models (0x659840, called at 0x5F9D0F), a squad at a completed location dressed in faction models gets the nearest stronghold's faction, and its set is re-enabled when the player comes back within 400 m. Location civilians (`mop.civilian.aiteam`, 697 sets) have no larger file and keep their size.
- **Smart object walk-ups.** Done in 0.4.15. Ambient walkers have no smart object sense; they use a smart object only when they walk into its `CCivilianSmartObjectTrigger` box (half-extents mostly 1 m, 9000 triggers) facing it, which offers them its `CEnterCivilianSOAction` (chance 1, 10 s cooldown). Living Panau widens the horizontal half-extents to 2.5 m on Lived In and 4 m on Busy as the trigger loads (0x98DEE0, called at 0x85F2D0), by the area preset where the player is, and counts the offers and uses started through the action's slot 4 (0x5D7860, vtable 0xEC3944). Run 6 (0.4.15) offered 323 times a minute in Panau City and started none. The offer refuses early when the character has no AI controller (+0x9C8), 0x59FDE0 is false, 0x6962E0 is non-zero, the controller's slot 0xC8 is false, 0x8CA5E0 is true for the owner 8 bytes before the controller, or the controller's slot 0xC0 is true for the action (a walker that failed the later checks is remembered through slot 0xBC). Later it needs the object free, the cooldown (+0x124) run out, the walker in front of and facing the object, and the chance (+0x120). Living Panau runs the early checks itself before each offer and counts the first that fails.

Pedestrian walk speed is not exposed: `CPedestrianController` (vtable 0xEC2B2C, 0x14 bytes, floats 0.2 and 0.6 at +0xC/+0x10) hands each step to the character's current action at +0x234 (0x88F530); the walk pose animations load at 0x56CEE0. No per-character speed or playback rate was found.
- **Context spawn points.** `CWorldsimSpawnableSmartObject` and `CLocalSpawnArea` come from the world data. More of them at docks, farms and markets need new placements in the location bundles, and `CParkedVehiclePoint` placements for parking lots.
- **Vehicle spawns at claimed locations.** Done for military base pad helicopters in 0.4.1. Location vehicles are `CSpawnSet` objects (vtable 0xEBB5BC) in the location `.blo` files. The startup worker finds the 37 v060 and v061 attack helicopter sets within 600 m of 35 military bases that disable themselves through `::disable.spawn` when entered or destroyed. Living Panau records them as their loader enables them (0x651AF4) and drops them in the destructor (0x522760). Once a second, a pad whose base icon reads completed gets the faction of the nearest stronghold (reapers 1, roaches 2, Ular Boys 3, as the stronghold claim spawns use) and, if disabled, is re-enabled (0x7B8F10) after the player leaves 400 m and comes back with a downward ray finding the pad clear. Stronghold jeeps already respawn as faction vehicles through `msy.<code>obj04.completed` and are left alone. Runways and docks remain.
- **Traffic with purpose.** Road traffic follows the road network at random and air and sea spawners pick random ring points. Routes need a path system: JC3's `global/airplane_paths.blo` splines have no JC2 equivalent.
- **Far boats and aircraft.** Far traffic covers roads. `road_type` 5 follows the delta rivers and could carry far boats; aircraft need routes.
- **Ambient events.** Roadblocks, breakdowns and faction patrols need scripted AI setups, not spawn counts.

## Build

Set `VCPKG_ROOT` for zlib and run `pwsh -File "Vortex Extension/build-fomods.ps1" -Project 'Living Panau' -GamePath "<game folder>"` from the JC2 workspace. Tests compare fresh and cached roads and pads against the Steam reference checksums. Packages go in `releases/`.

After a game update, `python tools/world_keys.py "<game folder>"` regenerates the archive lookup keys in `src/WorldKeys.inc`.
