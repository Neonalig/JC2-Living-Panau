# Living Panau

Install Asset Composition 0.25.1 or later and deploy the ZIP through Vortex. Open **Mods** in the main or pause menu and choose Living Panau. Settings apply when you resume play. Settings are saved per profile.

Keep Asset Composition's Tamper Checks disabled (the default). Living Panau patches three calls in `CWorldSim::Update`, the road point call in `CRoadSpawner::Spawn`, the position check in the pedestrian pass the two event checks in the spawn set event handler, the spawn set loader's enable call, the three spawn set destructor calls, the pedestrian and road vehicle create calls, the spawner ready calls, the three pedestrian spot searches and the roadside lane and room checks. A call site another mod hooked first is chained, and the log names it.

## Test

Diagnostic Logging is on by default in this preview. `LivingPanau.log` in the game folder records:

- the version and "Installed the pedestrian, traffic, parked vehicle, road spawn point, pedestrian spawn check, spawn set event, spawn set load and spawn set destroy callbacks."
- "Call site 0x... already calls 0x... Chained to it." for each site another mod hooked first, for example Cut Content Transport's taxi hooks
- the saved settings: the density preset and each time of day and area preset
- per area, what the presets resolve to at night, at dawn and dusk and by day, as shares of the deployed values
- every minute, a census: hour, area and its preset, period and its preset, whether water is within 200 m, characters within 100/300 m, vehicles within 200/600 m and how many are boats, ambient live counts against targets, and that minute's spawn funnel: road spots, hidden, creates and vehicles created; pedestrian checks, rejected by the game's own check, spots passed, hidden, creates and pedestrians created; camera reads that failed; the pedestrian pool size and how many are in use; list entries of an unknown class
- the deployed values it read, for example 16 pedestrians, 18 road, 6 sea, 3 air, 8 parked, character cap 75, character instance cap 35 and vehicle cap 50 with the Enhanced Edition, and the night factor
- every 5 s: place, climate, speed, heat level, hour, precipitation and snow share, prewarm state, target counts, road despawn ranges, night factor, the engine's road spawn and despawn radii, hidden road spawns out of all road points, hidden pedestrian spawns out of all checked pedestrian positions, spots in view allowed behind cover (road and pedestrian), rays cast, spots past the ray budget, the last ray's length and first hit, and live counts
- once, if seen: "Precipitation intensity ... is outside 0-1."
- "Spawn set ... at (x, y, z), faction F, flags 0x..: enabled/disabled by event ..." for location vehicle and soldier spawn sets, up to 400 lines a session
- with Far Traffic on, "Loaded the far traffic road network: 4343 roads, ..." once, and every 5 s "Far traffic Near/Far: N vehicles, target T, range R m, M models sampled, lights on/off. Hand-off circle at (x, z) radius r m, camera at (x, z)."
- the census ends with "Far vehicles N (Off/Near/Far)."
- after each census, "Spawn ends last minute in steady play ...": pedestrian and road spawns that ended, split into out of range, state (dead or destroyed) and gone (left without a despawn decision), each with ages in four bands and the average spawn and end distance, then the same "After resets"; tracked spawns, the pedestrian spawn and despawn radii, pooled pedestrians within 100/300 m, and the seconds unsettled by jumps, clock jumps, fast or airborne play
- then "Spawn passes last minute ...": pedestrian and road spawn passes by the limit that held each one (cooldown, off, zone cap, character room or character list full, at target, no ready spawner, open), the last pedestrian limits, and the cooldown after a failed character add
- then "Pedestrian spots last minute ...": smart object, spawn area and roadside spot searches and how many found a spot, smart object spots passed over as blocked, roadside misses with no listed road in the ring, segments without a pedestrian lane or room, and pedestrian creates against pedestrians created for each spot kind
- then "Spawner checks last minute ...": spawner checks of both passes, ready or held back by no model, model queued or loading, no model slot, character list full, character instance cap, instance memory or other; the spawner list size, its candidates and region resets; character model slots by state and loads finished; characters built against the instance cap and instance memory against its budget
- "Roadside pedestrians use road types: ..." when the list changes, and whether Living Panau added normal (the open road network)
- "The player moved N m in one frame ..." after a teleport, fast travel or load, and "The clock jumped from A to B." after a time change
- pad helicopter lines: "Loaded" or "Loaded at a completed base", "Gave to the faction", "Re-enabled" with the base, pad position, faction and flags, and "The pad at ... is occupied ... Waiting for it to clear."

