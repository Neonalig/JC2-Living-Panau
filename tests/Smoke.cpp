#include "../src/Plugin.cpp"

int main()
{
    // Each hook replaces a 5-byte CALL. Stock callees are where a hook forwards when no other mod hooked the site.
    constexpr DWORD sites[]{0x58457B, 0x584582, 0x584589, 0x79A52B, 0x522E31, 0x6115F2, 0x611642, 0x651AF4, 0x8198C6,
                            0x618CE6, 0x618CEE, 0x522E59, 0x79AC1D, 0x522BC9, 0x7B8323, 0x522C14, 0x522CBF,
                            0x522DC9, 0x71E6E4, 0x71E759, 0x7B8413, 0x7B8423, 0x79A251, 0x79A262, 0x79A43D,
                            0x79A463, 0x79A49D, 0x5F857C, 0x5F9D0F, 0x85F2D0, 0x58448A, 0x5BF51A, 0x5BF51F,
                            0x5BF52F, 0x5BF53F, 0x5BF550, 0x653C59, 0x5844DE, 0x5844F1, 0x5D7964,
                            0x5D798E, 0x5D79B5, 0x5D79DC};
    if (std::size(spawnPatch) != std::size(sites))
        return 6;
    for (size_t i = 0; i < std::size(spawnPatch); ++i)
        if (spawnPatch[i].va != sites[i] || spawnPatch[i].size != 5 || spawnPatch[i].opcode != 0xE8 || !spawnPatch[i].redirect)
            return 3;
    if (stockTarget[RoadSite] != RoadPointVa || stockTarget[DisableSite] != EventInListVa || stockTarget[VehicleSite] != VehicleSpawnVa ||
        stockTarget[LoadSite] != SetEnabledVa || stockTarget[OtherEmbeddedDestroySite] != SpawnSetDestroyVa ||
        stockTarget[PedestrianCreateSite] != PedestrianCreateVa || stockTarget[VehicleCreateSite] != VehicleCreateVa ||
        stockTarget[VehicleReadySite] != SpawnerReadyVa || stockTarget[RoadsideSite] != RoadsideVa ||
        stockTarget[RoadLaneSite] != RoadLaneVa || stockTarget[RoadRoomSite] != RoadRoomVa ||
        stockTarget[VehicleEntrySite] != VehicleEntryReadyVa || stockTarget[RoadDriverSite] != SpawnerReadyVa ||
        stockTarget[RoadFitSite] != RoadFitVa || stockTarget[TeamFindSite] != FindTeamVa ||
        stockTarget[TeamModelsSite] != TeamModelsVa || stockTarget[TriggerBoxSite] != TriggerBoxVa ||
        stockTarget[FrameSite] != WorldFrameVa || stockTarget[ClipClockSite] != ClipClocksVa ||
        stockTarget[PhaseThreeSite] != CharacterPhaseVa || stockTarget[PostUpdateSite] != PostUpdateVa ||
        stockTarget[CharacterGateSite] != SpawnGateVa ||
        stockTarget[ReserveSite] != ReserveVa)
        return 7;
    for (const auto level : options.presets.area)
        if (level != Level::LivedIn)
            return 4;
    for (const auto level : options.presets.period)
        if (level != Level::LivedIn)
            return 4;
    if (options.distance != 125 || !options.prewarm || !options.heat || !options.weather || !options.despawnBias ||
        !options.persistence || !options.distantAir || options.hiddenRange != 300 || options.hiddenPedestrianRange != 150 ||
        !options.behindCover || !options.padHelicopters || options.farTraffic != 0 || options.locations != Level::LivedIn)
        return 4;
    // The far traffic export is stable and empty until Far Traffic is on.
    const auto* list = LivingPanauFarTrafficV1();
    if (!list || list != LivingPanauFarTrafficV1() || list->version != 1 || list->vehicleSize != sizeof(LpFarVehicleV1) ||
        list->count != 0 || list->capacity != traffic::capacity || list->vehicles != farVehicles)
        return 8;
    if (sizeof(Ring) != 32 || CategoryAt(nullptr, Air) != reinterpret_cast<BYTE*>(0x5E0 + 2 * 0x110))
        return 5;
    return 0;
}
