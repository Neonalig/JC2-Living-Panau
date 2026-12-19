# Living Panau

Install Asset Composition 0.11.0 or later and deploy the ZIP through Vortex. Open **Mods** in the main or pause menu and choose Living Panau. Settings apply when you resume play. Settings are saved per profile.

Keep Asset Composition's Tamper Checks disabled (the default). Living Panau patches three calls in `CWorldSim::Update`.

## Test

Enable Diagnostic Logging. `JC2LivingPanau.log` in the game folder records:

- the version and "Installed the pedestrian, traffic and parked vehicle spawn callbacks."
- the saved settings
- the deployed values it read, for example 16 pedestrians, 18 road, 6 sea, 3 air, 8 parked, character cap 75 and vehicle cap 50 with the Enhanced Edition
- every 5 s: place, climate, speed, prewarm state, target counts and live counts

Check in game:

1. **Stock.** Set Preset to Stock and turn off Prewarm and Biome Scaling. Targets in the log match the deployed values. Density matches the unmodified game.
2. **Lively in Panau City.** Load a save in Panau City on Lively. The log shows City. Within a minute, pedestrians and road traffic exceed the Stock counts and parked cars line the streets.
3. **Fast arrival.** Fly a plane or helicopter above 72 km/h to a town 2 km away and land. The log shows prewarm on and bursts rising. The town has traffic and people when you land, not a minute later.
4. **Fast travel.** Extract to a distant settlement. Prewarm turns on for 4 s after the load and the area fills quickly.
5. **Biome.** Drive into the desert and the snow. The log shows Desert or Snow with lower targets. Sail out to sea: the place reads Sea, road targets drop and boat targets rise.
6. **Airport and harbour.** Visit Panau International Airport and Pulau Berapi. The log shows Airport and Harbour with more aircraft or boats.
7. **Heat.** Start a fight in a city on Busy. Police and military responders still spawn. The log keeps live vehicles at least 14 below the vehicle cap.
8. **Night.** Wait until 01:00. Live counts fall to the night factor.
9. **Busy.** Compare FPS in Panau City on Lively and Busy. Report the difference.
10. **Live changes.** Change the preset from the pause menu and resume. The log shows the new settings and targets within a second.

Report the log if a fault message appears, density stops rising, or JC2 stalls while landing or after fast travel.