Check in game:

1. **Stock.** Set Density Preset to Stock, Spawn Distance to 100, turn off every World option and set both hidden ranges to 0. Targets, despawn ranges and night factor in the log match the deployed values. Density matches the unmodified game.
2. **Lived In in Panau City.** Load a save in Panau City on Lived In. The census shows City. Within a minute, pedestrians and road traffic exceed the Stock counts and parked cars line the streets.
3. **Fast arrival.** Fly a plane or helicopter above 72 km/h to a town 2 km away and land. The log shows prewarm on and bursts rising. The town has traffic and people when you land, not a minute later.
4. **Fast travel.** Extract to a distant settlement. Prewarm turns on for 4 s after the load and the area fills quickly.
5. **Areas.** Drive into the desert and the snow. The census shows Wilderness with lower targets, never 0. Sail out to sea: the area reads Rivers and Coast, road targets drop and boat targets rise.
6. **Airport and harbour.** Visit Panau International Airport and Pulau Berapi. The log shows Airport and Harbour with more aircraft or boats.
7. **Heat.** Start a fight in a city on Busy. The log shows heat 1-5, road and pedestrian targets at half (heat 1-3) or 30% (heat 4-5). Police and military responders still spawn, and the log keeps live vehicles at least 14 below the vehicle cap. Targets return within a second after heat ends.
8. **Night road.** At 01:00-03:00 on Lived In, drive a jungle road for 2 minutes. Headlights pass you in both directions. The census reads Rural Road, Night, a road target of about 25 with the Enhanced Edition, and road live close to it. Set Night to Quiet: the target falls to about 14, not 0. Set Night to Stock: the night factor reads the deployed value.
9. **Dawn road.** At 05:00-07:00, stand beside a main road for a minute. Several cars pass. The census reads Dawn and Dusk.
10. **River at night.** Stand on a river bank inland at night, for example the river in the last test captures. Within 2 minutes a boat passes or sits on the water within 400 m. The census reads Rivers and Coast, water within 200 m, and counts boats within 600 m. Set Rivers and Coast to Stock: boats return to the sea 300-600 m out.
11. **Village at night.** Walk through a village at 22:00. People are on the street; the census counts characters within 100 m.
12. **Presets.** Change one time or area preset: Density Preset shows Custom. Pick Lived In again: every preset below returns to Lived In. The log lists the resolved shares.
13. **Busy.** Compare FPS in Panau City on Lived In and Busy. Report the difference.
14. **Live changes.** Change the preset from the pause menu and resume. The log shows the new settings and targets within a second.
15. **Hidden spawns.** Drive slowly through Panau City and watch the road ahead. Cars should not appear out of nothing within 300 m. The log counts hidden road spawns. Set Hidden Spawn Range to 0: the count stays 0. Start heat: police still arrive by road.
16. **Persistence.** Stop in a busy street, note the cars around you and turn the camera around for 5 s. The cars behind you are still there. Fly fast for 10 s and stop: the spawn ring returns to x1.00 over about 6 s, not at once.
17. **Despawn bias.** Drive above 108 km/h. The road despawn front range in the log grows to about 1.5x the deployed value. Neither range falls below 1.25x the road spawn radius.
18. **Distant aircraft.** Stand on a coast near Panau International. Aircraft appear further out than with the option off.
19. **Weather.** Wait for rain in the jungle, or reach the snow during a snowfall. Precipitation in the log rises above 0 and stays within 0-1. Note the highest value you see in a heavy storm. Road and pedestrian targets fall as it rises and return when the sky clears. In snow the snow share reads near 1. With Weather Scaling off the targets ignore the weather.
20. **Hidden pedestrians.** Walk slowly down a Panau City street. People should not appear out of nothing within 150 m in front of you; the log counts hidden pedestrian spawns. Turn around after 10 s: the pavement behind you has filled. Set Hidden Pedestrian Range to 0: the count stays 0.
21. **Despawn radius.** Stand still on a road, then drive above 108 km/h. The road despawn radius in the log reads about 1.25x the spawn radius or more in both cases. The census pedestrian despawn radius reads about 1.25x its spawn radius.
22. **Behind cover.** In Panau City, stand at a corner facing a building with a street behind it. The log's behind-cover road count rises and cars appear on that street within the hidden range without popping in on the open road in front of you. The first hit reads shorter than the ray. Set Spawn Behind Cover to Disabled: the behind-cover counts stay 0. Note the FPS with Enabled and Disabled on Busy.
23. **Hills.** Drive over a hill crest with the camera low. Traffic appears beyond the crest within 300 m, but never on road you can see.
24. **Pad helicopters.** Complete a military base with a pad attack helicopter, for example Kem General Hong (-3278, 697, -9588) or Lembah Genting Tinggi (-401, 856, -8880). The log shows "Gave to the faction" for its pad. Fly off in the pad helicopter, go more than 400 m away and come back: a new helicopter in faction colours sits on the pad and the log shows "Re-enabled". Land the stolen helicopter on the pad, leave and return: the log shows the pad occupied and no second helicopter appears. Destroy the pad helicopter, leave and return: it is back. Save, quit and load at the base: the helicopter is there in faction colours. At a base you have not completed, the pad helicopter stays military. With Pad Helicopters Disabled, nothing changes from the stock game.
25. **Strongholds.** Claim a stronghold: the faction jeeps appear as before, and no pad helicopter lines name it.

