#include "../src/Plugin.cpp"

bool CheckProbes()
{
    auto* memory = static_cast<BYTE*>(VirtualAlloc(nullptr, 8192, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (!memory)
        return false;
    DWORD old{};
    const DWORD base = reinterpret_cast<DWORD>(memory);
    DWORD words[128]{};
    *reinterpret_cast<DWORD*>(memory + 4092) = 42;
    ProbeReader reader;
    MEMORY_BASIC_INFORMATION page{};
    const bool ok = VirtualProtect(memory + 4096, 4096, PAGE_READWRITE | PAGE_GUARD, &old) &&
        reader.Word(base, 4092) == 42 && !reader.Word(0xFFFFFFFC) &&
        !reader.Word(0xFFFFFFFC, base + 4096) && !reader.Word(base + 1) &&
        !reader.Copy(0xFFFFFFFC, words) && reader.Copy(base + 4092, words) == 1 && words[0] == 42 &&
        !reader.Word(base + 4096) && VirtualQuery(memory + 4096, &page, sizeof(page)) &&
        (page.Protect & PAGE_GUARD);
    VirtualFree(memory, 0, MEM_RELEASE);
    return ok;
}

bool CheckPoseScan()
{
    game = static_cast<BYTE*>(VirtualAlloc(nullptr, CharacterManagerVa - 0x400000 + 4,
                                           MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (!game)
        return false;
    alignas(4) BYTE sim[0xA00]{}, pool[32]{}, agent[64]{}, manager[0x600]{};
    DWORD entries[]{reinterpret_cast<DWORD>(agent), 0, reinterpret_cast<DWORD>(agent), 0};
    DWORD fields[0xC00 / 4]{}, nested[128]{};
    *At<BYTE**>(CharacterManagerVa) = manager;
    Field<BYTE*>(sim, PedestrianPool) = pool;
    Field<DWORD*>(pool, PoolBegin) = entries;
    Field<DWORD*>(pool, PoolEnd) = entries + 4;
    Field<DWORD>(agent, PooledInUse) = 1;
    Field<DWORD*>(agent, AgentCharacter) = fields;
    fields[0] = reinterpret_cast<DWORD>(At<BYTE*>(CharacterTableVa));
    fields[1] = 0xFFFFFFFC;
    fields[2] = reinterpret_cast<DWORD>(nested);
    nested[1] = reinterpret_cast<DWORD>(manager + SharedPoses + SharedSlots);
    ScanPoseBinding(sim, 10);
    const bool first = binding.scanned == 1 && binding.bound == 1 && binding.deep == 1 && binding.perSlot[0] == 1;
    fields[2] = nested[1];
    ScanPoseBinding(sim, 10.01);
    ScanPoseBinding(sim, 10.02);
    const bool second = binding.scanned == 2 && binding.bound == 2 && binding.deep == 1 && !binding.cursor;
    VirtualFree(game, 0, MEM_RELEASE);
    game = nullptr;
    return first && second;
}

int main()
{
    if (!CheckProbes())
        return 9;
    if (!CheckPoseScan())
        return 10;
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
