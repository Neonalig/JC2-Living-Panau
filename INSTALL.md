# Living Panau

Install Asset Composition 0.11.0 or later and deploy the ZIP through Vortex. Open **Mods** in the main or pause menu and choose Living Panau. Settings apply when you resume play. Settings are saved per profile.

Keep Asset Composition's Tamper Checks disabled (the default). Living Panau patches three calls in `CWorldSim::Update`, the road point call in `CRoadSpawner::Spawn`, the position check in the pedestrian pass the two event checks in the spawn set event handler, the spawn set loader's enable call and the three spawn set destructor calls. A call site another mod hooked first is chained, and the log names it.

## Test

Enable Diagnostic Logging. `JC2LivingPanau.log` in the game folder records:

- the version and "Installed the pedestrian, traffic, parked vehicle, road spawn point, pedestrian spawn check, spawn set event, spawn set load and spawn set destroy callbacks."
- "Call site 0x... already calls 0x... Chained to it." for each site another mod hooked first, for example Cut Content Transport's taxi hooks
- the saved settings
- the deployed values it read, for example 16 pedestrians, 18 road, 6 sea, 3 air, 8 parked, character cap 75 and vehicle cap 50 with the Enhanced Edition, and the night factor
- every 5 s: place, climate, speed, heat level, hour, precipitation and snow share, prewarm state, target counts, road despawn ranges, night factor, the engine's road spawn and despawn radii, hidden road spawns out of all road points, hidden pedestrian spawns out of all checked pedestrian positions, spots in view allowed behind cover (road and pedestrian), rays cast, spots past the ray budget, the last ray's length and first hit, and live counts
- once, if seen: "Precipitation intensity ... is outside 0-1."
- "Spawn set ... at (x, y, z), faction F, flags 0x..: enabled/disabled by event ..." for location vehicle and soldier spawn sets, up to 400 lines a session
- pad helicopter lines: "Loaded" or "Loaded at a completed base", "Gave to the faction", "Re-enabled" with the base, pad position, faction and flags, and "The pad at ... is occupied ... Waiting for it to clear."

Check in game:

1. **Stock.** Set Preset to Stock, turn off every World option and set both hidden ranges to 0. Targets, despawn ranges and night factor in the log match the deployed values. Density matches the unmodified game.
2. **Lively in Panau City.** Load a save in Panau City on Lively. The log shows City. Within a minute, pedestrians and road traffic exceed the Stock counts and parked cars line the streets.
3. **Fast arrival.** Fly a plane or helicopter above 72 km/h to a town 2 km away and land. The log shows prewarm on and bursts rising. The town has traffic and people when you land, not a minute later.
4. **Fast travel.** Extract to a distant settlement. Prewarm turns on for 4 s after the load and the area fills quickly.
5. **Biome.** Drive into the desert and the snow. The log shows Desert or Snow with lower targets. Sail out to sea: the place reads Sea, road targets drop and boat targets rise.
6. **Airport and harbour.** Visit Panau International Airport and Pulau Berapi. The log shows Airport and Harbour with more aircraft or boats.
7. **Heat.** Start a fight in a city on Busy. The log shows heat 1-5, road and pedestrian targets at half (heat 1-3) or 30% (heat 4-5). Police and military responders still spawn, and the log keeps live vehicles at least 14 below the vehicle cap. Targets return within a second after heat ends.
8. **Day cycle.** Note the road target at 12:00, then wait until 08:00 and 03:00. The hour in the log follows the clock, the 08:00 road target is higher than at noon and the 03:00 target is about half. The night factor reads 1.00. With Day Cycle off it reads the deployed value.
9. **Busy.** Compare FPS in Panau City on Lively and Busy. Report the difference.
10. **Live changes.** Change the preset from the pause menu and resume. The log shows the new settings and targets within a second.
11. **Hidden spawns.** Drive slowly through Panau City and watch the road ahead. Cars should not appear out of nothing within 300 m. The log counts hidden road spawns. Set Hidden Spawn Range to 0: the count stays 0. Start heat: police still arrive by road.
12. **Persistence.** Stop in a busy street, note the cars around you and turn the camera around for 5 s. The cars behind you are still there. Fly fast for 10 s and stop: the spawn ring returns to x1.00 over about 6 s, not at once.
13. **Despawn bias.** Drive above 108 km/h. The road despawn ranges in the log read about 1.5x front and 0.6x back of the deployed values. Standing still, both read the front value.
14. **Distant air and sea.** Stand on a coast near Panau International. Aircraft and boats appear further out than with the option off.
15. **Weather.** Wait for rain in the jungle, or reach the snow during a snowfall. Precipitation in the log rises above 0 and stays within 0-1. Note the highest value you see in a heavy storm. Road and pedestrian targets fall as it rises and return when the sky clears. In snow the snow share reads near 1. With Weather Scaling off the targets ignore the weather.
16. **Hidden pedestrians.** Walk slowly down a Panau City street. People should not appear out of nothing within 150 m in front of you; the log counts hidden pedestrian spawns. Turn around after 10 s: the pavement behind you has filled. Set Hidden Pedestrian Range to 0: the count stays 0.
17. **Despawn radius.** Stand still on a road, then drive above 108 km/h. The road despawn radius in the log is at least the spawn radius in both cases, and grows while fast.
18. **Behind cover.** In Panau City, stand at a corner facing a building with a street behind it. The log's behind-cover road count rises and cars appear on that street within the hidden range without popping in on the open road in front of you. The first hit reads shorter than the ray. Set Spawn Behind Cover to Disabled: the behind-cover counts stay 0. Note the FPS with Enabled and Disabled on Busy.
19. **Hills.** Drive over a hill crest with the camera low. Traffic appears beyond the crest within 300 m, but never on road you can see.
20. **Pad helicopters.** Complete a military base with a pad attack helicopter, for example Kem General Hong (-3278, 697, -9588) or Lembah Genting Tinggi (-401, 856, -8880). The log shows "Gave to the faction" for its pad. Fly off in the pad helicopter, go more than 400 m away and come back: a new helicopter in faction colours sits on the pad and the log shows "Re-enabled". Land the stolen helicopter on the pad, leave and return: the log shows the pad occupied and no second helicopter appears. Destroy the pad helicopter, leave and return: it is back. Save, quit and load at the base: the helicopter is there in faction colours. At a base you have not completed, the pad helicopter stays military. With Pad Helicopters Disabled, nothing changes from the stock game.. **Strongholds.** Claim a stronghold: the faction jeeps appear as before, and no pad helicopter lines name it.

Report the log if a fault message appears, density stops rising, or JC2 stalls while landing or after fast travel.