26. **Far traffic.** Far Traffic is Off by default and draws nothing on its own: Graphics Options draws the vehicles once it supports the export. Set Far Traffic to Far. The log loads the road network once and the 5 s line reports vehicles close to the target. Stand on a hill over Panau City by day: the target reads several hundred. Move to a jungle road at 02:00 on Quiet: it falls to under 100 and the lights read on. Set Far Traffic to Off: the count reads 0.
27. **Hand-off circle.** With Far Traffic on, drive and fly around. The 5 s line's hand-off circle sits within a few hundred metres of the camera and its radius matches the road despawn radius in the line above. Report it if the circle reads (0, 0) or far from the camera.
28. **Far traffic cost.** On Busy in Panau City, compare FPS with Far Traffic Off and Far. Report the difference.

29. **Census counts.** In Panau City by day, the census counts characters within 100/300 m and vehicles within 200/600 m above 0, "Unrecognised list entries" reads 0, and the far traffic line's models sampled rises above 0.
30. **Spawn funnel.** Stand in Panau City by day for 2 minutes, then on a rural road at night for 2 minutes. Send the census lines. Where creates stay near the spots but created stays low, the game has no loaded model to build from; where hidden is high, the hidden ranges are holding spawns back. "Camera unread" reads 0.
31. **Spawn lifetimes.** Play normally for 10 minutes or more, in towns and on rural roads, and send the log. In steady play, pedestrian and road "range" ends should mostly age past 15 s, and live counts should sit closer to their targets than in 0.4.8. "Pedestrian spots" shows which spot sources find nothing where pedestrians are missing.

32. **Ready spawners.** Play normally for 10 minutes or more, in Panau City and on rural roads and villages, day and night, and send the log. In the city "no ready spawner" should fall well below the 95% of passes in 0.4.9, with "Characters built" passing 35 when the city is busy. "Spawner checks" names what still holds spawners back. Smart object creates should now mostly succeed, with blocked spots counted separately. Rural roads and villages should show roadside hits; if not, the lane and room counts say why.

Report the log if a fault message appears, a census shows an area empty, density stops rising, or JC2 stalls while landing or after fast travel. Wildlife is not part of Living Panau: birds, insects and scorpions come from Cut Content World, and the retail game has no other animals.
